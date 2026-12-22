"""store.py — 本地存储：内存环形缓冲（实时）+ SQLite（持久化历史）

- QoS1 会重复投递：主键 (series, t) + INSERT OR REPLACE 幂等去重。
- 写入批量缓冲，定期冲刷；查询内存优先，超出内存窗口回退 SQLite。
- 序列标识 series = "{region}/{device}/{metric}"，含 '/'，SQL 参数化无转义问题。
"""
from __future__ import annotations

import asyncio
import json
import sqlite3
import time
from collections import deque
from pathlib import Path
from typing import Any


class Store:
    def __init__(self, data_dir: str, history_points: int = 20000, db_retention_points: int = 500000):
        self.db_path = Path(data_dir) / "veglia.db"
        self.db_path.parent.mkdir(parents=True, exist_ok=True)
        self.history_points = max(1000, history_points)
        self.db_retention_points = max(10000, db_retention_points)
        self._db = sqlite3.connect(str(self.db_path), check_same_thread=False)
        self._db.execute("PRAGMA journal_mode=WAL")
        self._db.execute("PRAGMA synchronous=NORMAL")
        self._db.execute(
            "CREATE TABLE IF NOT EXISTS points("
            " series TEXT NOT NULL, t REAL NOT NULL, v REAL NOT NULL,"
            " PRIMARY KEY (series, t)) WITHOUT ROWID"
        )
        self._db.execute("CREATE INDEX IF NOT EXISTS idx_points_series_t ON points(series, t)")
        self._db.commit()
        self._ring: dict[str, deque[tuple[float, float]]] = {}
        self._pending: list[tuple[str, float, float]] = []
        self._last_flush = time.monotonic()
        self.count_in: int = 0
        self.count_stored: int = 0

    def ring(self, series: str) -> deque[tuple[float, float]]:
        r = self._ring.get(series)
        if r is None:
            r = self._ring[series] = deque(maxlen=self.history_points)
            # 首次访问时从 SQLite 回填内存窗口
            for t, v in self.db_history(series, self.history_points):
                r.append((t, v))
        return r

    def append(self, series: str, t: float, v: float) -> None:
        r = self.ring(series)
        if r and t <= r[-1][0]:
            if t == r[-1][0]:  # 同时刻重复（QoS1 重投）→ 覆盖
                r[-1] = (t, v)
                return
            if t < r[-1][0]:
                return  # 乱序旧点：仅落库，不进实时环
        r.append((t, v))
        self._pending.append((series, t, v))
        self.count_in += 1

    async def flush(self, force: bool = False) -> None:
        if not self._pending:
            return
        if not force and time.monotonic() - self._last_flush < 3.0:
            return
        batch, self._pending = self._pending, []
        self._db.executemany("INSERT OR REPLACE INTO points(series, t, v) VALUES (?,?,?)", batch)
        self._db.commit()
        self.count_stored += len(batch)
        self._last_flush = time.monotonic()

    def db_history(self, series: str, limit: int, t_from: float = 0.0, t_to: float = 0.0) -> list[tuple[float, float]]:
        q = "SELECT t, v FROM points WHERE series=? AND t>=? AND t<=? ORDER BY t DESC LIMIT ?"
        args = [series, t_from or -1e18, t_to or 1e18, int(limit)]
        rows = self._db.execute(q, args).fetchall()
        return [(t, v) for t, v in reversed(rows)]

    def history(self, series: str, limit: int = 2000, t_from: float = 0.0, t_to: float = 0.0) -> list[list[float]]:
        """[[t, v], ...] 时间升序。内存窗口足够时直接返回。"""
        r = self.ring(series)
        if not t_from and not t_to and len(r) >= limit:
            pts = list(r)[-limit:]
        else:
            pts = self.db_history(series, limit, t_from, t_to)
            if not pts and not t_from and not t_to:
                pts = list(r)[-limit:]
        return [[t, v] for t, v in pts]

    def trim_db(self) -> int:
        """按每序列保留点数清理 SQLite（保留最近 N 点）。返回删除行数。"""
        cur = self._db.execute(
            "WITH ranked AS (SELECT series, t, ROW_NUMBER() OVER (PARTITION BY series ORDER BY t DESC) AS rn FROM points)"
            " DELETE FROM points WHERE (series, t) IN (SELECT series, t FROM ranked WHERE rn > ?)",
            (self.db_retention_points,),
        )
        self._db.commit()
        return cur.rowcount if cur.rowcount and cur.rowcount > 0 else 0

    def series_known(self) -> list[str]:
        rows = self._db.execute("SELECT DISTINCT series FROM points").fetchall()
        return sorted({s for s, in rows} | set(self._ring.keys()))

    def close(self) -> None:
        try:
            if self._pending:
                self._db.executemany("INSERT OR REPLACE INTO points(series, t, v) VALUES (?,?,?)", self._pending)
                self._pending = []
            self._db.commit()
            self._db.close()
        except Exception:
            pass

    def stats(self) -> dict[str, Any]:
        try:
            n = self._db.execute("SELECT COUNT(*) FROM points").fetchone()[0]
        except sqlite3.Error:
            n = 0
        return {"db_points": n, "series": len(self._ring), "buffered": len(self._pending)}


def export_json(payload: Any) -> str:
    return json.dumps(payload, ensure_ascii=False, separators=(",", ":"))
