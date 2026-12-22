<p align="center">
  <img src="docs/assets/logo-1024.png" alt="Veglia" width="120" height="120">
</p>

<h1 align="center">Veglia</h1>

<p align="center">
  <em>Italian for “night watch”.</em><br>
  Publish, subscribe, analyze and forecast sensor telemetry over <strong>MQTT 5</strong>.
</p>

<p align="center">
  English · <a href="README.zh-CN.md">简体中文</a>
</p>

<p align="center">
  <a href="docs/PROTOCOL.md"><img alt="protocol" src="https://img.shields.io/badge/protocol-MQTT%205-0f62fe"></a>
  <img alt="platforms" src="https://img.shields.io/badge/platforms-macOS%20%7C%20Windows%20%7C%20Linux-161616">
  <img alt="arch" src="https://img.shields.io/badge/arch-amd64%20%7C%20aarch64-161616">
  <img alt="artifacts" src="https://img.shields.io/badge/artifacts-36-24a148">
  <img alt="license" src="https://img.shields.io/badge/license-GPLv3-0f62fe">
</p>

---

Veglia is a three-part telemetry stack for a region of sensors — temperature, humidity,
pressure and 67 more environmental / power / machine / human metrics. Each part runs as a
**desktop app** or a **headless service** with the same web UI.
Everything speaks MQTT 5.

```mermaid
flowchart LR
  subgraph SRC["Sensor metrics · 70 signals"]
    direction TB
    M1["Environment<br/>temperature · humidity · pressure"]
    M2["Power<br/>voltage · current · energy"]
    M3["Machine<br/>vibration · rpm · tilt"]
    M4["Human<br/>heart-rate · SpO₂ · motion"]
  end

  PUB["<b>Publisher</b><br/>C · mongoose · WebView<br/><small>HTTP/WS :3881</small>"]
  BROKER[["<b>Mosquitto</b><br/>MQTT 5 broker<br/><small>TCP :1883</small>"]]
  ANA["<b>Analyzer</b><br/>Python · FastAPI · SQLite<br/><small>HTTP/WS :3882</small>"]
  SUB["<b>Subscriber</b><br/>Go · paho.golang<br/><small>HTTP/WS :3883</small>"]

  M1 --> PUB
  M2 --> PUB
  M3 --> PUB
  M4 --> PUB
  PUB == "publish · QoS 1<br/>veglia/{region}/{device}/{metric}" ==> BROKER
  BROKER == "subscribe · veglia/#" ==> ANA
  BROKER == "subscribe · veglia/#" ==> SUB
  ANA -. "forecast · stats · anomalies<br/>republish to MQTT" .-> BROKER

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

## Highlights

- **Three ends, one design system.** A Carbon-inspired UI shell — 48px sticky bar with a frosted-glass
  backdrop, 3px active underline, zero radius, underline inputs, self-hosted IBM Plex — shared by every
  screen, in light & dark.
- **Adaptive forecasting.** Trend + Fourier seasonality + AR(1) residuals with hold-out
  self-calibration, plus anomaly detection. No heavy ML dependency.
- **Desktop or headless.** Every end ships both: a WebView desktop shell that opens a native window,
  and a headless server (Web UI on by default, `--no-gui` to disable auto-open). The Windows build is a
  **single dual-mode launcher**: double-click opens the native window, running from a terminal stays headless,
  and `--gui` forces the window.
- **36 release artifacts.** 3 ends × 3 platforms × 2 architectures × 2 forms, built by one script.

## Screens

Every end shares one design system, in light and dark. A few highlights:

**Publisher — live telemetry & the data/algorithm catalog**

| Live (light) | Live (dark) |
|---|---|
| ![publisher light](docs/screenshots/publisher-light.png) | ![publisher dark](docs/screenshots/publisher-dark.png) |

| Data & algorithms (light) | Data & algorithms (dark) |
|---|---|
| ![publisher catalog light](docs/screenshots/publisher-catalog-light.png) | ![publisher catalog dark](docs/screenshots/publisher-catalog-dark.png) |

**Analyzer — adaptive forecast engine**

| Overview (light) | Overview (dark) |
|---|---|
| ![analyzer light](docs/screenshots/analyzer-light.png) | ![analyzer dark](docs/screenshots/analyzer-dark.png) |

| Forecast detail — history · fit · 95% band (light) | Forecast detail (dark) |
|---|---|
| ![analyzer detail light](docs/screenshots/analyzer-detail-light.png) | ![analyzer detail dark](docs/screenshots/analyzer-detail-dark.png) |

| Anomaly log (light) | Anomaly log (dark) |
|---|---|
| ![analyzer anomalies light](docs/screenshots/analyzer-anomalies-light.png) | ![analyzer anomalies dark](docs/screenshots/analyzer-anomalies-dark.png) |

**Subscriber — raw MQTT stream & analyzer output**

| Live stream (light) | Live stream (dark) |
|---|---|
| ![subscriber light](docs/screenshots/subscriber-light.png) | ![subscriber dark](docs/screenshots/subscriber-dark.png) |

| Analysis results (light) | Analysis results (dark) |
|---|---|
| ![subscriber analysis light](docs/screenshots/subscriber-analysis-light.png) | ![subscriber analysis dark](docs/screenshots/subscriber-analysis-dark.png) |

## Quick start (Docker Compose)

```bash
docker compose up --build
# Publisher  http://localhost:3881
# Analyzer   http://localhost:3882
# Subscriber http://localhost:3883
```

## The three ends

| End | Stack | Port | What it does |
|---|---|---|---|
| **Publisher** | C · mongoose · WebView | 3881 | 10 generators × 70 metrics, any combination; replays real weather from `examples/`; REST + WS control |
| **Analyzer** | Python · FastAPI · aiomqtt · numpy | 3882 | SQLite storage; adaptive forecast engine; anomaly detection; republishes results over MQTT |
| **Subscriber** | Go · paho.golang | 3883 | Subscribes to `veglia/#`, renders the raw stream and analyzer output |
| **Broker** | Eclipse Mosquitto 2.x | 1883 | MQTT 5.0 broker (containerized or standalone) |

## Build from source

Dependencies: a C compiler (macOS: WebKit; Linux: GTK3 + webkit2gtk-4.1), Go ≥ 1.27,
[uv](https://docs.astral.sh/uv/), Docker (for the broker).

```bash
# broker
docker run -d -p 1883:1883 \
  -v $PWD/mosquitto/mosquitto.conf:/mosquitto/config/mosquitto.conf eclipse-mosquitto:2

# publisher — desktop / headless
make -C publisher            # macOS desktop (WebView window)
make -C publisher WEBVIEW=0  # headless, browser at :3881
./publisher/build/publisher

# analyzer
cd analyzer && uv sync --all-groups && uv run pytest -q
uv run veglia-analyzer       # :3882

# subscriber
cd subscriber && go build -o build/subscriber . && ./build/subscriber   # :3883
```

## Configuration

Three file layers + environment + CLI, lowest to highest precedence:

```
built-in defaults < veglia.ini (shared) < publisher.ini / analyzer.ini / subscriber.ini < env < CLI
```

- Shared file lookup: `$VEGLIA_CONFIG` → `./veglia.ini` → `./config/veglia.ini` → `/etc/veglia/veglia.ini`.
- Per-end file: `$PUBLISHER_CONFIG` / `$ANALYZER_CONFIG` / `$SUBSCRIBER_CONFIG` → local → `config/`.
- Templates in [config/](config/).

Common env vars: `MQTT_URL` (or `MQTT_HOST`/`MQTT_PORT`), `HTTP_PORT`, `REGION`, `DEVICE`,
`PUB_MODE` (`generate|sample|idle`), `TICK_MS`, `PUB_METRICS`, `DATA_DIR`, `VEGLIA_GUI`.

## Publisher modes

- **Generate** — 10 algorithms (sine / square / sawtooth / triangle / diurnal / noise /
  random-walk / ramp / constant / pulse) per metric, editable live; built-in presets for weather
  station, power monitoring, machine condition and human health.
- **Sample** — replay real temperature / humidity / pressure from `examples/` with speed & loop.

## Desktop vs. headless

Every end has two forms with identical behavior:

- **GUI** — a WebView desktop shell that launches the backend and opens a desktop window.
  On macOS it is a real `Veglia <end>.app` you can drag to *Applications*.
- **Headless** — a plain server. The web UI is served by default; pass `--no-gui`
  (or `VEGLIA_GUI=0`) to disable auto-opening a browser.

On **Windows** the GUI and headless forms are merged into one launcher `veglia-<end>.exe`
(with the server as `veglia-<end>-server.exe`): double-click → window, terminal → headless, `--gui` → force window.

## Release artifacts (36)

One script builds the full matrix — 3 ends × 3 platforms (macOS / Windows / Linux) ×
2 architectures (amd64 / aarch64) × 2 forms (gui / headless):

```bash
./release/release.sh --matrix        # print the 36-item matrix
./release/release.sh                 # build everything available locally
./release/release.sh subscriber      # a single end
SKIP_LINUX=1 ./release/release.sh    # skip Docker-backed Linux items
```

| Form | macOS | Windows | Linux |
|---|---|---|---|
| **gui** | `Veglia <end>.app` (WebView) | `veglia-<end>.exe` dual-mode launcher + `-server.exe` (WebView2) | `veglia-<end>-gui` (GTK/WebKit) |
| **headless** | `veglia-<end>` | `veglia-<end>.exe` | `veglia-<end>` |

Artifacts land in `release/dist/` as `veglia-<end>-<platform>-<arch>-<form>.{zip,tar.gz}`.
Cross-compilation uses `clang -arch` (macOS), `zig cc` + WebView2 SDK (Windows) and
Docker/`buildx` (Linux). Items that need a matching-architecture Python (Windows analyzer)
are filled in by [GitHub Actions](.github/workflows/release.yml).

## Protocol

All three ends share [docs/PROTOCOL.md](docs/PROTOCOL.md): topic layout, MQTT 5 properties
(will / session expiry / message expiry / user properties), JSON payloads, and the HTTP/WS API.

## Repository layout

```
publisher/    C publisher (mongoose MQTT5/HTTP/WS + WebView + Web UI)
analyzer/     Python analyzer (forecast engine + FastAPI + SQLite + Web UI)
subscriber/   Go subscriber (paho.golang MQTT5 + Web UI)
desktop/      Cross-platform WebView shell shared by GUI builds
mosquitto/    broker config
config/       INI templates (shared + per-end)
examples/     sample data (real weather)
docs/         protocol + design system
docker/       Dockerfiles
k8s/          Kubernetes manifests
release/      release pipeline (cross-compile + packaging)
third_party/  mongoose / webview sources (see each LICENSE)
```

## License

Veglia is licensed under the **GNU General Public License v3.0**. See [LICENSE](LICENSE).
Bundled third-party components keep their own licenses (see each `third_party/*/LICENSE`).
