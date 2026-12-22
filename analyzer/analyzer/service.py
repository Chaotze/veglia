"""service.py — 分析端服务：MQTT5 接入 → 存储 → 自适应分析 → 结果回发

- 订阅：$share/analyzers/veglia/+/+/+（遥测，多副本水平分摊）+ veglia/+/+/status（retained）
- 拟合调度：每 refit_interval_s 用自适应窗口（window_points_for）重拟合，模型卡片 retained 回发
- 异常：spike（单点 |z|>4）/ level_shift（连续偏离 → 立即重拟合）/ gap（采样中断）
- 心跳：veglia/analyzer/health（retained + LWT 下线）
"""
from __future__ import annotations

import asyncio
import json
import logging
import time
from collections import deque
from typing import Any

import aiomqtt
import numpy as np
from aiomqtt import ProtocolVersion, Will
from paho.mqtt.packettypes import PacketTypes
from paho.mqtt.properties import Properties

from . import model
from .config import Config
from .store import Store

log = logging.getLogger("veglia.analyzer")

def _read_version() -> str:
    try:
        import sys
        from pathlib import Path
        base = getattr(sys, "_MEIPASS", None)
        if base:
            return (Path(base) / "VERSION").read_text().strip()
        return (Path(__file__).resolve().parents[2] / "shared" / "VERSION").read_text().strip()
    except Exception:
        return "0.0.0-dev"


VERSION = _read_version()
VALID_IDENT = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")

TELEMETRY_FILTER = "$share/analyzers/veglia/+/+/+"
STATUS_FILTER = "veglia/+/+/status"
HEALTH_TOPIC = "veglia/analyzer/health"


def _pub_props(expiry: int = 300, users: dict[str, str] | None = None) -> Properties:
    """PUBLISH 报文的 MQTT5 属性（协议 §1.2）。"""
    p = Properties(PacketTypes.PUBLISH)
    p.PayloadFormatIndicator = 1
    p.ContentType = "application/json"
    p.MessageExpiryInterval = expiry
    p.UserProperty = list((users or {"schema": "1", "src": "analyzer"}).items())
    return p


def valid_ident(s: str) -> bool:
    return bool(s) and len(s) <= 64 and all(c in VALID_IDENT for c in s)


class SeriesState:
    """单序列（region/device/metric）的运行时状态。"""

    def __init__(self, series: str, meta: dict[str, Any]):
        self.series = series
        self.meta = meta  # label/unit/type/cat（取自首个遥测载荷）
        self.last_t: float = 0.0
        self.last_v: float = 0.0
        self.count: int = 0
        self.window: deque[tuple[float, float]] = deque()  # 拟合窗口（点）
        self.fit: model.Fit | None = None
        self.model_msg: dict[str, Any] | None = None
        self.stats_msg: dict[str, Any] | None = None
        self.fitted_at: float = 0.0
        self.dirty: bool = True  # 有新数据待拟合
        self.level_run: int = 0  # level_shift 连续偏离计数
        self.anomalies: deque[dict[str, Any]] = deque(maxlen=200)
        self.rate_marks: deque[float] = deque(maxlen=600)

    def meta_public(self) -> dict[str, Any]:
        return {"label": self.meta.get("label", ""), "unit": self.meta.get("unit", ""),
                "type": self.meta.get("type", "float"), "cat": self.meta.get("cat", "env")}


class Service:
    def __init__(self, cfg: Config, store: Store):
        self.cfg = cfg
        self.store = store
        self.series: dict[str, SeriesState] = {}
        self.devices: dict[str, dict[str, Any]] = {}  # "r/d" → status payload
        self.ws_clients: set = set()
        self.connected = False
        self.client: aiomqtt.Client | None = None
        self.started_at = time.time()
        self.ingest_per_min = 0.0
        self._rate_win: deque[float] = deque(maxlen=10000)  # 墙钟时间戳（time.time()）
        self._ws_batch: dict[str, list] = {}
        self._last_ws_flush = time.monotonic()

    # -------------------------------------------------- MQTT 消息处理
    def handle_telemetry(self, topic: str, payload: bytes) -> None:
        try:
            m = json.loads(payload)
        except (json.JSONDecodeError, UnicodeDecodeError):
            return
        parts = topic.split("/")
        if len(parts) != 4:
            return
        _, region, device, metric = parts
        if not all(valid_ident(x) for x in (region, device, metric)):
            return
        ts = m.get("ts")
        value = m.get("value")
        if ts is None or value is None or isinstance(value, bool):
            # bool 序列化为 JSON 布尔 → 转 0/1 存储
            if isinstance(value, bool):
                value = 1.0 if value else 0.0
            elif value is None:
                return
        try:
            ts, value = float(ts), float(value)
        except (TypeError, ValueError):
            return
        series = f"{region}/{device}/{metric}"
        st = self.series.get(series)
        if st is None:
            st = self.series[series] = SeriesState(series, {
                "label": m.get("label", metric), "unit": m.get("unit", ""),
                "type": m.get("type", "float"), "cat": m.get("cat", "env")})
        st.meta.setdefault("label", m.get("label", metric))
        gap = ts - st.last_t if st.last_t else 0.0
        st.last_t, st.last_v = ts, value
        st.count += 1
        st.rate_marks.append(time.monotonic())
        self._rate_win.append(time.time())
        self.store.append(series, ts, value)
        self._ws_feed(series, ts, value)
        self.detect_anomaly(st, ts, value, gap)
        st.dirty = True

    def handle_status(self, topic: str, payload: bytes) -> None:
        try:
            m = json.loads(payload)
        except (json.JSONDecodeError, UnicodeDecodeError):
            return
        parts = topic.split("/")
        if len(parts) != 4:
            return
        key = f"{parts[1]}/{parts[2]}"
        m["seen_at"] = time.time()
        self.devices[key] = m
        self.broadcast({"type": "devices", "devices": self.devices_public()})

    def devices_public(self) -> list[dict[str, Any]]:
        now = time.time()
        out = []
        for key, d in self.devices.items():
            out.append({**d, "key": key, "last_seen_age_s": round(now - d.get("seen_at", now), 1)})
        out.sort(key=lambda d: d["key"])
        return out

    # -------------------------------------------------- 异常检测
    def detect_anomaly(self, st: SeriesState, ts: float, v: float, gap: float) -> None:
        f = st.fit
        if gap > 0:
            dt = f.dt if f and f.dt > 0 else 1.0
            if gap > max(5.0, 6 * dt) and st.count > 10:
                self.emit_anomaly(st, {"ts": ts, "kind": "gap", "value": v, "expected": st.last_v,
                                       "gap_s": round(gap, 3)})
        if f is None or f.state != "ok" or f.sigma <= 0:
            return
        try:
            expected = float(f.predict(np_t(ts))[0])
        except Exception:
            return
        z = (v - expected) / f.sigma
        if abs(z) > 4.0:
            self.emit_anomaly(st, {"ts": ts, "kind": "spike", "value": v, "expected": round(expected, 6),
                                   "z": round(z, 2)})
            st.level_run = 0
            return
        # level_shift：连续 ≥15 点偏离 > 3σ（同向）→ 结构变化，立即重拟合
        if abs(z) > 3.0 and (z > 0) == (st.level_run > 0 if st.level_run else z > 0):
            st.level_run += 1 if z > 0 else -1
        else:
            st.level_run = 0
        if abs(st.level_run) >= 15:
            self.emit_anomaly(st, {"ts": ts, "kind": "level_shift", "value": v,
                                   "expected": round(expected, 6), "z": round(z, 2)})
            st.level_run = 0
            st.dirty = True
            self.refit_series(st, force=True)

    def emit_anomaly(self, st: SeriesState, ev: dict[str, Any]) -> None:
        ev.update({"schema": 1, "series": st.series, **st.meta_public()})
        st.anomalies.append(ev)
        self.publish(f"veglia/analyzer/{st.series}/anomaly", ev, retain=False)
        self.broadcast({"type": "anomaly", "anomaly": ev})
        log.info("异常 %s %s value=%s", st.series, ev.get("kind"), ev.get("value"))

    # -------------------------------------------------- 拟合
    def refit_series(self, st: SeriesState, force: bool = False) -> None:
        if not (force or st.dirty):
            return
        pts = self.store.history(st.series, model.window_points_for(st.fit, self.store.history_points))
        if len(pts) < model.MIN_POINTS:
            st.fit = model.warming_fit([p[0] for p in pts], [p[1] for p in pts]) if len(pts) >= 2 else None
            st.dirty = False
            self.publish_model(st)
            return
        t = [p[0] for p in pts]
        v = [p[1] for p in pts]
        try:
            f = model.fit(t, v)
        except Exception as e:  # 数值问题不中断服务
            log.warning("拟合失败 %s: %s", st.series, e)
            st.dirty = False
            return
        st.fit = f
        st.fitted_at = time.time()
        st.dirty = False
        self.publish_model(st)

    def publish_model(self, st: SeriesState) -> None:
        f = st.fit
        meta = st.meta_public()
        card: dict[str, Any] = {
            "schema": 1, "ts": round(time.time(), 3), "series": st.series,
            "region": st.series.split("/")[0], "device": st.series.split("/")[1],
            "metric": st.series.split("/")[2], **meta,
            "state": f.state if f else "warming",
            "horizon_s": round(model.horizon_for(f), 1) if f else 60.0,
            "fitted_at": round(st.fitted_at, 3), "version": VERSION,
        }
        if f is None:
            card["state"] = "warming"
            st.model_msg = card
            self.broadcast({"type": "model", "model": card})
            return
        card.update(f.summary())
        tail = f.fitted_tail()
        if tail:
            card["fitted_tail"] = tail
        horizon = model.horizon_for(f)
        fc = f.forecast(horizon)
        card["horizon_s"] = round(horizon, 1)
        card["forecast"] = {
            "t0": round(float(fc["t0"]), 3), "dt": round(float(fc["dt"]), 6),
            "y": [round(float(x), 6) for x in fc["y"]],
            "lo": [round(float(x), 6) for x in fc["lo"]],
            "hi": [round(float(x), 6) for x in fc["hi"]],
        }
        card["anomalies_last_hour"] = sum(1 for a in st.anomalies if a.get("ts", 0) > time.time() - 3600)
        st.model_msg = card
        self.publish(f"veglia/analyzer/{st.series}/model", card, retain=True)
        self.broadcast({"type": "model", "model": card})

    def build_stats(self, st: SeriesState) -> dict[str, Any]:
        ring = self.store.ring(st.series)
        win_s = 300.0
        cutoff = st.last_t - win_s
        vals = [v for t, v in ring if t >= cutoff]
        n = len(vals)
        msg: dict[str, Any] = {
            "schema": 1, "ts": round(time.time(), 3), "series": st.series, "window_s": win_s,
            **st.meta_public(),
            "last": st.last_v, "count_total": st.count,
        }
        if n:
            mean = sum(vals) / n
            var = sum((x - mean) ** 2 for x in vals) / n
            msg.update({"count": n, "mean": round(mean, 6), "std": round(var ** 0.5, 6),
                        "min": min(vals), "max": max(vals)})
        if len(st.rate_marks) >= 2:
            span = st.rate_marks[-1] - st.rate_marks[0]
            if span > 0:
                msg["rate_per_min"] = round((len(st.rate_marks) - 1) / span * 60.0, 1)
        return msg

    # -------------------------------------------------- 周期任务
    async def task_refit(self) -> None:
        interval = max(2.0, self.cfg.refit_interval_s)
        while True:
            await asyncio.sleep(interval)
            for st in list(self.series.values()):
                if st.dirty:
                    try:
                        self.refit_series(st)
                    except Exception as e:
                        log.warning("refit %s error: %s", st.series, e)

    async def task_stats(self) -> None:
        await asyncio.sleep(2.0)
        while True:
            for st in list(self.series.values()):
                msg = self.build_stats(st)
                st.stats_msg = msg
                self.publish(f"veglia/analyzer/{st.series}/stats", msg, retain=False)
                self.broadcast({"type": "stats", "stats": msg})
            await asyncio.sleep(max(1.0, self.cfg.stats_interval_s))

    async def task_heartbeat(self) -> None:
        while True:
            self.publish_heartbeat()
            await asyncio.sleep(5.0)

    def publish_heartbeat(self, online: bool = True) -> None:
        now_min = (time.time() - 60)
        ingest = sum(1 for x in self._rate_win if x > now_min)
        msg = {"schema": 1, "online": online, "connected": self.connected,
               "broker": self.cfg.broker_url(), "ts": round(time.time(), 3), "series": len(self.series),
               "devices": len(self.devices), "ingest_per_min": ingest, "version": VERSION,
               "uptime_s": round(time.time() - self.started_at, 1)}
        if self.client is not None:
            self.publish(HEALTH_TOPIC, msg, retain=True)

    async def task_housekeeping(self) -> None:
        n = 0
        while True:
            await asyncio.sleep(3.0)
            await self.store.flush()
            self.flush_ws_batch(force=True)
            n += 1
            if n % 100 == 0:  # ~5 分钟
                try:
                    removed = self.store.trim_db()
                    if removed:
                        log.info("SQLite 清理 %d 行", removed)
                except Exception as e:
                    log.warning("trim_db: %s", e)

    # -------------------------------------------------- MQTT 客户端
    async def task_mqtt(self, stop: asyncio.Event) -> None:
        while not stop.is_set():
            try:
                will_props = Properties(PacketTypes.WILLMESSAGE)
                will_props.WillDelayInterval = 3
                will = Will(
                    topic=HEALTH_TOPIC,
                    payload=json.dumps({"schema": 1, "online": False, "ts": time.time(), "version": VERSION}),
                    qos=1, retain=True, properties=will_props,
                )
                conn_props = Properties(PacketTypes.CONNECT)
                conn_props.SessionExpiryInterval = 600
                async with aiomqtt.Client(
                    hostname=self.cfg.mqtt_host, port=self.cfg.mqtt_port,
                    identifier=f"{self.cfg.client_id}-{id(self):x}"[:60],
                    protocol=ProtocolVersion.V5, keepalive=self.cfg.keepalive,
                    properties=conn_props, will=will,
                ) as client:
                    self.client = client
                    self.connected = True
                    await client.subscribe(TELEMETRY_FILTER, qos=1)
                    await client.subscribe(STATUS_FILTER, qos=1)
                    self.publish_heartbeat()
                    log.info("已连接 broker %s:%d（MQTT5）", self.cfg.mqtt_host, self.cfg.mqtt_port)
                    async for message in client.messages:
                        topic = str(message.topic)
                        if topic == HEALTH_TOPIC:
                            continue
                        if topic.endswith("/status"):
                            self.handle_status(topic, message.payload)
                        else:
                            self.handle_telemetry(topic, message.payload)
            except aiomqtt.MqttError as e:
                self.connected = False
                self.client = None
                log.warning("MQTT 断开：%s，5 s 后重连", e)
                await asyncio.sleep(5.0)
            except asyncio.CancelledError:
                break
            except Exception:
                self.connected = False
                self.client = None
                log.exception("MQTT 任务异常，5 s 后重连")
                await asyncio.sleep(5.0)
            finally:
                if self.connected:
                    self.connected = False

    def publish(self, topic: str, payload: dict[str, Any], retain: bool = False) -> None:
        if self.client is None:
            return
        body = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode()
        try:
            asyncio.get_running_loop().create_task(self._publish(topic, body, retain))
        except RuntimeError:
            pass

    async def _publish(self, topic: str, body: bytes, retain: bool) -> None:
        if self.client is None:
            return
        try:
            await self.client.publish(
                topic, payload=body, qos=self.cfg.qos, retain=retain,
                properties=_pub_props(300, {"schema": "1", "src": "analyzer"}),
                timeout=5.0,  # QoS1 等待 ACK 有界，避免队列堆积
            )
        except (aiomqtt.MqttError, TimeoutError, asyncio.TimeoutError) as e:
            log.debug("publish %s 失败: %s", topic, e)

    # -------------------------------------------------- WS 广播
    def broadcast(self, msg: dict[str, Any]) -> None:
        if not self.ws_clients:
            return
        body = json.dumps(msg, ensure_ascii=False, separators=(",", ":"))
        for ws in list(self.ws_clients):
            asyncio.create_task(_ws_send(ws, body))

    def _ws_feed(self, series: str, t: float, v: float) -> None:
        """遥测点聚合为批量 sample 消息（每 ~1 s 冲刷一次）。"""
        self._ws_batch.setdefault(series, []).append([t, v])
        if time.monotonic() - self._last_ws_flush >= 1.0:
            self.flush_ws_batch()

    def flush_ws_batch(self, force: bool = False) -> None:
        if not self._ws_batch:
            return
        if not force and time.monotonic() - self._last_ws_flush < 1.0:
            return
        batch, self._ws_batch = self._ws_batch, {}
        self._last_ws_flush = time.monotonic()
        self.broadcast({"type": "sample", "points": batch})

    # -------------------------------------------------- 汇总
    def series_public(self) -> list[dict[str, Any]]:
        out = []
        for st in sorted(self.series.values(), key=lambda s: s.series):
            f = st.fit
            d: dict[str, Any] = {"series": st.series, **st.meta_public(),
                                 "count": st.count, "last": st.last_v, "last_t": st.last_t,
                                 "state": f.state if f else "warming"}
            if st.stats_msg:
                d["stats"] = {k: st.stats_msg[k] for k in ("mean", "std", "min", "max", "count", "rate_per_min") if k in st.stats_msg}
            if f:
                d["model"] = {**f.summary(), "horizon_s": round(model.horizon_for(f), 1)}
            if st.anomalies:
                d["anomalies_last_hour"] = sum(1 for a in st.anomalies if a.get("ts", 0) > time.time() - 3600)
            out.append(d)
        return out

    def health(self) -> dict[str, Any]:
        return {"status": "ok", "connected": self.connected, "broker": self.cfg.broker_url(),
                "series": len(self.series), "devices": len(self.devices),
                "ingest_per_min": sum(1 for x in self._rate_win if x > time.time() - 60),
                "uptime_s": round(time.time() - self.started_at, 1), "version": VERSION,
                "store": self.store.stats()}


async def _ws_send(ws: Any, body: str) -> None:
    try:
        await ws.send_text(body)
    except Exception:
        pass


def np_t(t: float):
    return np.array([t], dtype=float)
