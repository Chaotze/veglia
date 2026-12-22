"""config.py — 分层配置解析（INI + 环境变量）

优先级（低 → 高）：
  内置默认值 < 共享配置文件 veglia.ini < 端自有配置文件 analyzer.ini < 环境变量 < 命令行参数

共享配置文件查找顺序：$VEGLIA_CONFIG → ./veglia.ini → ./config/veglia.ini → /etc/veglia/veglia.ini
自有配置文件查找顺序：$VEGLIA_ANALYZER_CONFIG（兼容 $ANALYZER_CONFIG）→ ./analyzer.ini → ./config/analyzer.ini → /etc/veglia/analyzer.ini

所有端共用同一份 veglia.ini 时只需 [broker] 等公共段；各段均可缺省。
"""

from __future__ import annotations

import configparser
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

SHARED_CANDIDATES = (
    "veglia.ini",
    "config/veglia.ini",
    "../veglia.ini",
    "../config/veglia.ini",
    "/etc/veglia/veglia.ini",
)
OWN_CANDIDATES = ("analyzer.ini", "config/analyzer.ini", "../config/analyzer.ini", "/etc/veglia/analyzer.ini")


def _find_file(env_var: str, candidates: tuple[str, ...]) -> Path | None:
    explicit = os.environ.get(env_var, "").strip()
    if explicit:
        p = Path(explicit).expanduser()
        return p if p.is_file() else None
    for c in candidates:
        p = Path(c)
        if p.is_file():
            return p
    return None


def _load_ini(paths: list[Path]) -> dict[str, dict[str, str]]:
    out: dict[str, dict[str, str]] = {}
    cp = configparser.ConfigParser(
        inline_comment_prefixes=(";", "#"), interpolation=None
    )
    for p in paths:
        cp.read(p, encoding="utf-8")
        for sec in cp.sections():
            out.setdefault(sec, {}).update({k: v for k, v in cp.items(sec)})
    return out


def _env(name: str) -> str | None:
    """读取环境变量：优先 VEGLIA_<NAME>，兼容旧的无前缀写法。"""
    for key in (f"VEGLIA_{name}", name):
        v = os.environ.get(key)
        if v not in (None, ""):
            return v
    return None


@dataclass
class Config:
    # broker
    mqtt_host: str = "127.0.0.1"
    mqtt_port: int = 1883
    keepalive: int = 30
    qos: int = 1
    client_id: str = "veglia-analyzer"
    # analyzer
    http_host: str = "0.0.0.0"
    http_port: int = 3882
    data_dir: str = "./data"
    refit_interval_s: float = 10.0
    stats_interval_s: float = 5.0
    history_points: int = 20000
    db_retention_points: int = 500000
    web_root: str = ""  # 空 = 内嵌 Web 资源
    # 发布端身份（遥测进来之前的默认展示；实际以载荷为准）
    region: str = ""
    device: str = ""
    sources: dict[str, str] = field(
        default_factory=dict
    )  # 每项配置来自哪一层（诊断用）

    def broker_url(self) -> str:
        return f"mqtt://{self.mqtt_host}:{self.mqtt_port}"


def _set(cfg: Config, attr: str, value: Any, source: str, conv: type = str) -> None:
    if value is None or value == "":
        return
    try:
        cfg.__setattr__(attr, conv(value) if conv is not str else value)
        cfg.sources[attr] = source
    except (ValueError, TypeError):
        pass


def load_config(cli: dict[str, Any] | None = None) -> Config:
    """解析全部配置层。cli 只包含命令行显式给出的项（最高优先级）。"""
    cli = cli or {}
    cfg = Config()

    shared = _find_file("VEGLIA_CONFIG", SHARED_CANDIDATES)
    own = _find_file("VEGLIA_ANALYZER_CONFIG", OWN_CANDIDATES) or _find_file("ANALYZER_CONFIG", OWN_CANDIDATES)
    ini: dict[str, dict[str, str]] = {}
    if shared:
        ini = _load_ini([shared])
    if own:
        ini = (
            _load_ini([own])
            if not shared
            else {**_load_ini([shared]), **_load_ini([own])}
        )

    def pick(section: str, key: str) -> tuple[str, str] | tuple[None, None]:
        if key in ini.get(section, {}):
            return (
                f"ini:{own.name if own else shared.name}" if own or shared else "ini",
                ini[section][key],
            )
        return (None, None)

    # ---- broker（兼容 [broker] url 与 host/port 两种写法）----
    src, v = pick("broker", "url")
    if v:
        host, port = _parse_url(v)
        _set(cfg, "mqtt_host", host, src or "ini")
        _set(cfg, "mqtt_port", port, src or "ini", int)
    for attr, sec, key, conv in [
        ("mqtt_host", "broker", "host", str),
        ("mqtt_port", "broker", "port", int),
        ("keepalive", "broker", "keepalive", int),
        ("qos", "broker", "qos", int),
        ("client_id", "broker", "client_id", str),
    ]:
        src, v = pick(sec, key)
        if v is not None:
            _set(cfg, attr, v, src, conv)
    # ---- analyzer ----
    for attr, key, conv in [
        ("http_host", "http_host", str),
        ("http_port", "http_port", int),
        ("data_dir", "data_dir", str),
        ("refit_interval_s", "refit_interval_s", float),
        ("stats_interval_s", "stats_interval_s", float),
        ("history_points", "history_points", int),
        ("db_retention_points", "db_retention_points", int),
        ("web_root", "web_root", str),
        ("region", "region", str),
        ("device", "device", str),
    ]:
        src, v = pick("analyzer", key)
        if v is not None:
            _set(cfg, attr, v, src, conv)

    # ---- 环境变量（覆盖文件）----
    env_map = [
        ("MQTT_HOST", "mqtt_host", str),
        ("MQTT_PORT", "mqtt_port", int),
        ("HTTP_HOST", "http_host", str),
        ("HTTP_PORT", "http_port", int),
        ("DATA_DIR", "data_dir", str),
        ("REFIT_S", "refit_interval_s", float),
        ("HISTORY", "history_points", int),
        ("REGION", "region", str),
        ("DEVICE", "device", str),
        ("MQTT_CLIENT_ID", "client_id", str),
    ]
    if (_e := _env("MQTT_URL")) is not None:
        host, port = _parse_url(_e)
        _set(cfg, "mqtt_host", host, "env")
        _set(cfg, "mqtt_port", port, "env", int)
    for name, attr, conv in env_map:
        if (v := _env(name)) is not None:
            _set(cfg, attr, v, "env", conv)

    # ---- 命令行（最高）----
    for k, v in cli.items():
        if v is not None:
            _set(cfg, k, v, "cli", type(v) if not isinstance(v, str) else str)

    Path(cfg.data_dir).mkdir(parents=True, exist_ok=True)
    return cfg


def _parse_url(url: str) -> tuple[str, int]:
    url = url.strip().replace("mqtt://", "").replace("mqtts://", "")
    if "/" in url:
        url = url.split("/", 1)[0]
    host, _, port = url.partition(":")
    return (host or "127.0.0.1"), (int(port) if port.isdigit() else 1883)
