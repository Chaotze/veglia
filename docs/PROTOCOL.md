# Veglia 数据协议与接口契约

> 三端（发布端 / 分析端 / 订阅端）共同遵守。所有 MQTT 载荷均为 UTF-8 JSON，`schema` 字段标明版本。

## 1. MQTT 约定

| 项 | 取值 |
|---|---|
| Broker | Eclipse Mosquitto 2.x（容器 `eclipse-mosquitto`，或独立安装） |
| 协议版本 | **MQTT 5.0**（三端客户端均以 v5 建连） |
| 遥测 QoS | 1（至少一次） |
| 保活 | 30 s |
| 会话 | `clean_start=false`，`session_expiry=600 s`（断线期间保留会话） |

### 1.1 Topic 结构

```
veglia/{region}/{device}/{metric}                      发布端 → 遥测（每指标一条消息）
veglia/{region}/{device}/status                        发布端 → 设备状态（retained，LWT 下线）
veglia/analyzer/{region}/{device}/{metric}/model       分析端 → 模型卡片 + 预测（retained）
veglia/analyzer/{region}/{device}/{metric}/stats       分析端 → 滚动统计（每 5 s）
veglia/analyzer/{region}/{device}/{metric}/anomaly     分析端 → 异常事件
veglia/analyzer/health                                 分析端 → 心跳（retained，LWT 下线）
```

- `region`、`device`、`metric` 均为 `[A-Za-z0-9_-]+`，不含 `/`、`+`、`#`、空格。
- 序列标识 `series = "{region}/{device}/{metric}"`（如 `campus-a/pub-01/temperature`）。
- 分析端使用 **共享订阅** `$share/analyzers/veglia/+/+/+`，多副本时可水平分摊。

### 1.2 MQTT 5 属性使用

| 位置 | 属性 |
|---|---|
| CONNECT | `session_expiry_interval=600`；`will_delay_interval=3` |
| 遗嘱 | topic=`…/status`，payload=`{"schema":1,"online":false,…}`，retain |
| PUBLISH 遥测 | `payload_format_indicator=1`、`content_type=application/json`、`message_expiry_interval=300`、`user_property: schema=1`、`user_property: src=publisher` |
| PUBLISH 分析结果 | 同上，`src=analyzer`；model 为 retained |

### 1.3 遥测载荷 `veglia/{region}/{device}/{metric}`

```json
{
  "schema": 1,
  "ts": 1732867200.123,
  "sent_at": 1732867200.456,
  "seq": 42,
  "region": "campus-a",
  "device": "pub-01",
  "metric": "temperature",
  "label": "温度",
  "unit": "°C",
  "cat": "env",
  "type": "float",
  "pattern": "diurnal",
  "value": 23.4
}
```

- `ts`：**数据时间**（epoch 秒，小数）。生成模式 = 采样时刻；样本模式 = `examples` 中的原始时间戳。
- `sent_at`：实际发出时间。分析端一律以 `ts` 作为时间轴，这样样本回放加速时预测仍在数据时间域内进行。
- `type`：`float` | `int` | `bool`；`bool` 时 `value` 为 JSON 布尔。

### 1.4 设备状态 `veglia/{region}/{device}/status`（retained）

```json
{"schema":1,"online":true,"ts":1732867200,"region":"campus-a","device":"pub-01",
 "mode":"generate","tick_ms":1000,"metrics":6,"uptime_s":120.5,"version":"1.0.0"}
```

### 1.5 分析端模型卡片 `…/model`（retained）

```json
{
  "schema": 1, "ts": 1732867260.0, "series": "campus-a/pub-01/temperature",
  "region": "campus-a", "device": "pub-01", "metric": "temperature", "unit": "°C", "type": "float",
  "state": "ok",
  "n": 1200, "dt": 1.0, "window_n": 1200,
  "periods": [{"period": 120.0, "amp": 5.9}, {"period": 600.0, "amp": 0.4}],
  "trend_per_hour": 0.3, "r2": 0.991, "sigma": 0.31, "phi": 0.12,
  "horizon_s": 240,
  "forecast": {"t0": 1732867260.0, "dt": 1.0, "y": [...], "lo": [...], "hi": [...]},
  "fitted_tail": {"t0": 1732867140.0, "dt": 1.0, "y": [...]},
  "anomalies_last_hour": 2, "fitted_at": 1732867260.0
}
```

- `state`：`warming`（样本不足 <40 点，仅给出基线预测）| `ok`。
- `fitted_tail`：最近 120 个点的模型拟合值，用于 UI 把拟合曲线叠在历史曲线上。
- `forecast`：`horizon_s` 秒内的预测均值与 95% 置信带（等间隔 `dt`）。

### 1.6 滚动统计 `…/stats`（每 5 s）

```json
{"schema":1,"ts":...,"series":"...","window_s":300,"count":300,"last":23.4,"mean":23.1,"std":0.8,"min":21.9,"max":24.6,"rate_per_min":60}
```

### 1.7 异常事件 `…/anomaly`

```json
{"schema":1,"ts":...,"series":"...","value":41.2,"expected":23.5,"z":6.1,"kind":"spike"}
```

`kind`：`spike`（单点离群）| `level_shift`（连续 N 点偏离 → 触发重拟合）| `gap`（采样中断）。

### 1.8 分析端心跳 `veglia/analyzer/health`（retained）

```json
{"schema":1,"online":true,"ts":...,"series":6,"devices":1,"ingest_per_min":360,"version":"1.0.0"}
```

## 2. 发布端 HTTP / WebSocket（默认端口 3881）

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/catalog` | 指标目录（分类、单位、范围、默认算法与参数） |
| GET | `/api/config` | 当前配置（broker、身份、模式、tick、样本、生成指标表） |
| PUT | `/api/config` | 局部更新：`broker{url,keepalive,qos}`、`identity{region,device}`、`tick_ms`、`sample{speed,loop}`、`generation{seed}` |
| PUT | `/api/generation/metrics` | 整体替换生成指标表 `{metrics:[{id,enabled,pattern,params}]}` |
| POST | `/api/control` | `{action:"start_generate"\|"start_sample"\|"stop"\|"restart_sample"}` |
| GET | `/api/status` | 连接状态、计数、速率、每指标最近 120 个预览点 |
| GET | `/api/preview` | 仅预览点 |
| WS | `/ws` | 服务端推送：`hello` / `tick` / `status` / `config` |

WS 消息：

```json
{"type":"hello","config":{...},"status":{...}}
{"type":"tick","t":1732867200.1,"seq":42,"values":{"temperature":23.4,"humidity":57.1}}
{"type":"status","status":{...}}
{"type":"config","config":{...}}
```

## 3. 分析端 HTTP / WebSocket（默认端口 3882）

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/health` | 健康与计数 |
| GET | `/api/series` | 所有序列摘要（含 stats 与模型摘要） |
| GET | `/api/series/{series}/history?limit=2000&from=&to=` | 历史点 `[[t,v],...]`（内存优先，回退 SQLite） |
| GET | `/api/series/{series}/model` | 完整模型卡片 |
| GET | `/api/series/{series}/forecast?horizon=` | 指定时域的预测 |
| GET | `/api/anomalies?limit=200` | 最近异常 |
| GET | `/api/devices` | 设备在线状态（来自 status retained 消息） |
| WS | `/ws` | `hello` / `sample`(批量) / `model` / `stats` / `anomaly` / `devices` |

`series` 含 `/`，请求时 URL 编码为 `%2F`；FastAPI 以 `{series:path}` 接收。

## 4. 订阅端 HTTP / WebSocket（默认端口 3883）

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/health` | 健康与 broker 连接状态 |
| GET | `/api/state` | 全量快照：设备、序列摘要、分析端摘要、计数器 |
| GET | `/api/series/{series}/history?limit=` | 订阅端内存中的最近点 |
| GET | `/api/series/{series}/model` | 最新模型卡片 |
| GET | `/api/log?limit=` | 原始 MQTT 消息环形缓冲（订阅展示用） |
| WS | `/ws` | `hello` / `sample`(批量) / `model` / `stats` / `anomaly` / `device` / `analyzer_health` / `log` |

## 5. 端口与默认值

| 组件 | 容器端口 | 宿主机端口（compose） | 环境变量（`VEGLIA_` 前缀） |
|---|---|---|---|
| mosquitto | 1883 | 1883 | — |
| publisher | 3881 | 3881 | `VEGLIA_MQTT_URL=mqtt://mosquitto:1883` `VEGLIA_HTTP_PORT=3881` `VEGLIA_REGION=campus-a` `VEGLIA_DEVICE=pub-01` `VEGLIA_PUB_MODE=generate` `VEGLIA_TICK_MS=1000` `VEGLIA_PUB_METRICS` |
| analyzer | 3882 | 3882 | `VEGLIA_MQTT_HOST=mosquitto` `VEGLIA_MQTT_PORT=1883`（或 `VEGLIA_MQTT_URL`）`VEGLIA_HTTP_PORT=3882` `VEGLIA_DATA_DIR=/data` `VEGLIA_REFIT_S` `VEGLIA_HISTORY` |
| subscriber | 3883 | 3883 | `VEGLIA_MQTT_URL=mqtt://mosquitto:1883` `VEGLIA_HTTP_PORT=3883` |

旧的无前缀变量名（`MQTT_URL`、`HTTP_PORT` 等）仍兼容读取，`VEGLIA_` 前缀优先。

### 5.1 分层配置

优先级（低 → 高）：

```
内置默认 < veglia.ini（共享） < publisher.ini / analyzer.ini / subscriber.ini（各端自有） < 环境变量 < 命令行
```

- 共享文件查找：`$VEGLIA_CONFIG` → `./veglia.ini` → `./config/veglia.ini` → `../config/veglia.ini` → `/etc/veglia/veglia.ini`
- 各端自有文件：`$VEGLIA_PUBLISHER_CONFIG` / `$VEGLIA_ANALYZER_CONFIG` / `$VEGLIA_SUBSCRIBER_CONFIG`（兼容旧的无前缀名）→ 本地 → `config/`
- 各层可同时出现，逐键覆盖。INI 段：`[broker]`（host/port/url/keepalive/qos）、`[publisher]`、`[analyzer]`、`[subscriber]`。模板见 `config/`。
