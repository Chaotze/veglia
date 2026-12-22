"""预测引擎测试：覆盖发布端的全部 10 种生成模式 + 不规则采样 + 回放数据。

运行：cd analyzer && uv run pytest -q
"""
import json
import math
from pathlib import Path

import numpy as np
import pytest

from analyzer import model

TWO_PI = 2 * math.pi


def synth(pattern: str, n: int = 2400, dt: float = 1.0, seed: int = 1):
    """与发布端 gen.c 对应的合成序列（无裁剪）。"""
    t = dt * np.arange(n)
    rng = np.random.default_rng(seed)
    if pattern == "sine":
        y = 25 + 5 * np.sin(TWO_PI * t / 60) + rng.normal(0, 0.3, n)
    elif pattern == "diurnal":
        y = 20 + 6 * np.sin(TWO_PI * t / 300) + 1.5 * np.sin(2 * TWO_PI * t / 300 + 1.3) + 0.5 * np.sin(TWO_PI * t / (7.3 * 300) + 1) + rng.normal(0, 0.4, n)
    elif pattern == "square":
        y = 10 + 4 * np.sign(np.sin(TWO_PI * t / 40)) + rng.normal(0, 0.2, n)
    elif pattern == "sawtooth":
        y = 50 + 20 * ((t / 90) % 1.0) - 10 + rng.normal(0, 0.5, n)
    elif pattern == "triangle":
        y = 4 + 1.5 * (2 * np.abs(2 * ((t / 1800) % 1.0) - 1) - 1) + rng.normal(0, 0.02, n)
    elif pattern == "noise":
        y = rng.normal(10, 2, n)
    elif pattern == "random_walk":
        y = 100 + np.cumsum(rng.normal(0, 0.3, n)) + rng.normal(0, 0.5, n)
    elif pattern == "ramp":
        y = 5 + 0.01 * t + rng.normal(0, 0.2, n)
    elif pattern == "constant":
        y = 42 + rng.normal(0, 0.1, n)
    elif pattern == "pulse":
        y = 1 + (rng.random(n) < 0.01) * 10 + rng.normal(0, 0.05, n)
    else:
        raise ValueError(pattern)
    return t, y


def future(pattern: str, t0: float, n: int, dt: float = 1.0, seed: int = 2):
    t, y = synth(pattern, n=n + int(t0 / dt), dt=dt, seed=seed)
    m = t >= t0
    return t[m], y[m]


# ---------------------------------------------------------------- 周期类
@pytest.mark.parametrize("pattern,true_period,r2_min,tol", [
    ("sine", 60, 0.97, 0.02),
    ("diurnal", 300, 0.95, 0.03),
    ("square", 40, 0.80, 0.03),
    ("sawtooth", 90, 0.85, 0.03),
    ("triangle", 1800, 0.95, 0.05),
])
def test_periodic_patterns(pattern, true_period, r2_min, tol):
    # triangle 默认周期 1800 s，引擎需 ≥1.8 个周期才可检测，取 3.6 个周期
    n = 6500 if pattern == "triangle" else 2400
    t, y = synth(pattern, n=n)
    f = model.fit(t, y)
    assert f is not None and f.state == "ok"
    assert f.periods, f"{pattern}: 未检测到周期"
    p1 = min(f.periods, key=lambda p: abs(p["period"] - true_period))
    assert abs(p1["period"] - true_period) / true_period < tol, (pattern, [p["period"] for p in f.periods])
    assert f.r2 >= r2_min, (pattern, f.r2)
    # 拟合曲线与历史贴合：拟合值与观测的平均绝对偏差 ≤ 2.5σ
    resid = np.abs(f.grid_t * 0 + (f.fitted - np.interp(f.grid_t, t, y)))
    assert np.nanmean(resid) <= 2.5 * f.sigma + 0.05 * (np.max(y) - np.min(y)) * 0.1
    # 预测：1 个周期内的平均误差不超过 3σ（带内覆盖率 ≥ 90%）
    horizon = true_period
    tf, yf = future(pattern, t[-1] + 1, int(horizon))
    fc = f.forecast(horizon)
    idx = np.round((tf - fc["t0"]) / fc["dt"]).astype(int)
    idx = idx[(idx >= 0) & (idx < len(fc["y"]))]
    lo, hi, mu = fc["lo"][idx], fc["hi"][idx], fc["y"][idx]
    cover = np.mean((yf[: len(idx)] >= lo) & (yf[: len(idx)] <= hi))
    assert cover >= 0.90, (pattern, cover)
    assert np.mean(np.abs(yf[: len(idx)] - mu)) <= 3 * f.sigma + 0.02 * (np.max(y) - np.min(y))


def test_two_incommensurate_periods():
    t = np.arange(3000.0)
    rng = np.random.default_rng(5)
    y = 30 + 4 * np.sin(TWO_PI * t / 100) + 2 * np.sin(TWO_PI * t / 37 + 0.7) + rng.normal(0, 0.2, len(t))
    f = model.fit(t, y)
    periods = sorted(p["period"] for p in f.periods)
    assert len(periods) >= 2, periods
    assert abs(periods[0] - 37) / 37 < 0.05 and abs(periods[1] - 100) / 100 < 0.05
    assert f.r2 > 0.97


# ---------------------------------------------------------------- 非周期类
def test_noise_has_no_period_and_band_covers():
    t, y = synth("noise")
    f = model.fit(t, y)
    assert f is not None and f.periods == []
    assert f.r2 < 0.15
    tf, yf = future("noise", t[-1] + 1, 300)
    fc = f.forecast(300)
    idx = np.round((tf - fc["t0"]) / fc["dt"]).astype(int)
    idx = idx[(idx >= 0) & (idx < len(fc["y"]))]
    cover = np.mean((yf[: len(idx)] >= fc["lo"][idx]) & (yf[: len(idx)] <= fc["hi"][idx]))
    assert 0.88 <= cover <= 0.999, cover


def test_random_walk_band_grows():
    t, y = synth("random_walk")
    f = model.fit(t, y)
    fc = f.forecast(600)
    width = fc["hi"] - fc["lo"]
    assert width[-1] > width[0] * 1.5, (width[0], width[-1])


def test_ramp_recovers_trend():
    t, y = synth("ramp")
    f = model.fit(t, y)
    assert abs(f.trend_per_hour - 36.0) / 36.0 < 0.08, f.trend_per_hour
    assert f.r2 > 0.97
    fc = f.forecast(600)
    assert abs(fc["y"][-1] - (y[-1] + 6.0)) < 1.5  # 0.01/s × 600 s = 6


def test_constant_series():
    t, y = synth("constant")
    f = model.fit(t, y)
    fc = f.forecast(120)
    assert np.all(np.abs(fc["y"] - 42) < 1.0)
    assert f.sigma < 0.5


def test_pulse_spikes_flagged_as_anomalies():
    t, y = synth("pulse")
    f = model.fit(t, y)
    spikes = np.flatnonzero(y > 5)
    assert len(spikes) > 5
    mu = f.predict(t[spikes])
    z = (y[spikes] - mu) / f.sigma
    assert np.mean(np.abs(z) > 4) >= 0.7, np.mean(np.abs(z) > 4)


# ---------------------------------------------------------------- 数据质量问题
def test_irregular_sampling_and_gaps():
    t, y = synth("sine", n=2000)
    rng = np.random.default_rng(9)
    tj = t + rng.uniform(-0.3, 0.3, len(t))
    keep = np.ones(len(t), bool)
    keep[900:1100] = False  # 200 s 缺口
    tj, yj = tj[keep], y[keep]
    f = model.fit(tj, yj)
    assert f is not None
    assert abs(f.periods[0]["period"] - 60) / 60 < 0.05
    assert f.r2 > 0.95


def test_examples_replay_data_fits():
    """用 examples/ 真实样本（10/20/30 分钟不规则采样）验证：能检测日周期并给出高 R²。"""
    base = Path(__file__).resolve().parents[2] / "examples"
    if not (base / "temperature.txt").exists():
        pytest.skip("examples/ 不存在")
    pts = {}
    for line in (base / "temperature.txt").read_text(encoding="utf-8", errors="replace").splitlines():
        line = line.strip()
        if not line:
            continue
        for k, v in json.loads(line).items():
            if v not in ("", None):
                pts[k] = float(v)
    import datetime as dtm

    t = np.array([dtm.datetime.fromisoformat(k).replace(tzinfo=dtm.timezone.utc).timestamp() for k in sorted(pts)])
    y = np.array([pts[k] for k in sorted(pts)])
    f = model.fit(t[-2000:], y[-2000:])
    assert f is not None
    p1 = f.periods[0]["period"]
    assert abs(p1 - 86400) / 86400 < 0.05, p1
    assert f.r2 > 0.6, f.r2  # 真实气象：日周期 + 天气尺度扰动，R² 仍应显著


def test_warming_below_min_points():
    t, y = synth("sine", n=30)
    assert model.fit(t, y) is None
    f = model.warming_fit(t, y)
    assert f.state == "warming" and f.forecast(60)["y"][0] == pytest.approx(y[-1])


def test_summary_json_serializable():
    t, y = synth("sine")
    f = model.fit(t, y)
    s = f.summary()
    json.dumps(s)
    json.dumps(f.fitted_tail())
    json.dumps({k: (v.tolist() if hasattr(v, "tolist") else v) for k, v in f.forecast(60).items()})
