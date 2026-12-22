"""model.py — 自适应预测引擎（纯 numpy）

模型：y(t) = a + b·t + Σ_p Σ_k [ c·sin(2πk t/P) + d·cos(2πk t/P) ] + r(t),  r(t) ~ AR(1)

流程：
1. to_grid()        不规则采样 → 等间隔网格（中位数间隔），缺口（>3×间隔）标记为 NaN
2. detect_periods() 线性去趋势 → FFT 功率谱找峰 → ACF 细化周期 → 半周期负相关校验（排除随机游走的 1/f² 假峰）
3. fit()            候选模型（无周期 / P1×K / P1×K + P2×K2）按 BIC 选择；抗离群 σ（MAD）；AR(1) 系数 φ
4. forecast()       外推均值 + AR(1) 残差衰减；置信带按 AR(1) 多步预测误差方差增长
"""
from __future__ import annotations

import math
from dataclasses import dataclass, field
from typing import Any

import numpy as np

MIN_POINTS = 40  # 少于此点数处于 warming 状态


@dataclass
class Fit:
    state: str  # warming | ok
    n: int
    dt: float
    t_start: float
    t_end: float
    periods: list[dict[str, Any]]
    trend_per_hour: float
    intercept: float
    r2: float
    sigma: float
    phi: float
    warn: str = ""
    grid_t: np.ndarray = field(default=None, repr=False)
    fitted: np.ndarray = field(default=None, repr=False)
    coef: np.ndarray = field(default=None, repr=False)
    basis: list = field(default_factory=list, repr=False)

    # ---------- 序列化 ----------
    def summary(self) -> dict[str, Any]:
        return {
            "state": self.state,
            "n": self.n,
            "dt": round(self.dt, 6),
            "window_n": self.n,
            "window_s": round(self.t_end - self.t_start, 3) if self.n else 0,
            "periods": [{"period": round(p["period"], 3), "amp": round(p.get("amp", 0.0), 6), "harmonics": p["harmonics"]} for p in self.periods],
            "trend_per_hour": round(self.trend_per_hour, 6),
            "r2": round(self.r2, 4),
            "sigma": round(self.sigma, 6),
            "phi": round(self.phi, 4),
            "warn": self.warn,
        }

    def fitted_tail(self, max_points: int = 120) -> dict[str, Any] | None:
        if self.grid_t is None or self.fitted is None or len(self.grid_t) == 0:
            return None
        g = self.grid_t[-max_points:]
        f = self.fitted[-max_points:]
        return {"t0": float(g[0]), "dt": float(self.dt), "y": [round(float(v), 6) for v in f]}

    def predict(self, t: np.ndarray | float) -> np.ndarray:
        X, _ = design_matrix(np.atleast_1d(np.asarray(t, dtype=float)), self.t_start, self.periods)
        return X @ self.coef

    def forecast(self, horizon_s: float, max_points: int = 400) -> dict[str, Any]:
        """返回 {t0, dt, y, lo, hi}，含 AR(1) 残差外推与 95% 置信带。"""
        step = float(self.dt)
        if step <= 0:
            step = 1.0
        total = max(1, int(round(horizon_s / step)))
        stride = max(1, int(math.ceil(total / max_points)))
        h = max(1, int(math.ceil(total / stride)))
        steps = stride * np.arange(1, h + 1)  # 以 step 为单位的步数
        tf = self.t_end + steps * step
        if self.state == "ok" and self.coef is not None:
            X, _ = design_matrix(tf, self.t_start, self.periods)
            y = X @ self.coef
            # AR(1)：以最后一个残差为起点衰减
            r_last = float(getattr(self, "_last_resid", 0.0))
            y = y + r_last * np.power(self.phi, steps)
            var_innov = self.sigma**2 * max(1e-6, 1.0 - self.phi**2)
            var_h = var_innov * (1.0 - np.power(self.phi, 2 * steps)) / max(1e-6, 1.0 - self.phi**2)
        else:
            y = np.full(h, self.intercept)
            var_h = np.full(h, self.sigma**2)
        half = 1.96 * np.sqrt(np.maximum(var_h, 1e-18)) * float(getattr(self, "cal_scale", 1.0))
        return {
            "t0": float(tf[0]),
            "dt": float(step * stride),
            "t": tf,
            "y": y,
            "lo": y - half,
            "hi": y + half,
        }


# ------------------------------------------------------------------ 重采样
def to_grid(t: np.ndarray, y: np.ndarray, max_points: int = 12000) -> tuple[np.ndarray, np.ndarray, float]:
    t = np.asarray(t, dtype=float)
    y = np.asarray(y, dtype=float)
    order = np.argsort(t, kind="stable")
    t, y = t[order], y[order]
    if len(t) > 1:
        keep = np.concatenate([[True], np.diff(t) > 1e-9])
        t, y = t[keep], y[keep]
    n = len(t)
    if n < 3:
        return t, y, (float(t[1] - t[0]) if n > 1 else 1.0)
    d = np.diff(t)
    dt = float(np.median(d))
    if not np.isfinite(dt) or dt <= 0:
        dt = 1.0
    span = float(t[-1] - t[0])
    step = dt
    if span / step > max_points:
        step = span / max_points
    g = np.arange(t[-1] - span, t[-1] + step * 0.5, step)
    g = g[g <= t[-1] + 1e-9]
    yg = np.interp(g, t, y)
    # 缺口：网格点落在 > 3×dt 的采样空隙内部 → NaN
    idx = np.clip(np.searchsorted(t, g), 1, n - 1)
    gap = t[idx] - t[idx - 1]
    yg = np.where(gap > 3 * dt * 1.0001, np.nan, yg)
    good = np.flatnonzero(~np.isnan(yg))
    if len(good):
        g, yg = g[good[0]:good[-1] + 1], yg[good[0]:good[-1] + 1]
    return g, yg, float(step)


# ------------------------------------------------------------------ 周期检测
def _acf(x: np.ndarray, max_lag: int) -> np.ndarray:
    x = x - x.mean()
    n = len(x)
    f = np.fft.rfft(x, 2 * n)
    ac = np.fft.irfft(f * np.conj(f))[: max_lag + 1]
    if len(ac) == 0 or ac[0] <= 0:
        return np.zeros(max_lag + 1)
    acf = ac / ac[0]
    # 去偏：有偏 ACF 按 (n-k)/n 衰减，长周期（接近半窗）会被系统性压低
    k = np.arange(len(acf))
    denom = np.maximum(1.0 - k / n, 0.1)  # k > 0.9n 时钳制，避免噪声放大
    acf = acf / denom
    return np.clip(acf, -1.5, 1.5)


def _harmonic_of(P: float, periods: list[dict], tol: float = 0.06) -> bool:
    for p in periods:
        r = max(P / p["period"], p["period"] / P)
        if abs(r - round(r)) < tol:
            return True
    return False


def _period_score(sig: np.ndarray, P: float, dt: float) -> float:
    """周期局部评分：用 [1, sin, cos] 最小二乘拟合 sig，返回解释方差比例（0~1）。"""
    n = len(sig)
    t = np.arange(n) * dt
    X = np.vstack([np.ones(n), np.sin(2 * np.pi * t / P), np.cos(2 * np.pi * t / P)]).T
    coef, *_ = np.linalg.lstsq(X, sig, rcond=None)
    resid = sig - X @ coef
    ss = float(sig @ sig)
    return 1.0 - float(resid @ resid) / ss if ss > 1e-18 else 0.0


def _refine_period(sig: np.ndarray, P: float, dt: float, span: float = 0.02) -> float:
    """在 ±span 范围内网格搜索使 2 次谐波拟合残差最小的周期。

    纯 [1,sin,cos] 评分对三角波/方波等非正弦波形有系统偏置；
    2 次谐波的残差最小化对波形形状更中性，可把周期误差压到 ~0.05%。
    """
    n = len(sig)
    t = np.arange(n) * dt

    def rss(p: float) -> float:
        w = 2 * np.pi / p
        X = np.vstack([np.ones(n), np.sin(w * t), np.cos(w * t), np.sin(2 * w * t), np.cos(2 * w * t)]).T
        coef, *_ = np.linalg.lstsq(X, sig, rcond=None)
        r = sig - X @ coef
        return float(r @ r)

    grid = P * (1 + np.linspace(-span, span, 25))
    vals = [rss(p) for p in grid]
    i = int(np.argmin(vals))
    # 细化一轮
    step = grid[1] - grid[0]
    grid2 = grid[i] + np.linspace(-step, step, 21)
    vals2 = [rss(p) for p in grid2]
    return float(grid2[int(np.argmin(vals2))])


def _primary_period(sig: np.ndarray, dt: float, nmin_cycles: float = 1.8) -> dict | None:
    """在（已去趋势/已扣除已知成分的）信号上检测最强的单一周期。

    FFT 加汉宁窗找峰 → 抛物线插值细化频率 → ACF 在 ±4% 窗口内验证。
    候选周期取 ACF argmax(k·dt) 与 FFT 插值(P_fft) 两者，按局部解释方差择优
    （双分量信号会让 ACF 峰漂移，FFT 插值无偏但长周期略粗）。
    返回 {period, share} 或 None。
    """
    n = len(sig)
    if n < 16:
        return None
    if np.std(sig) < 1e-12:
        return None
    win = np.hanning(n)
    pw = np.abs(np.fft.rfft(sig * win)) ** 2
    freqs = np.fft.rfftfreq(n, d=dt)
    pmin = max(4 * dt, 2.0)
    pmax = n * dt / nmin_cycles  # 至少 ~1.8 个周期才可靠
    band = (freqs > 0) & (freqs >= 1.0 / pmax) & (freqs <= 1.0 / pmin)
    if band.sum() < 2:
        return None
    fb, pb = freqs[band], pw[band]
    total = float(pb.sum()) or 1.0
    med = float(np.median(pb)) or 1e-30
    acf = _acf(sig, max(8, n - 2))
    for cand in np.argsort(pb)[::-1][:10]:
        share = float(pb[cand] / total)
        if share < 0.10 and pb[cand] < 6 * med:
            continue
        f = float(fb[cand])
        # 抛物线插值（对数功率）细化峰位
        i = int(np.flatnonzero(freqs >= f)[0])
        P_fft = 1.0 / f
        if 1 <= i < len(pw) - 1:
            a, b, c = math.log(pw[i - 1] + 1e-300), math.log(pw[i] + 1e-300), math.log(pw[i + 1] + 1e-300)
            den = a - 2 * b + c
            if den < -1e-12:
                d = 0.5 * (a - c) / den
                if abs(d) <= 0.5:
                    Pf = (i + d) * (freqs[1] - freqs[0])
                    if Pf > 0:
                        P_fft = 1.0 / Pf
        if not (pmin <= P_fft <= pmax):
            P_fft = P_fft if pmin <= P_fft <= pmax else 1.0 / f
        # ACF 验证：±4% 窗口内应有峰
        lag0 = int(round(P_fft / dt))
        lo = max(3, int(lag0 * 0.96))
        hi = min(len(acf) - 1, max(lo + 1, int(lag0 * 1.04)))
        if hi <= lo:
            continue
        k = lo + int(np.argmax(acf[lo:hi + 1]))
        if acf[k] < 0.25:
            continue
        P_acf = float(k * dt)
        # 两个候选按局部解释方差择优，再精细优化（消除非正弦波形的周期偏置）
        P = max((P_acf, P_fft), key=lambda p: _period_score(sig, p, dt))
        P = _refine_period(sig, P, dt)
        # 半周期负相关校验：排除随机游走的 1/f² 假峰
        half = max(1, int(P / dt / 2))
        if half < len(acf) and acf[half] > 0.25:
            continue
        return {"period": P, "share": share, "amp": 0.0, "harmonics": 1}
    return None


def detect_periods(g: np.ndarray, y: np.ndarray, dt: float, max_periods: int = 2) -> list[dict]:
    """迭代残差检测：先找主周期，拟合（趋势+谐波）并扣除后在残差中找次周期。

    次周期在残差中检测，避免被主周期在 ACF/频谱上的旁瓣淹没（不可通约双周期）。
    """
    n = len(g)
    if n < 16:
        return []
    idx = np.arange(n)
    good = ~np.isnan(y)
    if good.sum() < 12:
        return []
    yy = np.interp(idx, idx[good], y[good])
    yy = yy - yy.mean()
    if np.std(yy) < 1e-12:
        return []
    A = np.vstack([idx, np.ones(n)]).T
    base = A @ np.linalg.lstsq(A, yy, rcond=None)[0]  # 线性趋势
    resid = yy - base
    found: list[dict] = []
    for _ in range(max_periods):
        cand = _primary_period(resid, dt)
        if cand is None or _harmonic_of(cand["period"], found):
            break
        found.append(cand)
        # 扣除已找到成分（趋势 + 各周期 2 次谐波），再检测下一个
        X, _ = design_matrix(idx.astype(float), 0.0, [dict(p, harmonics=2) for p in found])
        coef, *_ = np.linalg.lstsq(X, yy, rcond=None)
        resid = yy - X @ coef
        if np.std(resid) < 1e-12:
            break
    for p in found:  # 还原谱占比（按最后一次的残差谱无意义，简单保留首个占比）
        p.setdefault("harmonics", 1)
    return found


# ------------------------------------------------------------------ 设计矩阵与拟合
def design_matrix(t: np.ndarray, t0: float, periods: list[dict]) -> tuple[np.ndarray, list]:
    cols = [np.ones_like(t), (t - t0) / 3600.0]
    basis: list = []
    for p in periods:
        for k in range(1, int(p.get("harmonics", 1)) + 1):
            cols.append(np.sin(2 * np.pi * k * t / p["period"]))
            cols.append(np.cos(2 * np.pi * k * t / p["period"]))
            basis.append((p["period"], k))
    return np.vstack(cols).T, basis


def _fit_config(g: np.ndarray, yg: np.ndarray, mask: np.ndarray, periods: list[dict]):
    X, basis = design_matrix(g, g[0], periods)
    Xm, ym = X[mask], yg[mask]
    coef, *_ = np.linalg.lstsq(Xm, ym, rcond=None)
    resid = ym - Xm @ coef
    rss = float(resid @ resid)
    n, k = len(ym), X.shape[1]
    bic = n * math.log(rss / n + 1e-18) + k * math.log(n)
    return bic, periods, X, basis, coef, resid


def fit(t: np.ndarray, y: np.ndarray, max_harmonics: int = 6, calibrate: bool = True) -> Fit | None:
    g, yg, dt = to_grid(t, y)
    mask = ~np.isnan(yg)
    if mask.sum() < MIN_POINTS:
        return None
    n = int(mask.sum())
    cands = detect_periods(g, yg, dt)
    configs: list[list[dict]] = [[]]
    if cands:
        for K in range(1, max_harmonics + 1):
            configs.append([dict(cands[0], harmonics=K)])
        if len(cands) > 1:
            for K in range(1, 4):
                for K2 in range(1, 5):
                    configs.append([dict(cands[0], harmonics=K), dict(cands[1], harmonics=K2)])
    best = None
    for periods in configs:  # 复杂度递增，BIC 需改善 ≥2 才接受更复杂模型
        res = _fit_config(g, yg, mask, periods)
        if best is None or res[0] < best[0] - 2.0:
            best = res
    bic, periods, X, basis, coef, resid = best
    fitted = X @ coef
    ym = yg[mask]
    sigma = float(np.std(resid))
    mad = float(np.median(np.abs(resid - np.median(resid))) * 1.4826)
    if mad > 0:
        sigma = min(sigma, 2.0 * mad)
    rngv = float(np.nanmax(yg) - np.nanmin(yg))
    sigma = max(sigma, 1e-9, 0.002 * rngv)
    if len(resid) > 10 and np.std(resid) > 1e-12:
        phi = float(np.corrcoef(resid[:-1], resid[1:])[0, 1])
        phi = max(-0.95, min(0.98, phi)) if np.isfinite(phi) else 0.0
    else:
        phi = 0.0
    sstot = float(np.sum((ym - ym.mean()) ** 2))
    r2 = 1.0 - float(resid @ resid) / sstot if sstot > 0 else 0.0
    j = 2
    for p in periods:
        p["amp"] = float(math.hypot(coef[j], coef[j + 1]))
        j += 2 * p["harmonics"]
    warn = ""
    if not periods and r2 < 0.3:
        warn = "未检测到显著周期，按趋势 + 随机过程预测"
    f = Fit(
        state="ok", n=n, dt=dt, t_start=float(g[0]), t_end=float(g[-1]), periods=periods,
        trend_per_hour=float(coef[1]) if len(coef) > 1 else 0.0, intercept=float(coef[0]),
        r2=float(r2), sigma=sigma, phi=phi, warn=warn, grid_t=g, fitted=fitted, coef=coef, basis=basis,
    )
    # 记录最后一个有效残差，供 AR(1) 外推
    idx_last = int(np.flatnonzero(mask)[-1])
    f._last_resid = float(yg[idx_last] - fitted[idx_last])
    if calibrate:
        _calibrate_band(f, t, y, max_harmonics)
    return f


def _calibrate_band(f: Fit, t: np.ndarray, y: np.ndarray, max_harmonics: int) -> None:
    """留出自校准：用前 75% 窗口拟合，外推到留出的尾部 25%，度量实际预测
    误差与理论带宽之比（95 分位），作为最终预测置信带的放大系数。

    周期估计偏差、波形突变、模型欠拟合带来的系统性预测误差不服从 AR(1)
    方差增长假设，实测校准对所有模式自动成立。
    """
    f.cal_scale = 1.0
    t = np.asarray(t, dtype=float)
    y = np.asarray(y, dtype=float)
    span = float(f.t_end - f.t_start)
    if span <= 0 or f.state != "ok":
        return
    cal_s = max(f.dt * 30, span * 0.25)
    if span - cal_s < f.dt * MIN_POINTS:
        return
    m = t <= (f.t_end - cal_s)
    if m.sum() < MIN_POINTS:
        return
    f2 = fit(t[m], y[m], max_harmonics=max_harmonics, calibrate=False)
    if f2 is None or f2.state != "ok":
        return
    tfu = np.asarray(f.grid_t, dtype=float)
    hold = tfu > f2.t_end
    if hold.sum() < 10:
        return
    fc2 = f2.forecast(float(tfu[hold][-1] - f2.t_end + f2.dt))
    mu2 = np.interp(tfu[hold], fc2["t"], fc2["y"])
    y_hold = np.interp(tfu[hold], t, y)
    th = np.sqrt(np.maximum(1.0 - np.power(f2.phi, 2.0 * np.maximum(1, np.round((tfu[hold] - f2.t_end) / f2.dt))), 1e-9))
    band2 = 1.96 * f2.sigma * th
    ratio = np.abs(y_hold - mu2) / band2
    s = float(np.quantile(ratio, 0.95))
    f.cal_scale = float(min(3.0, max(1.0, s)))


def warming_fit(t: np.ndarray, y: np.ndarray) -> Fit:
    """样本不足时的基线模型：以最近值为预测，±1.96σ（观测标准差，下限量程 1%）。"""
    t = np.asarray(t, dtype=float)
    y = np.asarray(y, dtype=float)
    if len(t) > 1:
        dt = float(np.median(np.diff(t)))
    else:
        dt = 1.0
    last = float(y[-1]) if len(y) else 0.0
    rngv = float(np.nanmax(y) - np.nanmin(y)) if len(y) else 1.0
    sigma = max(float(np.std(y)) if len(y) > 1 else 0.0, 0.01 * rngv, 1e-6)
    return Fit(state="warming", n=int(len(t)), dt=dt, t_start=float(t[0]) if len(t) else 0.0,
               t_end=float(t[-1]) if len(t) else 0.0, periods=[], trend_per_hour=0.0, intercept=last,
               r2=0.0, sigma=sigma, phi=0.0, warn="样本不足，采集中", grid_t=t, fitted=None, coef=None)


def horizon_for(f: Fit, multiplier: float = 2.0, lo_s: float = 60.0, hi_s: float = 3 * 3600.0) -> float:
    """预测时域：2 个主周期（默认），限制在 [1 分钟, 3 小时]。"""
    if f.periods:
        h = multiplier * min(p["period"] for p in f.periods)
    else:
        h = max(120.0, 60 * f.dt)
    return float(min(hi_s, max(lo_s, h)))


def window_points_for(f: Fit | None, n_total: int, min_points: int = 200) -> int:
    """拟合窗口点数自适应：
    - 无历史模型：先用最近 2000 点；
    - 检出周期：取 ≥3.5 个主周期；
    - 有数据但未检出周期（warn）：窗口倍增以便发现更长周期，上限 12000。
    """
    MAX_WIN = 12000
    if f is None:
        return min(n_total, 2000)
    if not f.periods:
        if f.warn and f.n < MAX_WIN:
            return min(n_total, MAX_WIN, max(min_points, int(f.n * 2)))
        return min(n_total, max(min_points, f.n))
    need = int(3.5 * min(p["period"] for p in f.periods) / max(f.dt, 1e-9))
    return int(min(MAX_WIN, max(min_points, need)))
