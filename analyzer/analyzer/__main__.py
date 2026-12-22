"""Veglia 数据分析端入口

用法：uv run veglia-analyzer [--host H] [--port N] [--mqtt-host H] [--mqtt-port N] [--data-dir D]
配置优先级：命令行 > 环境变量 > analyzer.ini > veglia.ini > 默认值（见 config.py）
"""
from __future__ import annotations

import argparse
import asyncio
import logging
import signal
import sys

from .api import create_app, run_server
from .config import load_config
from .service import Service, VERSION
from .store import Store


def main() -> int:
    ap = argparse.ArgumentParser(prog="veglia-analyzer", description=f"Veglia 数据分析端 v{VERSION}")
    ap.add_argument("--host", help="HTTP 监听地址（VEGLIA_HTTP_HOST）")
    ap.add_argument("--port", type=int, help="HTTP 端口（VEGLIA_HTTP_PORT）")
    ap.add_argument("--mqtt-host", help="broker 地址（VEGLIA_MQTT_HOST）")
    ap.add_argument("--mqtt-port", type=int, help="broker 端口（VEGLIA_MQTT_PORT）")
    ap.add_argument("--mqtt-url", help="mqtt://host:port（VEGLIA_MQTT_URL）")
    ap.add_argument("--data-dir", help="数据目录（VEGLIA_DATA_DIR）")
    ap.add_argument("--web-root", help="Web 静态资源目录覆盖（默认使用内嵌资源）")
    args = ap.parse_args()

    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s")
    cfg = load_config({
        "http_host": args.host, "http_port": args.port,
        "mqtt_host": args.mqtt_host, "mqtt_port": args.mqtt_port,
        "data_dir": args.data_dir, "web_root": args.web_root,
    })
    if args.mqtt_url:
        host, _, port = args.mqtt_url.replace("mqtt://", "").partition(":")
        if host:
            cfg.mqtt_host = host
        if port.isdigit():
            cfg.mqtt_port = int(port)

    store = Store(cfg.data_dir, cfg.history_points, cfg.db_retention_points)
    service = Service(cfg, store)
    app = create_app(service, cfg.web_root)

    stop = asyncio.Event()
    loop = asyncio.new_event_loop()
    asyncio.set_event_loop(loop)

    def _sig(*_):
        stop.set()

    for s in (signal.SIGINT, signal.SIGTERM):
        try:
            loop.add_signal_handler(s, _sig)
        except NotImplementedError:  # Windows
            signal.signal(s, lambda *_: stop.set())

    async def run() -> None:
        tasks = [
            asyncio.create_task(service.task_mqtt(stop), name="mqtt"),
            asyncio.create_task(service.task_refit(), name="refit"),
            asyncio.create_task(service.task_stats(), name="stats"),
            asyncio.create_task(service.task_heartbeat(), name="heartbeat"),
            asyncio.create_task(service.task_housekeeping(), name="housekeeping"),
            asyncio.create_task(run_server(app, cfg.http_host, cfg.http_port, stop), name="http"),
        ]
        logging.getLogger("veglia.analyzer").info(
            "Veglia 分析端 v%s 启动：HTTP %s:%d · MQTT %s:%d · 数据 %s",
            VERSION, cfg.http_host, cfg.http_port, cfg.mqtt_host, cfg.mqtt_port, cfg.data_dir)
        await stop.wait()
        for t in tasks:
            t.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)
        await store.flush(force=True)
        store.close()

    try:
        loop.run_until_complete(run())
    finally:
        loop.close()
        sys.stderr.write("[veglia-analyzer] 已退出\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
