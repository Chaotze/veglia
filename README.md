<p align="center">
  <img src="shared/assets/icons/veglia-icon-1024.png" alt="Veglia" width="120" height="120">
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
  <img alt="arch" src="https://img.shields.io/badge/arch-x86__64%20%7C%20aarch64-161616">
  <img alt="artifacts" src="https://img.shields.io/badge/artifacts-30-24a148">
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
- **Graphical and CLI.** On macOS and Linux every end ships two programs: a CLI (serves the Web UI on a
  port, listen-only, never opens a browser) and a graphical app (`.app` on macOS, AppImage on Linux). On
  Windows each end is a **single dual-mode exe**: double-click opens the GUI, running from a console behaves
  like the CLI (listen-only), `--gui` forces the GUI. The GUI redirects WebView/XDG/HOME into a temporary
  directory and deletes it on exit, leaving no files behind.
- **30 release artifacts.** 3 ends × (macOS 2 + Linux 2 + Windows 1) × 2 architectures, built by one script.
  Web assets are embedded inside every executable; artifacts carry no `web/` directory.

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

Two compose files are provided. Both mount `config/docker/` into `/etc/veglia/` and
`mosquitto/mosquitto.conf` into `/mosquitto/config/`; the mounted files must be readable
by the container users (`chmod 644`).

```bash
# development: build images from the local source tree
docker compose -f docker-compose.dev.yml up -d --build

# production: pull prebuilt images from GHCR (published by the release workflow)
docker compose -f docker-compose.prod.yml pull
docker compose -f docker-compose.prod.yml up -d
# VEGLIA_TAG=v1.0.0 docker compose -f docker-compose.prod.yml up -d   # pin a release tag

# Publisher  http://localhost:3881
# Analyzer   http://localhost:3882
# Subscriber http://localhost:3883
```

Images are published to `ghcr.io/chaotze/veglia-{publisher,analyzer,subscriber}` for
`linux/amd64` and `linux/arm64`.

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
docker compose -f docker-compose.dev.yml up -d mosquitto

# publisher
bash scripts/sync-web.sh     # sync shared web assets before a source build
make -C publisher            # backend with embedded Web UI; listen-only
./publisher/build/publisher  # :3881

# analyzer
bash scripts/sync-web.sh     # generates analyzer/analyzer/_web_bundle.py
cd analyzer && uv sync --all-groups && uv run pytest -q
uv run veglia-analyzer       # :3882

# subscriber
bash scripts/sync-web.sh     # sync shared web assets before go build
cd subscriber && go build -o build/subscriber . && ./build/subscriber   # :3883
```

## Configuration

Three file layers + environment + CLI, lowest to highest precedence:

```
built-in defaults < veglia.ini (shared) < publisher.ini / analyzer.ini / subscriber.ini < env < CLI
```

- Shared file lookup: `$VEGLIA_CONFIG` → `./veglia.ini` → `./config/veglia.ini` → `/etc/veglia/veglia.ini`.
- Per-end file: `$VEGLIA_PUBLISHER_CONFIG` / `$VEGLIA_ANALYZER_CONFIG` / `$VEGLIA_SUBSCRIBER_CONFIG` → local → `config/` → `/etc/veglia/<end>.ini`.
- Templates in [config/](config/); container templates in [config/docker/](config/docker/).

Common env vars (`VEGLIA_` prefix; legacy unprefixed names still work): `VEGLIA_MQTT_URL`
(or `VEGLIA_MQTT_HOST`/`VEGLIA_MQTT_PORT`), `VEGLIA_HTTP_PORT`, `VEGLIA_REGION`, `VEGLIA_DEVICE`,
`VEGLIA_PUB_MODE` (`generate|sample|idle`), `VEGLIA_TICK_MS`, `VEGLIA_PUB_METRICS`, `VEGLIA_DATA_DIR`.

## Publisher modes

- **Generate** — 10 algorithms (sine / square / sawtooth / triangle / diurnal / noise /
  random-walk / ramp / constant / pulse) per metric, editable live; built-in presets for weather
  station, power monitoring, machine condition and human health.
- **Sample** — replay real temperature / humidity / pressure from `examples/` with speed & loop.

## CLI vs. graphical

- **CLI** (separate macOS / Linux artifact): starts the HTTP/WS server and Web UI on its port and keeps
  listening; it never opens a browser. All backends are listen-only by default.
- **Graphical**: launches the backend and opens a native WebView window. On macOS it is
  `Veglia Publisher.app` / `Veglia Analyzer.app` / `Veglia Subscriber.app` (shipped as `.dmg` with an
  `/Applications` shortcut); on Linux an AppImage (GTK/WebKit). WebView caches, XDG dirs and HOME are
  redirected into a temp directory and removed on exit.
- **Windows** ships one dual-mode exe per end: double-click → GUI (WebView2); console → CLI semantics
  (listen-only; `--gui` forces the GUI). Backend and resources are embedded and extracted to a temp
  directory that is deleted on exit. The publisher archive also carries `examples/` next to the exe.

## Release artifacts (30)

One script builds the full matrix — 3 ends × (macOS 2 forms + Linux 2 forms + Windows 1 form) × 2 architectures (x86_64 / aarch64):

```bash
./release/release.sh --matrix        # print the 30-item matrix
./release/release.sh                 # build everything available locally
./release/release.sh subscriber      # a single end
VEGLIA_SKIP_LINUX=1 ./release/release.sh  # skip Docker-backed Linux items
```

| Platform | CLI | Graphical |
|---|---|---|
| **macOS** (`darwin`) | `veglia-<end>-darwin-<arch>-cli.tar.gz` | `veglia-<end>-darwin-<arch>-gui.dmg` (`Veglia <End>.app` + `/Applications`) |
| **Linux** | `veglia-<end>-linux-<arch>-cli.tar.gz` | `veglia-<end>-linux-<arch>-gui.AppImage` |
| **Windows** | `veglia-<end>-windows-<arch>.zip` (single dual-mode exe) | same |

Artifacts land in `release/dist/`. Cross-compilation uses `clang -arch` (macOS), `zig cc` + WebView2 SDK
(Windows) and Docker/`buildx` (Linux). Windows analyzer items need a Windows host of the matching
architecture to freeze Python and are filled in by [GitHub Actions](.github/workflows/release.yml)
(x86_64 on `windows-latest`, aarch64 on `windows-11-arm`). The analyzer is packaged as a PyInstaller
one-dir bundle, so it starts in well under a second instead of unpacking an archive on every launch.
`VEGLIA_PLATFORMS`/`VEGLIA_ARCHS` accept `darwin|linux|windows` and `x86_64|aarch64`; legacy `macos` and
`amd64` inputs are normalized automatically.

## Protocol

All three ends share [docs/PROTOCOL.md](docs/PROTOCOL.md): topic layout, MQTT 5 properties
(will / session expiry / message expiry / user properties), JSON payloads, and the HTTP/WS API.

## Repository layout

```
shared/       cross-component assets: VERSION, icons/Info.plist template, shared web assets (ui.css/ui.js/fonts)
scripts/      sync-web.sh (sync shared web assets), embed-web.py (embed web assets into C/Python), pack-windows.py
publisher/    C publisher (mongoose MQTT5/HTTP/WS + Web UI)
analyzer/     Python analyzer (forecast engine + FastAPI + SQLite + Web UI; web/ at package root)
subscriber/   Go subscriber (paho.golang MQTT5 + Web UI)
desktop/      Cross-platform WebView shell shared by GUI builds
mosquitto/    broker config
config/       INI templates (shared + per-end); config/docker/ for Compose containers
examples/     sample data (real weather)
docs/         protocol + design system
docker/       Dockerfiles
k8s/          Kubernetes manifests
release/      release pipeline (cross-compile + packaging)
history/      archived web UI revisions
third_party/  mongoose / webview sources (see each LICENSE)
```

## License

Veglia is licensed under the **GNU General Public License v3.0**. See [LICENSE](LICENSE).
Bundled third-party components keep their own licenses (see each `third_party/*/LICENSE`).
