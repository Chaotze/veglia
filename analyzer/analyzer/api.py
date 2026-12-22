"""api.py — 分析端 HTTP/WebSocket API（协议 §3）

series 含 '/'，路由以 {series:path} 接收（请求时 URL 编码 %2F）。
"""
from __future__ import annotations

import asyncio
import json
import logging
import sys
from pathlib import Path
from typing import Any

from fastapi import FastAPI, Query, Request, WebSocket, WebSocketDisconnect
from fastapi.responses import HTMLResponse, JSONResponse, Response
from fastapi.staticfiles import StaticFiles

from . import model
from .service import Service, VERSION

log = logging.getLogger("veglia.analyzer")


def default_web_root() -> Path:
    """源码布局为 analyzer/web/（仅在未生成内嵌资源时回退）。"""
    if getattr(sys, "frozen", False):
        base = Path(getattr(sys, "_MEIPASS", Path(sys.executable).parent))
        return base / "web"
    return Path(__file__).resolve().parents[1] / "web"


def _embedded_web() -> dict[str, tuple[bytes, str]] | None:
    try:
        from . import _web_bundle  # type: ignore[attr-defined]
        return _web_bundle.WEB_FILES
    except Exception:
        return None


def create_app(service: Service, web_root: str = "") -> FastAPI:
    app = FastAPI(title="Veglia Analyzer", version=VERSION, docs_url=None, redoc_url=None)
    root = Path(web_root) if web_root else default_web_root()

    @app.get("/api/health")
    async def health() -> dict[str, Any]:
        return service.health()

    @app.get("/api/series")
    async def series_list() -> dict[str, Any]:
        return {"series": service.series_public(), "devices": service.devices_public()}

    @app.get("/api/series/{series:path}/history")
    async def series_history(series: str, limit: int = Query(2000, ge=1, le=12000),
                             t_from: float = 0, t_to: float = 0,
                             from_: float = Query(0, alias="from"), to: float = Query(0, alias="to")) -> dict[str, Any]:
        series = series.strip("/")
        pts = service.store.history(series, limit, from_ or t_from, to or t_to)
        st = service.series.get(series)
        return {"series": series, "points": pts,
                "label": st.meta.get("label", "") if st else "", "unit": st.meta.get("unit", "") if st else ""}

    @app.get("/api/series/{series:path}/model")
    async def series_model(series: str) -> dict[str, Any]:
        st = service.series.get(series.strip("/"))
        if st is None or st.model_msg is None:
            return JSONResponse({"error": "no model yet"}, status_code=404)
        return st.model_msg

    @app.get("/api/series/{series:path}/forecast")
    async def series_forecast(series: str, horizon: float = Query(0, gt=0, le=6 * 3600)) -> dict[str, Any]:
        st = service.series.get(series.strip("/"))
        if st is None or st.fit is None:
            return JSONResponse({"error": "no model yet"}, status_code=404)
        h = horizon or model.horizon_for(st.fit)
        fc = st.fit.forecast(h)
        return {"series": st.series, "horizon_s": h,
                "t0": round(float(fc["t0"]), 3), "dt": round(float(fc["dt"]), 6),
                "y": [round(float(x), 6) for x in fc["y"]],
                "lo": [round(float(x), 6) for x in fc["lo"]],
                "hi": [round(float(x), 6) for x in fc["hi"]]}

    @app.get("/api/anomalies")
    async def anomalies(limit: int = Query(200, ge=1, le=1000)) -> dict[str, Any]:
        out: list[dict[str, Any]] = []
        for st in service.series.values():
            out.extend(st.anomalies)
        out.sort(key=lambda a: a.get("ts", 0), reverse=True)
        return {"anomalies": out[:limit]}

    @app.get("/api/devices")
    async def devices() -> dict[str, Any]:
        return {"devices": service.devices_public()}

    @app.websocket("/ws")
    async def ws_endpoint(ws: WebSocket) -> None:
        await ws.accept()
        service.ws_clients.add(ws)
        try:
            await ws.send_text(json.dumps({
                "type": "hello", "health": service.health(),
                "series": service.series_public(), "devices": service.devices_public(),
            }, ensure_ascii=False))
            while True:
                # 仅保活；服务端主动推送
                await asyncio.wait_for(ws.receive_text(), timeout=60)
        except (WebSocketDisconnect, asyncio.TimeoutError, RuntimeError):
            pass
        finally:
            service.ws_clients.discard(ws)

    # ---------- 静态 UI（优先内嵌资源；显式 --web-root 时读磁盘目录）----------
    embedded = _embedded_web() if not web_root else None
    if embedded:
        @app.get("/", response_class=HTMLResponse)
        async def index() -> Response:
            data, ctype = embedded.get("index.html", (b"<h1>Veglia Analyzer</h1>", "text/html; charset=utf-8"))
            return Response(content=data, media_type=ctype, headers={"Cache-Control": "no-cache"})

        @app.get("/{path:path}")
        async def static_file(path: str) -> Response:
            item = embedded.get(path)
            if item is None:
                return JSONResponse({"error": "not found"}, status_code=404)
            data, ctype = item
            return Response(content=data, media_type=ctype, headers={"Cache-Control": "no-cache"})
    else:
        index_path = root / "index.html"
        if not index_path.is_file():
            @app.get("/", response_class=HTMLResponse)
            async def index() -> Response:
                return HTMLResponse("<h1>Veglia Analyzer</h1><p>web/ 未找到，API 见 /api/health</p>", status_code=200)
        elif root.is_dir():
            app.mount("/", StaticFiles(directory=str(root), html=True), name="web")

    return app


async def run_server(app: FastAPI, host: str, port: int, stop: asyncio.Event) -> None:
    import uvicorn
    config = uvicorn.Config(app, host=host, port=port, log_level=logging.WARNING,
                            access_log=False, lifespan="off")
    server = uvicorn.Server(config)
    serve_task = asyncio.create_task(server.serve())
    await stop.wait()
    server.should_exit = True
    await serve_task
