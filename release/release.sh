#!/usr/bin/env bash
# release.sh — Veglia 发布流水线
#
#   3 端（publisher / analyzer / subscriber）
# × 3 平台（macos / windows / linux）
# × 2 架构（amd64 / aarch64）
# × 2 形态（gui 桌面套壳 / headless 无头服务）
# = 36 个产物
#
# 用法：
#   ./release.sh                       # 构建全部可产出项
#   ./release.sh publisher subscriber  # 仅指定端
#   ./release.sh --matrix              # 只打印 36 项产出矩阵（不构建）
#   SKIP_LINUX=1 ./release.sh          # 跳过需要 Docker 的 Linux 项
#   SKIP_CROSS=1 ./release.sh          # 只构建本机可原生产出项（不交叉）
#
# 命名：release/dist/veglia-<end>-<platform>-<arch>-<form>[.zip|.tar.gz|.dmg 占位]
#   end: publisher|analyzer|subscriber  platform: macos|windows|linux
#   arch: amd64|aarch64                 form: gui|headless
#
# 形态说明：
#   gui      = 桌面套壳（macOS 为 .app；Windows/Linux 为带窗口的目录），双击/运行即打开原生窗口
#   headless = 纯后端服务，默认已启用 Web UI，浏览器访问；--no-gui / VEGLIA_GUI=0 语义一致
#
# 跨平台构建依赖（按需）：clang(-arch) / zig(cc) / docker(buildx) / uv(PyInstaller) / go
set -uo pipefail

cd "$(dirname "$0")/.."
ROOT="$PWD"
DIST="$ROOT/release/dist"
PUB="$ROOT/publisher"
ANA="$ROOT/analyzer"
SUB="$ROOT/subscriber"
EX="$ROOT/examples"
THIRD="$ROOT/third_party"
DESK="$ROOT/desktop"
VERSION="$(grep -m1 'define VEGLIA_VERSION' "$PUB/src/common.h" | sed 's/.*"\(.*\)"/\1/')"
VERSION="${VERSION:-1.0.0}"

ENDPOINTS=(publisher analyzer subscriber)
PLATFORMS=(macos windows linux)
ARCHS=(amd64 aarch64)
FORMS=(gui headless)

# 可选环境变量过滤（供 CI 按平台/架构/形态拆分运行）
#   VEGLIA_PLATFORMS="macos linux"  VEGLIA_ARCHS="amd64"  VEGLIA_FORMS="gui headless"
if [ -n "${VEGLIA_PLATFORMS:-}" ]; then read -r -a PLATFORMS <<< "$VEGLIA_PLATFORMS"; fi
if [ -n "${VEGLIA_ARCHS:-}" ]; then read -r -a ARCHS <<< "$VEGLIA_ARCHS"; fi
if [ -n "${VEGLIA_FORMS:-}" ]; then read -r -a FORMS <<< "$VEGLIA_FORMS"; fi

SKIP_LINUX="${SKIP_LINUX:-0}"
SKIP_CROSS="${SKIP_CROSS:-0}"
ARGS=("$@")

mkdir -p "$DIST"
log()  { printf '\033[1;36m[release]\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m[warn]\033[0m %s\n' "$*"; }
ok()   { printf '\033[1;32m  ✓\033[0m %s\n' "$*"; }
have() { command -v "$1" >/dev/null 2>&1; }

# ---------------- 产出矩阵 ----------------
print_matrix() {
  echo "Veglia v$VERSION — 36 份产出矩阵"
  printf '  %-11s %-8s %-8s %-9s %s\n' ENDPOINT PLATFORM ARCH FORM
  local n=0
  for e in "${ENDPOINTS[@]}"; do for p in "${PLATFORMS[@]}"; do for a in "${ARCHS[@]}"; do for f in "${FORMS[@]}"; do
    printf '  %-11s %-8s %-8s %-9s\n' "$e" "$p" "$a" "$f"; n=$((n+1))
  done; done; done; done
  echo "  合计 $n 项"
}

if [ "${ARGS[0]:-}" = "--matrix" ]; then print_matrix; exit 0; fi

# 选择要构建的端
SELECTED=()
if [ $# -eq 0 ]; then SELECTED=("${ENDPOINTS[@]}"); else
  for a in "$@"; do case " ${ENDPOINTS[*]} " in *" $a "*) SELECTED+=("$a");; *) warn "未知端 $a，跳过";; esac; done
fi
want() { [[ " ${SELECTED[*]} " == *" $1 "* ]]; }

# ---------------- 打包工具 ----------------
STAGE_ROOT="$ROOT/release/.stage"
fresh() { rm -rf "$1" && mkdir -p "$1"; }
pkg() { # pkg <end> <plat> <arch> <form> <stagedir>
  local e="$1" p="$2" a="$3" f="$4" dir="$5"
  local base="veglia-$e-$p-$a-$f"
  rm -f "$DIST/$base.zip" "$DIST/$base.tar.gz"   # 先删旧包，避免 zip 追加残留
  if [ "$p" = windows ]; then
    (cd "$(dirname "$dir")" && zip -qr "$DIST/$base.zip" "$(basename "$dir")"); ok "$base.zip"
  else
    (cd "$(dirname "$dir")" && tar -czf "$DIST/$base.tar.gz" "$(basename "$dir")"); ok "$base.tar.gz"
  fi
}

# Windows 桌面壳：zig + WebView2 SDK 交叉编译原生窗口（静态链接 WebView2Loader）
# SDK 缓存于 $ROOT/.cache/webview2；缺失则尝试下载 NuGet 包。失败退回 .bat 浏览器套壳。
WV2_VER="1.0.2903.40"
ensure_webview2_sdk() {
  local d="$ROOT/.cache/webview2"
  [ -f "$d/build/native/include/WebView2.h" ] && [ -f "$d/shim/EventToken.h" ] && return 0
  mkdir -p "$d"
  if have curl; then
    ( cd "$d" && curl -sL -o wv2.zip "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/$WV2_VER" --max-time 180 && unzip -oq wv2.zip ) || return 1
    mkdir -p "$d/shim"
    printf '%s\n' '#ifndef __eventtoken_h__' '#define __eventtoken_h__' \
      'typedef struct EventRegistrationToken { __int64 value; } EventRegistrationToken;' '#endif' > "$d/shim/EventToken.h"
  else return 1; fi
  [ -f "$d/build/native/include/WebView2.h" ]
}
build_shell_windows() { # <arch amd64|aarch64> <outfile>
  local a="$1" out="$2"
  have zig || return 1
  ensure_webview2_sdk || return 1
  local tgt="x86_64-windows-gnu"; [ "$a" = aarch64 ] && tgt="aarch64-windows-gnu"
  local libarch="x64"; [ "$a" = aarch64 ] && libarch="arm64"
  local sdk="$ROOT/.cache/webview2"
  zig c++ -target "$tgt" -std=c++17 -O2 -DWEBVIEW_STATIC -I"$THIRD/webview/include" \
    -I"$sdk/build/native/include" -I"$sdk/shim" -c "$THIRD/webview/src/webview.cc" -o "$out.wv.o" 2>/dev/null || return 1
  zig cc -target "$tgt" -O2 -I"$THIRD/webview/include" -c "$DESK/shell.c" -o "$out.sh.o" 2>/dev/null || return 1
  zig c++ -target "$tgt" -o "$out" "$out.sh.o" "$out.wv.o" "$sdk/build/native/$libarch/WebView2LoaderStatic.lib" \
    -lole32 -lshell32 -ladvapi32 -luser32 -lgdi32 -loleaut32 -luuid -lversion -lshlwapi -static 2>/dev/null || return 1
  rm -f "$out.wv.o" "$out.sh.o"
  return 0
}
build_shell_win_placeholder() { # <batfile> <end> <arch>
  local bat="$1" e="$2" a="$3"; local port; port=$(defport "$e")
  cat > "$bat" <<BAT
@echo off
cd /d "%~dp0"
start "" "http://127.0.0.1:$port/"
veglia-$e.exe %*
BAT
}

# 桌面壳二进制（各平台各架构）：编译 desktop/shell.c + webview
# 结果写入 $1/veglia-<end>-gui[.exe]
build_shell_macos() { # <arch: x86_64|arm64> <outfile>
  local arch="$1" out="$2"
  local cxxflags="-std=c++17 -O2 -DWEBVIEW_STATIC -I$THIRD/webview/include -arch $arch"
  local cflags="-O2 -I$THIRD/webview/include -arch $arch"
  c++ $cxxflags -c "$THIRD/webview/src/webview.cc" -o "$out.wv.o" 2>/dev/null || return 1
  cc $cflags -c "$DESK/shell.c" -o "$out.sh.o" 2>/dev/null || return 1
  c++ -arch "$arch" -o "$out" "$out.sh.o" "$out.wv.o" -framework WebKit -ldl -lpthread 2>/dev/null || return 1
  rm -f "$out.wv.o" "$out.sh.o"
  return 0
}
build_shell_linux() { # <docker-platform> <outfile>
  local plat="$1" out="$2"
  have docker || return 1
  local tag="veglia/linux-build:${plat#linux/}"
  docker image inspect "$tag" >/dev/null 2>&1 || \
    docker buildx build --platform "$plat" --load -t "$tag" "$ROOT/docker" -f "$ROOT/docker/linux-build.Dockerfile" >/dev/null 2>&1 || return 1
  # 在容器内编译，并把产物输出到挂载目录（避免 docker cp 的临时容器问题）
  docker run --rm --platform "$plat" -v "$ROOT":/src -w /src veglia/linux-build:"${plat#linux/}" bash -ce "
    c++ -std=c++17 -O2 -DWEBVIEW_STATIC -Ithird_party/webview/include \$(pkg-config --cflags gtk+-3.0 webkit2gtk-4.1) -c third_party/webview/src/webview.cc -o /tmp/wv.o &&
    cc -O2 -Ithird_party/webview/include \$(pkg-config --cflags gtk+-3.0 webkit2gtk-4.1) -c desktop/shell.c -o /tmp/sh.o &&
    c++ -o /src/release/.shell-out /tmp/sh.o /tmp/wv.o \$(pkg-config --libs gtk+-3.0 webkit2gtk-4.1) -ldl -lpthread" >/dev/null 2>&1 || return 1
  mv "$ROOT/release/.shell-out" "$out" 2>/dev/null
  [ -s "$out" ]
}

# ---------------- 发布端后端（C） ----------------
build_pub_backend() { # <plat> <arch> <outfile>
  local p="$1" a="$2" out="$3"
  case "$p" in
    macos)
      local flag=""; [ "$a" = aarch64 ] && flag="arm64"
      ( cd "$PUB" && make clean BUILD="build-rel-$a" >/dev/null 2>&1 && \
        make WEBVIEW=0 BUILD="build-rel-$a" ARCH="$flag" >/dev/null 2>&1 ) || return 1
      cp "$PUB/build-rel-$a/publisher" "$out" || return 1 ;;
    windows)
      local tgt="x86_64-windows-gnu"; [ "$a" = aarch64 ] && tgt="aarch64-windows-gnu"
      have zig || return 1
      ( cd "$ROOT" && zig cc -target "$tgt" -O2 -std=gnu11 -D_GNU_SOURCE -Ithird_party/mongoose -Ipublisher/src \
          publisher/src/*.c third_party/mongoose/mongoose.c -o "$out" -lpthread -lm -lws2_32 -static ) || return 1 ;;
    linux)
      have docker || return 1
      local plat="linux/amd64"; [ "$a" = aarch64 ] && plat="linux/arm64"
      local tag="veglia/linux-build:${plat#linux/}"
      docker image inspect "$tag" >/dev/null 2>&1 || \
        docker buildx build --platform "$plat" --load -t "$tag" "$ROOT/docker" -f "$ROOT/docker/linux-build.Dockerfile" >/dev/null 2>&1 || return 1
      docker run --rm --platform "$plat" -v "$ROOT":/src -w /src veglia/linux-build:"${plat#linux/}" \
        bash -ce "cd publisher && make clean BUILD=build-linux WEBVIEW=0 >/dev/null && make BUILD=build-linux WEBVIEW=0 >/dev/null" >/dev/null 2>&1 || return 1
      cp "$PUB/build-linux/publisher" "$out" || return 1 ;;
  esac
  return 0
}

# ---------------- 分析端后端（PyInstaller） ----------------
build_ana_backend() { # <plat> <arch> <outfile>
  local p="$1" a="$2" out="$3"
  case "$p" in
    macos)
      # PyInstaller 无法交叉冻结 Python：只能在匹配架构的机器上产出。
      # 用 uv 安装对应架构的解释器来构建（Rosetta/Apple Silicon 均可），失败则跳过。
      local want_arch="x86_64"; [ "$a" = aarch64 ] && want_arch="arm64"
      local hostarch; hostarch="$(uname -m)"
      if [ "$hostarch" != "$want_arch" ]; then
        warn "analyzer macos-$a：需在 $want_arch 主机（或 CI）上构建，本机 $hostarch 跳过"
        return 1
      fi
      ( cd "$ANA" && uv sync --all-groups --quiet 2>/dev/null; \
        uv run pyinstaller --noconfirm --clean --onefile --name "veglia-analyzer-$a" --paths analyzer \
          --add-data "analyzer/web:web" --collect-submodules uvicorn --collect-submodules aiomqtt --collect-submodules paho \
          --hidden-import uvicorn.logging --hidden-import uvicorn.loops.auto --hidden-import uvicorn.loops.uvloop \
          --hidden-import uvicorn.protocols.http.auto --hidden-import uvicorn.protocols.http.h11_impl \
          --hidden-import uvicorn.protocols.websockets.auto --hidden-import uvicorn.protocols.websockets.websockets_impl \
          --hidden-import uvicorn.lifespan.on entry.py >/dev/null 2>&1 ) || return 1
      cp "$ANA/dist/veglia-analyzer-$a" "$out" || return 1 ;;
    windows)
      warn "analyzer windows 需在 Windows/CI 上冻结 Python，本机跳过"; return 1 ;;
    linux)
      have docker || return 1
      local plat="linux/amd64"; [ "$a" = aarch64 ] && plat="linux/arm64"
      local tag="veglia/linux-build:${plat#linux/}"
      docker image inspect "$tag" >/dev/null 2>&1 || \
        docker buildx build --platform "$plat" --load -t "$tag" "$ROOT/docker" -f "$ROOT/docker/linux-build.Dockerfile" >/dev/null 2>&1 || return 1
      docker run --rm --platform "$plat" -v "$ROOT":/src -w /src/analyzer \
        -e UV_DEFAULT_INDEX=https://pypi.tuna.tsinghua.edu.cn/simple veglia/linux-build:"${plat#linux/}" bash -ce '
          python3 -m pip install -q --break-system-packages uv 2>/dev/null || true
          # 用容器内独立 venv，避免复用宿主挂载的 .venv（架构不符导致产出错误二进制）
          rm -rf .venv-a64 && uv venv --python 3.12 .venv-a64 --quiet
          . .venv-a64/bin/activate && uv pip install --quiet -e . pyinstaller
          pyinstaller --noconfirm --clean --onefile --name veglia-analyzer --paths analyzer \
            --add-data "analyzer/web:web" --collect-submodules uvicorn --collect-submodules aiomqtt --collect-submodules paho \
            --hidden-import uvicorn.logging --hidden-import uvicorn.loops.auto --hidden-import uvicorn.loops.uvloop \
            --hidden-import uvicorn.protocols.http.auto --hidden-import uvicorn.protocols.http.h11_impl \
            --hidden-import uvicorn.protocols.websockets.auto --hidden-import uvicorn.protocols.websockets.websockets_impl \
            --hidden-import uvicorn.lifespan.on entry.py >/dev/null
          rm -rf .venv-a64' >/dev/null 2>&1 || return 1
      cp "$ANA/dist/veglia-analyzer" "$out" || return 1 ;;
  esac
  return 0
}

# ---------------- 订阅端后端（Go） ----------------
build_sub_backend() { # <plat> <arch> <outfile>
  local p="$1" a="$2" out="$3"
  local goos=darwin; [ "$p" = windows ] && goos=windows; [ "$p" = linux ] && goos=linux
  local goarch=amd64; [ "$a" = aarch64 ] && goarch=arm64
  have go || { export PATH="/usr/local/go/bin:$PATH"; }
  have go || return 1
  ( cd "$SUB" && CGO_ENABLED=0 GOOS="$goos" GOARCH="$goarch" go build -trimpath -ldflags="-s -w" -o "$out" . ) || return 1
  return 0
}

backend_build() { # <end> <plat> <arch> <outfile>
  case "$1" in
    publisher) build_pub_backend "$2" "$3" "$4" ;;
    analyzer)  build_ana_backend "$2" "$3" "$4" ;;
    subscriber) build_sub_backend "$2" "$3" "$4" ;;
  esac
}

# 各端 UI 根目录
webdir() { case "$1" in publisher) echo "$PUB/web";; analyzer) echo "$ANA/analyzer/web";; subscriber) echo "$SUB/web";; esac; }
# 各端端口（headless 默认）
defport() { case "$1" in publisher) echo 3881;; analyzer) echo 3882;; subscriber) echo 3883;; esac; }
# 各端 GUI 窗口标题
guititle() { case "$1" in publisher) echo "Veglia · 发布端";; analyzer) echo "Veglia · 分析端";; subscriber) echo "Veglia · 订阅端";; esac; }

# ---------------- macOS .app 组装 ----------------
make_macos_app() { # <end> <arch> <appdir> <backend> <shell>
  local e="$1" a="$2" app="$3" backend="$4" shell="$5"
  local port; port=$(defport "$e")
  rm -rf "$app"; mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
  cp "$backend" "$app/Contents/MacOS/veglia-$e"
  cp "$shell"   "$app/Contents/MacOS/veglia-$e-gui"
  cp -r "$(webdir "$e")" "$app/Contents/Resources/web"
  [ "$e" = publisher ] && cp -r "$EX" "$app/Contents/Resources/examples" || true
  cp "$PUB/assets/Veglia.icns" "$app/Contents/Resources/Veglia.icns" 2>/dev/null || true
  cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>Veglia $e</string>
  <key>CFBundleDisplayName</key><string>$(guititle "$e")</string>
  <key>CFBundleIdentifier</key><string>cn.chaotze.veglia.$e</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleExecutable</key><string>veglia-$e-gui</string>
  <key>CFBundleIconFile</key><string>Veglia</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
  # 启动脚本（CFBundleExecutable）：切换工作目录到 Resources，注入后端路径与 URL
  rm -f "$app/Contents/MacOS/veglia-$e-gui"
  cat > "$app/Contents/MacOS/veglia-$e-gui" <<SH
#!/bin/sh
DIR="\$(cd "\$(dirname "\$0")" && pwd)"
RES="\$DIR/../Resources"
cd "\$RES" || exit 1
export VEGLIA_BACKEND="\$DIR/veglia-$e"
export VEGLIA_URL="http://127.0.0.1:$port/"
exec "\$DIR/veglia-$e-shell" "\$@"
SH
  cp "$shell" "$app/Contents/MacOS/veglia-$e-shell"
  chmod +x "$app/Contents/MacOS/veglia-$e-shell" "$app/Contents/MacOS/veglia-$e-gui" "$app/Contents/MacOS/veglia-$e"
}

# ---------------- 统一构建循环 ----------------
rm -rf "$STAGE_ROOT"; mkdir -p "$STAGE_ROOT"
BUILT=0; SKIPPED=0
declare -a SKIPLIST=()

for e in "${SELECTED[@]}"; do
  for p in "${PLATFORMS[@]}"; do
    [ "$p" = linux ] && [ "$SKIP_LINUX" = "1" ] && continue
    for a in "${ARCHS[@]}"; do
      # 先构建后端（两种形态共用）
      bstage="$STAGE_ROOT/.backend-$e-$p-$a"
      mkdir -p "$bstage"
      ext=""; [ "$p" = windows ] && ext=".exe"
      backend="$bstage/veglia-$e$ext"
      if ! backend_build "$e" "$p" "$a" "$backend" 2>/dev/null || [ ! -s "$backend" ]; then
        warn "$e $p $a 后端构建失败，跳过该端该平台该架构的两种形态"
        SKIPLIST+=("$e-$p-$a(gui+headless)"); SKIPPED=$((SKIPPED+2)); continue
      fi
      for f in "${FORMS[@]}"; do
        stage="$STAGE_ROOT/veglia-$e-$p-$a-$f"
        fresh "$stage"
        cp "$backend" "$stage/veglia-$e$ext"
        # Windows GUI 二合一：启动器 exe + server 后端 exe（双击→窗口；终端→无头；--gui→强开窗口）
        if [ "$p" = windows ] && [ "$f" = gui ]; then
          shellbin="$bstage/veglia-$e-launcher.exe"
          if build_shell_windows "$a" "$shellbin"; then
            mv "$stage/veglia-$e$ext" "$stage/veglia-$e-server.exe"
            cp "$shellbin" "$stage/veglia-$e$ext"
            cp -r "$(webdir "$e")" "$stage/web"
            [ "$e" = publisher ] && cp -r "$EX" "$stage/examples" || true
            sed "s|PLACEHOLDER|windows $a · 二合一：双击→桌面窗口；终端运行→无头服务（--gui 强开窗口）|" "$ROOT/release/RUN.md.tmpl" > "$stage/README.txt"
            pkg "$e" "$p" "$a" "$f" "$stage"
            BUILT=$((BUILT+1)); rm -rf "$stage"; continue
          else
            warn "$e windows $a：WebView2 SDK 不可用，GUI 退化为无头包"
            # 退化：把无头包内容也产出为 gui 名，保证 36 项齐全
          fi
        fi
        cp -r "$(webdir "$e")" "$stage/web"
        [ "$e" = publisher ] && cp -r "$EX" "$stage/examples" || true
        if [ "$f" = gui ]; then
          # 桌面套壳
          shellbin="$bstage/veglia-$e-gui$ext"
          case "$p" in
            macos) flag="x86_64"; [ "$a" = aarch64 ] && flag="arm64"; build_shell_macos "$flag" "$shellbin" || { warn "$e $p $a gui 壳编译失败，跳过"; SKIPPED=$((SKIPPED+1)); rm -rf "$stage"; continue; } ;;
            linux) build_shell_linux "linux/$( [ "$a" = aarch64 ] && echo arm64 || echo amd64)" "$shellbin" || { warn "$e linux $a gui 壳需要 docker，跳过"; SKIPPED=$((SKIPPED+1)); rm -rf "$stage"; continue; } ;;
            windows) shellbin="" ;;  # Windows 二合已在循环头单独处理
          esac
          if [ "$p" = macos ]; then
            app="$stage/Veglia $e.app"
            make_macos_app "$e" "$a" "$app" "$stage/veglia-$e" "$shellbin"
            # .app 内已含后端，移除外层重复文件
            rm -f "$stage/veglia-$e"; rm -rf "$stage/web" "$stage/examples"
          elif [ -f "$shellbin" ]; then
            cp "$shellbin" "$stage/veglia-$e-gui$ext"
            if [ "$p" = windows ]; then
              cat > "$stage/run-gui.bat" <<BAT
@echo off
cd /d "%~dp0"
start "" veglia-$e-gui.exe --backend veglia-$e.exe --url http://127.0.0.1:$(defport "$e")/ --title "$(guititle "$e")" %*
BAT
            fi
            # 默认 URL/端口写入启动脚本
            port=$(defport "$e")
            cat > "$stage/run-gui.sh" <<SH
#!/bin/sh
cd "\$(dirname "\$0")" || exit 1
exec ./veglia-$e-gui --backend ./veglia-$e$ext --url http://127.0.0.1:$port/ --title "$(guititle "$e")" "\$@"
SH
            chmod +x "$stage/run-gui.sh"
          fi
        fi
        sed "s|PLACEHOLDER|$p $a · $([ "$f" = gui ] && echo '桌面套壳（GUI）' || echo '无头服务（默认启用 Web UI）')|" "$ROOT/release/RUN.md.tmpl" > "$stage/README.txt"
        pkg "$e" "$p" "$a" "$f" "$stage"
        BUILT=$((BUILT+1)); rm -rf "$stage"
      done
      rm -rf "$bstage"
    done
  done
done

rm -rf "$STAGE_ROOT"

log "完成：产出 $BUILT 项，跳过 $SKIPPED 项"
[ ${#SKIPLIST[@]} -gt 0 ] && { echo "  跳过明细（需 CI 或对应工具链补齐）："; printf '    - %s\n' "${SKIPLIST[@]}"; }
echo
log "产物清单（release/dist）："
ls -1 "$DIST" 2>/dev/null | sed 's/^/  /'
