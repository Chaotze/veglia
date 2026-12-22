<p align="center">
  <img src="docs/assets/logo-1024.png" alt="Veglia" width="120" height="120">
</p>

<h1 align="center">Veglia</h1>

<p align="center">
  <em>意大利语「守夜」。</em><br>
  通过 <strong>MQTT 5</strong> 发布、订阅、分析与预测传感器遥测数据。
</p>

<p align="center">
  <a href="README.md">English</a> · 简体中文
</p>

<p align="center">
  <a href="docs/PROTOCOL.md"><img alt="protocol" src="https://img.shields.io/badge/protocol-MQTT%205-0f62fe"></a>
  <img alt="platforms" src="https://img.shields.io/badge/platforms-macOS%20%7C%20Windows%20%7C%20Linux-161616">
  <img alt="arch" src="https://img.shields.io/badge/arch-amd64%20%7C%20aarch64-161616">
  <img alt="artifacts" src="https://img.shields.io/badge/artifacts-36-24a148">
  <img alt="license" src="https://img.shields.io/badge/license-GPLv3-0f62fe">
</p>

---

Veglia 是一套针对某区域传感器的三段式遥测系统 —— 温度、湿度、气压，以及环境、电力、
设备工况、人体感知等共 70 项指标。每一端都可以作为**桌面应用**运行，也可以作为**无头服务**运行并访问同一套 Web UI。全部基于 MQTT 5。

```mermaid
flowchart LR
  subgraph SRC["传感器指标 · 70 项信号"]
    direction TB
    M1["环境<br/>温度 · 湿度 · 气压"]
    M2["电力<br/>电压 · 电流 · 电能"]
    M3["设备<br/>振动 · 转速 · 倾角"]
    M4["人体<br/>心率 · 血氧 · 体动"]
  end

  PUB["<b>发布端</b><br/>C · mongoose · WebView<br/><small>HTTP/WS :3881</small>"]
  BROKER[["<b>Mosquitto</b><br/>MQTT 5 broker<br/><small>TCP :1883</small>"]]
  ANA["<b>分析端</b><br/>Python · FastAPI · SQLite<br/><small>HTTP/WS :3882</small>"]
  SUB["<b>订阅端</b><br/>Go · paho.golang<br/><small>HTTP/WS :3883</small>"]

  M1 --> PUB
  M2 --> PUB
  M3 --> PUB
  M4 --> PUB
  PUB == "发布 · QoS 1<br/>veglia/{region}/{device}/{metric}" ==> BROKER
  BROKER == "订阅 · veglia/#" ==> ANA
  BROKER == "订阅 · veglia/#" ==> SUB
  ANA -. "预测 · 统计 · 异常<br/>回发 MQTT" .-> BROKER

  classDef src fill:#e3fcf2,stroke:#00b37e,color:#04543f
  classDef pub fill:#d0e2ff,stroke:#0f62fe,color:#0043ce
  classDef broker fill:#dbeafe,stroke:#1d4ed8,color:#1e3a8a
  classDef ana fill:#f6f2ff,stroke:#8a3ffc,color:#491d8b
  classDef sub fill:#fcf4d6,stroke:#b54708,color:#684e00

  class M1,M2,M3,M4 src
  class PUB pub
  class BROKER broker
  class ANA ana
  class SUB sub
```

## 亮点

- **三端一套设计体系。** 参考 Carbon 的 UI Shell —— 48px 常驻顶栏（毛玻璃背景）、3px 选中下划线、
  零圆角、下划线输入框、自托管 IBM Plex —— 所有界面共享，支持明暗双主题。
- **自适应预测。** 趋势 + 傅里叶周期 + AR(1) 残差，配合留出自校准与异常检测，无重依赖。
- **桌面或无头。** 每一端都同时提供：打开原生窗口的 WebView 桌面套壳，以及无头服务
  （默认启用 Web UI，`--no-gui` 关闭自动打开浏览器）。**Windows 版为二合一启动器**：双击打开原生窗口，
  终端运行保持无头，`--gui` 强制打开窗口。
- **36 份发布产物。** 3 端 × 3 平台 × 2 架构 × 2 形态，一个脚本全量构建。

## 界面

三端共用一套设计体系，支持明暗双主题。以下是若干截图：

**发布端 —— 实时遥测与「数据与算法」目录**

| 实时（浅色） | 实时（深色） |
|---|---|
| ![发布端浅色](docs/screenshots/publisher-light.png) | ![发布端深色](docs/screenshots/publisher-dark.png) |

| 数据与算法（浅色） | 数据与算法（深色） |
|---|---|
| ![发布端目录浅色](docs/screenshots/publisher-catalog-light.png) | ![发布端目录深色](docs/screenshots/publisher-catalog-dark.png) |

**分析端 —— 自适应预测引擎**

| 总览（浅色） | 总览（深色） |
|---|---|
| ![分析端浅色](docs/screenshots/analyzer-light.png) | ![分析端深色](docs/screenshots/analyzer-dark.png) |

| 预测详情 —— 历史 · 拟合 · 95% 置信带（浅色） | 预测详情（深色） |
|---|---|
| ![分析端详情浅色](docs/screenshots/analyzer-detail-light.png) | ![分析端详情深色](docs/screenshots/analyzer-detail-dark.png) |

| 异常记录（浅色） | 异常记录（深色） |
|---|---|
| ![分析端异常浅色](docs/screenshots/analyzer-anomalies-light.png) | ![分析端异常深色](docs/screenshots/analyzer-anomalies-dark.png) |

**订阅端 —— 原始 MQTT 数据流与分析结果**

| 实时流（浅色） | 实时流（深色） |
|---|---|
| ![订阅端浅色](docs/screenshots/subscriber-light.png) | ![订阅端深色](docs/screenshots/subscriber-dark.png) |

| 分析结果（浅色） | 分析结果（深色） |
|---|---|
| ![订阅端分析浅色](docs/screenshots/subscriber-analysis-light.png) | ![订阅端分析深色](docs/screenshots/subscriber-analysis-dark.png) |

## 快速开始（Docker Compose）

```bash
docker compose up --build
# 发布端  http://localhost:3881
# 分析端  http://localhost:3882
# 订阅端  http://localhost:3883
```

## 三端

| 端 | 技术栈 | 端口 | 说明 |
|---|---|---|---|
| **发布端** | C · mongoose · WebView | 3881 | 10 种生成算法 × 70 项指标任意组合；回放 `examples/` 真实气象；REST + WS 控制 |
| **分析端** | Python · FastAPI · aiomqtt · numpy | 3882 | SQLite 存储；自适应预测引擎；异常检测；结果回发 MQTT |
| **订阅端** | Go · paho.golang | 3883 | 订阅 `veglia/#`，展示原始流与分析端结果 |
| **Broker** | Eclipse Mosquitto 2.x | 1883 | MQTT 5.0 broker（容器或独立安装） |

## 从源码构建

依赖：C 编译器（macOS 需 WebKit；Linux 需 GTK3 + webkit2gtk-4.1）、Go ≥ 1.27、
[uv](https://docs.astral.sh/uv/)、Docker（broker）。

```bash
# broker
docker run -d -p 1883:1883 \
  -v $PWD/mosquitto/mosquitto.conf:/mosquitto/config/mosquitto.conf eclipse-mosquitto:2

# 发布端 —— 桌面版 / 无头版
make -C publisher            # macOS 桌面版（WebView 窗口）
make -C publisher WEBVIEW=0  # 无头版，浏览器访问 :3881
./publisher/build/publisher

# 分析端
cd analyzer && uv sync --all-groups && uv run pytest -q
uv run veglia-analyzer       # :3882

# 订阅端
cd subscriber && go build -o build/subscriber . && ./build/subscriber   # :3883
```

## 配置体系

三层文件 + 环境变量 + 命令行，优先级从低到高：

```
内置默认 < veglia.ini（共享） < publisher.ini / analyzer.ini / subscriber.ini < 环境变量 < 命令行
```

- 共享文件查找：`$VEGLIA_CONFIG` → `./veglia.ini` → `./config/veglia.ini` → `/etc/veglia/veglia.ini`。
- 各端自有文件：`$PUBLISHER_CONFIG` / `$ANALYZER_CONFIG` / `$SUBSCRIBER_CONFIG` → 本地 → `config/`。
- 模板见 [config/](config/)。

常用环境变量：`MQTT_URL`（或 `MQTT_HOST`/`MQTT_PORT`）、`HTTP_PORT`、`REGION`、`DEVICE`、
`PUB_MODE`（`generate|sample|idle`）、`TICK_MS`、`PUB_METRICS`、`DATA_DIR`、`VEGLIA_GUI`。

## 发布端两种模式

- **生成模式** —— 10 种算法（正弦 / 方波 / 锯齿 / 三角 / 昼夜 / 噪声 / 随机游走 / 斜坡 /
  恒定 / 脉冲）按指标任意组合，参数可在线编辑；内置环境气象站、电力监测、设备工况、人体健康预设。
- **样本模式** —— 回放 `examples/` 中真实的温度 / 湿度 / 气压数据，支持倍速与循环。

## 桌面版与无头版

每一端都有两种形态，行为完全一致：

- **GUI** —— WebView 桌面应用程序，启动后端并打开桌面窗口。macOS 上是
  `Veglia <端>.app`，可直接拖入「应用程序」。
- **无头** —— 纯服务，默认提供 Web UI；加 `--no-gui`（或 `VEGLIA_GUI=0`）关闭自动打开浏览器。

**Windows** 上 GUI 与无头合并为一个启动器 `veglia-<端>.exe`（后端为 `veglia-<端>-server.exe`）：
双击 → 窗口，终端 → 无头，`--gui` → 强制窗口。

## 发布产物（36 份）

一个脚本构建完整矩阵 —— 3 端 × 3 平台（macOS / Windows / Linux）× 2 架构（amd64 / aarch64）
× 2 形态（gui / headless）：

```bash
./release/release.sh --matrix        # 打印 36 项矩阵
./release/release.sh                 # 构建本机可产出的全部项
./release/release.sh subscriber      # 仅某一端
SKIP_LINUX=1 ./release/release.sh    # 跳过依赖 Docker 的 Linux 项
```

| 形态 | macOS | Windows | Linux |
|---|---|---|---|
| **gui** | `Veglia <端>.app`（WebView） | `veglia-<端>.exe` 二合一启动器 + `-server.exe`（WebView2） | `veglia-<端>-gui`（GTK/WebKit） |
| **headless** | `veglia-<端>` | `veglia-<端>.exe` | `veglia-<端>` |

产物输出到 `release/dist/`，命名 `veglia-<端>-<平台>-<架构>-<形态>.{zip,tar.gz}`。
交叉编译使用 `clang -arch`（macOS）、`zig cc` + WebView2 SDK（Windows）、
Docker/`buildx`（Linux）。需要匹配架构 Python 的项（Windows 分析端）由
[GitHub Actions](.github/workflows/release.yml) 补齐。

## 数据协议

三端共同遵守 [docs/PROTOCOL.md](docs/PROTOCOL.md)：Topic 结构、MQTT 5 属性
（遗嘱 / 会话保持 / 消息过期 / 用户属性）、载荷 JSON、HTTP/WS API 契约。

## 目录结构

```
publisher/    C 发布端（mongoose MQTT5/HTTP/WS + WebView + Web UI）
analyzer/     Python 分析端（预测引擎 + FastAPI + SQLite + Web UI）
subscriber/   Go 订阅端（paho.golang MQTT5 + Web UI）
desktop/      跨平台 WebView 桌面壳（GUI 版共用）
mosquitto/    broker 配置
config/       INI 配置模板（共享 + 各端）
examples/     样本数据（真实气象）
docs/         协议与设计体系
docker/       各端 Dockerfile
k8s/          Kubernetes 清单
release/      发布流水线（交叉编译 + 打包）
third_party/  mongoose / webview 源码（见各自 LICENSE）
```

## 许可

本项目以 **GNU 通用公共许可证第 3 版（GPLv3）** 发布，见 [LICENSE](LICENSE)。
随附的第三方组件遵循各自许可证（见各 `third_party/*/LICENSE`）。
