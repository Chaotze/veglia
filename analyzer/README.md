# Veglia 数据分析端

MQTT5 订阅遥测 → SQLite 本地存储 → 自适应预测（趋势 + 傅里叶周期 + AR(1) 残差 + 留出自校准）→ 模型卡片 / 滚动统计 / 异常事件回发 MQTT，并提供 Web UI（:3882）。

## 运行

```bash
bash ../scripts/sync-web.sh   # 生成 analyzer/analyzer/_web_bundle.py（内嵌 Web 资源）
uv sync --all-groups
uv run pytest -q              # 预测引擎 15 项测试
uv run veglia-analyzer        # 仅监听；VEGLIA_MQTT_HOST / VEGLIA_MQTT_PORT / VEGLIA_HTTP_PORT / VEGLIA_DATA_DIR
```

## 预测引擎（analyzer/model.py）

- **重采样**：不规则采样 → 等间隔网格，缺口（> 3×间隔）标记 NaN 而不是硬插值
- **周期检测**：迭代残差法 —— 检测主周期（FFT 汉宁窗找峰 + 抛物线插值 + ACF 验证 + 局部解释方差择优 + 2 次谐波网格精修）→ 拟合扣除后在残差中找次周期（不可通约双周期不被主周期旁瓣淹没）；半周期负相关校验排除随机游走假峰
- **模型选择**：无周期 / 单周期×K / 双周期×(K,K2) 候选按 BIC 择优；σ 用 MAD 抗离群
- **预测**：均值外推 + AR(1) 残差衰减；置信带按 AR(1) 多步误差方差增长 × 留出自校准系数（窗口前 75% 拟合外推到尾部 25%，实测误差 95 分位 / 理论带宽），对周期偏差、波形突变、欠拟合自动放宽
- **窗口自适应**：检出周期取 ≥ 3.5 个主周期；未检出则窗口倍增（上限 12000 点）以发现长周期

覆盖发布端全部 10 种生成模式 + 真实气象样本（tests/test_model.py）。

## 异常检测

- `spike`：单点 |z| > 4
- `level_shift`：连续 ≥ 15 点同向偏离 > 3σ → 事件 + 立即重拟合
- `gap`：采样中断（> max(5s, 6×dt)）
