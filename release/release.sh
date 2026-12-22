#!/usr/bin/env bash
# release.sh — Veglia 发布流水线
#
#   3 端（publisher / analyzer / subscriber）
# × darwin  : 2 形态（cli 命令行 .tar.gz + gui 桌面 .dmg）× 2 架构 = 4
# × linux   : 2 形态（cli 命令行 .tar.gz + gui AppImage）× 2 架构 = 4
# × windows : 1 形态（二合一单文件 exe .zip）× 2 架构 = 2
# = 30 个产物
#
# 用法：
#   ./release.sh                       # 构建全部可产出项
#   ./release.sh publisher subscriber  # 仅指定端
#   ./release.sh --matrix              # 只打印 30 项产出矩阵（不构建）
#   VEGLIA_SKIP_LINUX=1 ./release.sh  # 跳过需要 Docker 的 Linux 项（兼容 SKIP_LINUX）
#   VEGLIA_PLATFORMS="darwin" VEGLIA_ARCHS="aarch64" ./release.sh
#
# 产物命名（release/dist/）：
#   veglia-<end>-darwin-<arch>-cli.tar.gz      命令行程序（仅监听，不打开浏览器）
#   veglia-<end>-darwin-<arch>-gui.dmg         Veglia <End>.app + /Applications 快捷方式
#   veglia-<end>-linux-<arch>-cli.tar.gz       命令行程序
#   veglia-<end>-linux-<arch>-gui.AppImage     图形化程序
#   veglia-<end>-windows-<arch>.zip            单 exe 二合一（双击→GUI；终端→命令行）
#   end: publisher|analyzer|subscriber   arch: x86_64|aarch64
#   Web 资源内嵌在各端可执行文件中，发布产物不含 web 目录。
#
# 构建依赖（按需）：clang(-arch) / zig / docker / uv / go / hdiutil(macOS)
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
SHARED="$ROOT/shared"
VERSION="$(cat "$SHARED/VERSION" 2>/dev/null | tr -d '[:space:]')"
VERSION="${VERSION:-0.0.0-dev}"

ENDPOINTS=(publisher analyzer subscriber)
PLATFORMS=(darwin linux windows)
ARCHS=(x86_64 aarch64)

# 兼容旧输入：macos → darwin，amd64 → x86_64
normalize_platform() { case "$1" in macos|darwin) echo darwin;; *) echo "$1";; esac; }
normalize_arch() { case "$1" in amd64|x86_64) echo x86_64;; *) echo "$1";; esac; }

if [ -n "${VEGLIA_PLATFORMS:-}" ]; then
  read -r -a PLATFORMS <<< "$VEGLIA_PLATFORMS"
  for i in "${!PLATFORMS[@]}"; do PLATFORMS[$i]="$(normalize_platform "${PLATFORMS[$i]}")"; done
fi
if [ -n "${VEGLIA_ARCHS:-}" ]; then
  read -r -a ARCHS <<< "$VEGLIA_ARCHS"
  for i in "${!ARCHS[@]}"; do ARCHS[$i]="$(normalize_arch "${ARCHS[$i]}")"; done
fi

SKIP_LINUX="${VEGLIA_SKIP_LINUX:-${SKIP_LINUX:-0}}"
ARGS=("$@")

mkdir -p "$DIST"
log()  { printf '\033[1;36m[release]\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m[warn]\033[0m %s\n' "$*"; }
ok()   { printf '\033[1;32m  ✓\033[0m %s\n' "$*"; }
have() { command -v "$1" >/dev/null 2>&1; }

host_os() {
  case "$(uname -s)" in
    Darwin) echo darwin ;;
    Linux) echo linux ;;
    MINGW*|MSYS*|CYGWIN*) echo windows ;;
    *) echo other ;;
  esac
}
HOST_OS="$(host_os)"

PYTHON=""
for _py in python3 python; do have "$_py" && { PYTHON="$_py"; break; }; done
# 原生 Windows 工具不认 MSYS 风格路径（/d/...），统一经 cygpath 转换
npath() {
  if [ "$HOST_OS" = windows ] && have cygpath; then cygpath -m "$1"; else printf '%s' "$1"; fi
}

# 各端 UI 源目录（仅构建期用于生成内嵌资源）/ 端口 / 显示名
webdir() { case "$1" in publisher) echo "$PUB/web";; analyzer) echo "$ANA/web";; subscriber) echo "$SUB/web";; esac; }
defport() { case "$1" in publisher) echo 3881;; analyzer) echo 3882;; subscriber) echo 3883;; esac; }
guititle() { case "$1" in publisher) echo "Veglia Publisher";; analyzer) echo "Veglia Analyzer";; subscriber) echo "Veglia Subscriber";; esac; }
guiend() { case "$1" in publisher) echo "Publisher";; analyzer) echo "Analyzer";; subscriber) echo "Subscriber";; esac; }
guititle_zh() { case "$1" in publisher) echo "Veglia 发布端";; analyzer) echo "Veglia 分析端";; subscriber) echo "Veglia 订阅端";; esac; }
enddesc() { case "$1" in publisher) echo "发布端 · MQTT 5 遥测发布";; analyzer) echo "分析端 · 自适应预测";; subscriber) echo "订阅端 · 数据流展示";; esac; }

# ---------------- 产出矩阵 ----------------
artifact_name() { # <end> <platform> <arch>
  local e="$1" p="$2" a="$3"
  case "$p" in
    darwin)  echo "veglia-$e-darwin-$a-cli.tar.gz|veglia-$e-darwin-$a-gui.dmg" ;;
    linux)   echo "veglia-$e-linux-$a-cli.tar.gz|veglia-$e-linux-$a-gui.AppImage" ;;
    windows) echo "veglia-$e-windows-$a.zip" ;;
  esac
}

print_matrix() {
  echo "Veglia v$VERSION — 30 份产出矩阵"
  printf '  %-11s %-8s %-8s %s\n' ENDPOINT PLATFORM ARCH ARTIFACT
  local n=0
  for e in "${ENDPOINTS[@]}"; do for p in "${PLATFORMS[@]}"; do for a in "${ARCHS[@]}"; do
    IFS='|' read -r -a names <<< "$(artifact_name "$e" "$p" "$a")"
    for nm in "${names[@]}"; do
      printf '  %-11s %-8s %-8s %s\n' "$e" "$p" "$a" "$nm"; n=$((n+1))
    done
  done; done; done
  echo "  合计 $n 项"
}

if [ "${ARGS[0]:-}" = "--matrix" ]; then print_matrix; exit 0; fi

# 选择要构建的端
SELECTED=()
if [ $# -eq 0 ]; then SELECTED=("${ENDPOINTS[@]}"); else
  for a in "$@"; do case " ${ENDPOINTS[*]} " in *" $a "*) SELECTED+=("$a");; *) warn "未知端 ${a}，跳过";; esac; done
fi
want() { [[ " ${SELECTED[*]} " == *" $1 "* ]]; }

# 公共 Web 资源（scripts/sync-web.sh 幂等）
bash "$ROOT/scripts/sync-web.sh" >/dev/null || { warn "sync-web 失败"; exit 1; }
# 生成分析端内嵌 Web 模块（随包打入 PyInstaller，不发布 web 目录）
[ -n "$PYTHON" ] && "$PYTHON" "$ROOT/scripts/embed-web.py" py "$(webdir analyzer)" "$ANA/analyzer/_web_bundle.py" || { warn "生成分析端内嵌 Web 失败"; exit 1; }

# ---------------- 打包工具 ----------------
STAGE_ROOT="$ROOT/release/.stage"
fresh() { rm -rf "$1" && mkdir -p "$1"; }

render_readme() { # <end> <out>
  local e="$1" out="$2" port; port="$(defport "$e")"
  sed -e "s|__VEGLIA_VERSION__|$VERSION|g" \
      -e "s|__VEGLIA_END__|$e|g" \
      -e "s|__VEGLIA_TITLE__|$(guititle "$e")|g" \
      -e "s|__VEGLIA_PORT__|$port|g" \
      -e "s|__VEGLIA_DESC__|$(enddesc "$e")|g" \
      "$ROOT/release/RUN.md.tmpl" > "$out"
}

# 在 docker 容器里执行构建：优先绑定挂载仓库；不可用时用 docker cp 拷贝源码
# 用法：docker_build <plat linux/amd64|linux/arm64> <image> <script> <container-out-path> <host-out-path>
docker_build() {
  local plat="$1" img="$2" script="$3" cout="$4" hout="$5"
  have docker || return 1
  local cid
  if docker run --rm --platform "$plat" -v "$ROOT":/src "$img" cat /src/shared/VERSION >/dev/null 2>&1; then
    cid="$(docker create --platform "$plat" -v "$ROOT":/src -w /src "$img" bash -lc "$script")" || { echo "[release] docker create failed ($img $plat)" >&2; return 1; }
  else
    # 绑定挂载不可用（如 macOS 上目录权限受限）：打包源码后 docker cp 进容器解压
    local tarball
    tarball="$(mktemp "${TMPDIR:-/tmp}/veglia-src.XXXXXX.tar")"
    COPYFILE_DISABLE=1 tar -cf "$tarball" \
      --exclude='.git' --exclude='.venv' --exclude='.venv*' --exclude='build*' \
      --exclude='release/dist' --exclude='release/.stage' --exclude='.cache' \
      --exclude='__pycache__' --exclude='.DS_Store' --exclude='history' --exclude='docs' \
      -C "$ROOT" shared publisher analyzer subscriber third_party desktop examples config scripts release 2>/dev/null
    cid="$(docker create --platform "$plat" -w / "$img" bash -lc "set -e; mkdir -p /src && tar -xf /tmp/veglia-src.tar -C /src && cd /src && $script")"
    if [ -z "$cid" ] || ! docker cp "$tarball" "$cid":/tmp/veglia-src.tar >/dev/null 2>&1; then
      echo "[release] docker create/cp failed ($img $plat)" >&2
      rm -f "$tarball"; [ -n "$cid" ] && docker rm -f "$cid" >/dev/null 2>&1; return 1
    fi
    rm -f "$tarball"
  fi
  local dlog
  dlog="$(mktemp "${TMPDIR:-/tmp}/veglia-docker.XXXXXX.log")"
  docker start -a "$cid" >"$dlog" 2>&1
  local rc=$?
  if [ $rc -ne 0 ]; then
    tail -20 "$dlog" | sed 's/^/    | docker: /' >&2
  fi
  rm -f "$dlog"
  if [ $rc -eq 0 ] && [ -n "$cout" ]; then
    if [ -d "$hout" ]; then rm -rf "$hout"; fi
    docker cp "$cid":"$cout" "$hout" >/dev/null 2>&1 || rc=1
  fi
  docker rm -f "$cid" >/dev/null 2>&1
  return $rc
}

linux_image() { # <docker-platform linux/amd64|linux/arm64>
  local plat="$1" tag="veglia/linux-build:${1#linux/}"
  if docker image inspect "$tag" >/dev/null 2>&1; then echo "$tag"; return 0; fi
  echo "[release] building $tag for $plat ..." >&2
  docker buildx build --platform "$plat" --load -t "$tag" "$ROOT/docker" -f "$ROOT/docker/linux-build.Dockerfile" >&2 || return 1
  echo "$tag"
}

# ---------------- 发布端后端（C，内嵌 Web） ----------------
build_pub_backend() { # <plat> <arch> <outfile>
  local p="$1" a="$2" out="$3"
  local webc="$STAGE_ROOT/embedded_web-$p-$a.c"
  mkdir -p "$STAGE_ROOT"
  "$PYTHON" "$ROOT/scripts/embed-web.py" c "$(webdir publisher)" "$webc" || return 1
  case "$p" in
    darwin)
      local flag="x86_64"; [ "$a" = aarch64 ] && flag="arm64"
      make -C "$PUB" BUILD="build-rel-$a" clean >/dev/null 2>&1
      make -C "$PUB" BUILD="build-rel-$a" ARCH="$flag" >/dev/null 2>&1 || return 1
      cp "$PUB/build-rel-$a/publisher" "$out" || return 1 ;;
    windows)
      local tgt="x86_64-windows-gnu"; [ "$a" = aarch64 ] && tgt="aarch64-windows-gnu"
      have zig || return 1
      ( cd "$ROOT" && zig cc -target "$tgt" -O2 -std=gnu11 -D_GNU_SOURCE -DVEGLIA_VERSION=\"$VERSION\" \
          -Ithird_party/mongoose -Ipublisher/src publisher/src/*.c third_party/mongoose/mongoose.c "$(npath "$webc")" \
          -o "$(npath "$out")" -lpthread -lm -lws2_32 -static ) || return 1 ;;
    linux)
      if have zig; then
        local tgt="x86_64-linux-musl"; [ "$a" = aarch64 ] && tgt="aarch64-linux-musl"
        ( cd "$ROOT" && zig cc -target "$tgt" -O2 -std=gnu11 -D_GNU_SOURCE -DVEGLIA_VERSION=\"$VERSION\" \
            -Ithird_party/mongoose -Ipublisher/src publisher/src/*.c third_party/mongoose/mongoose.c "$webc" \
            -o "$out" -lpthread -lm -static ) || return 1
      else
        local plat="linux/amd64"; [ "$a" = aarch64 ] && plat="linux/arm64"
        local img; img="$(linux_image "$plat")" || return 1
        docker_build "$plat" "$img" \
          "mkdir -p /out && make -C publisher BUILD=build-linux clean >/dev/null && make -C publisher BUILD=build-linux >/dev/null && cp publisher/build-linux/publisher /out/bin" \
          /out/bin "$out" || return 1
      fi ;;
  esac
  return 0
}

# ---------------- 分析端后端（PyInstaller onedir，内嵌 Web） ----------------
pyi_args() { # <sep :|;> [<root prefix>]
  local sep="$1" prefix="${2:-$ROOT}"
  local paths="$prefix/analyzer/analyzer" version="$prefix/shared/VERSION" entry="$prefix/analyzer/entry.py"
  if [ -z "${2:-}" ]; then
    paths="$(npath "$ANA/analyzer")"; version="$(npath "$SHARED/VERSION")"; entry="$(npath "$ANA/entry.py")"
  fi
  echo "--noconfirm --clean --onedir --name veglia-analyzer --paths $paths --add-data ${version}${sep}. --collect-submodules uvicorn --collect-submodules aiomqtt --collect-submodules paho --hidden-import uvicorn.logging --hidden-import uvicorn.loops.auto --hidden-import uvicorn.loops.uvloop --hidden-import uvicorn.protocols.http.auto --hidden-import uvicorn.protocols.http.h11_impl --hidden-import uvicorn.protocols.websockets.auto --hidden-import uvicorn.protocols.websockets.websockets_impl --hidden-import uvicorn.lifespan.on $entry"
}

build_ana_backend() { # <plat> <arch> <outdir>
  local p="$1" a="$2" out="$3"
  if [ "$p" != linux ]; then
    have uv || { warn "analyzer: 未找到 uv"; return 1; }
  fi
  case "$p" in
    darwin)
      local want_arch="x86_64"; [ "$a" = aarch64 ] && want_arch="arm64"
      local hostarch; hostarch="$(uname -m)"
      local py="$ANA/.venv/bin/python"
      if [ "$hostarch" != "$want_arch" ]; then
        uv python install "cpython-3.12-macos-$want_arch" >/dev/null 2>&1 || return 1
        local venv="$ANA/.venv-build-$a"
        rm -rf "$venv"
        uv venv --python "cpython-3.12-macos-$want_arch" "$venv" >/dev/null 2>&1 || return 1
        uv pip install --python "$venv/bin/python" -e "$ANA" pyinstaller >/dev/null 2>&1 || return 1
        py="$venv/bin/python"
      else
        ( cd "$ANA" && uv sync --all-groups --quiet >/dev/null 2>&1 ) || return 1
        [ -x "$py" ] || return 1
        "$py" -c "import PyInstaller" >/dev/null 2>&1 || uv pip install --python "$py" pyinstaller >/dev/null 2>&1 || return 1
      fi
      local work="$STAGE_ROOT/.pyi-$p-$a"
      rm -rf "$work"; mkdir -p "$work"
      # shellcheck disable=SC2046
      ( cd "$ANA" && "$py" -m PyInstaller $(pyi_args ':') \
          --distpath "$work/dist" --workpath "$work/build" --specpath "$work/spec" >/dev/null 2>&1 ) || return 1
      rm -rf "$out"
      cp -R "$work/dist/veglia-analyzer" "$out" || return 1
      rm -rf "$work" ;;
    windows)
      if [ "$HOST_OS" != windows ]; then
        warn "analyzer windows-${a}：需在 Windows runner 上冻结 Python，本机跳过"; return 1
      fi
      # PyInstaller 只能冻结宿主架构；交叉架构需要 arm64 原生 runner
      local hostarch; hostarch="$(uname -m)"
      if { [ "$a" = x86_64 ] && [ "$hostarch" != x86_64 ] && [ "$hostarch" != amd64 ]; } || \
         { [ "$a" = aarch64 ] && [ "$hostarch" != aarch64 ] && [ "$hostarch" != arm64 ]; }; then
        warn "analyzer windows-${a}：PyInstaller 无法从 ${hostarch} 交叉冻结，需原生 ${a} runner，跳过"; return 1
      fi
      local venv="$ANA/.venv-build-win-$a"
      rm -rf "$venv"
      uv venv --python 3.12 "$(npath "$venv")" >/dev/null 2>&1 || return 1
      uv pip install --python "$(npath "$venv/Scripts/python.exe")" -e "$(npath "$ANA")" pyinstaller >/dev/null 2>&1 || return 1
      local work="$STAGE_ROOT/.pyi-$p-$a"
      rm -rf "$work"; mkdir -p "$work"
      # shellcheck disable=SC2046
      ( cd "$ANA" && "$venv/Scripts/python.exe" -m PyInstaller $(pyi_args ';') \
          --distpath "$(npath "$work/dist")" --workpath "$(npath "$work/build")" --specpath "$(npath "$work/spec")" >/dev/null 2>&1 ) || return 1
      rm -rf "$out"
      cp -R "$work/dist/veglia-analyzer" "$out" || return 1
      rm -rf "$work" ;;
    linux)
      local plat="linux/amd64"; [ "$a" = aarch64 ] && plat="linux/arm64"
      local img; img="$(linux_image "$plat")" || return 1
      local work="/out"
      # shellcheck disable=SC2046
      docker_build "$plat" "$img" "
        set -e
        python3 -m pip install -q --break-system-packages uv 2>/dev/null || true
        export PATH=\"/root/.local/bin:\$PATH\"
        export UV_DEFAULT_INDEX=\"https://pypi.tuna.tsinghua.edu.cn/simple\"
        rm -rf /src/analyzer/.venv-build-linux
        uv venv --python 3.12 /src/analyzer/.venv-build-linux --quiet
        uv pip install --python /src/analyzer/.venv-build-linux/bin/python -e /src/analyzer pyinstaller --quiet
        mkdir -p $work
        cd /src/analyzer
        /src/analyzer/.venv-build-linux/bin/python -m PyInstaller $(pyi_args ':' /src) \
          --distpath $work/dist --workpath $work/build --specpath $work/spec >/dev/null
      " "$work/dist/veglia-analyzer" "$out" || return 1 ;;
  esac
  return 0
}

# ---------------- 订阅端后端（Go，内嵌 Web） ----------------
build_sub_backend() { # <plat> <arch> <outfile>
  local p="$1" a="$2" out="$3"
  local goos=darwin; [ "$p" = windows ] && goos=windows; [ "$p" = linux ] && goos=linux
  local goarch=amd64; [ "$a" = aarch64 ] && goarch=arm64
  have go || { export PATH="/usr/local/go/bin:$PATH"; }
  have go || return 1
  ( cd "$SUB" && CGO_ENABLED=0 GOOS="$goos" GOARCH="$goarch" go build -trimpath \
      -ldflags="-s -w -X main.Version=$VERSION" -o "$out" . ) || return 1
  return 0
}

backend_build() { # <end> <plat> <arch> <outpath>
  case "$1" in
    publisher) build_pub_backend "$2" "$3" "$4" ;;
    analyzer)  build_ana_backend "$2" "$3" "$4" ;;
    subscriber) build_sub_backend "$2" "$3" "$4" ;;
  esac
}

# 把后端放到目标位置：文件型直接拷贝；目录型（analyzer onedir）拷贝其内容
place_backend() { # <end> <backend-path> <dest-dir> <dest-name>
  local e="$1" backend="$2" dest="$3" name="$4"
  if [ "$e" = analyzer ]; then
    mkdir -p "$dest/$name"
    cp -R "$backend"/. "$dest/$name"/ || return 1
  else
    cp "$backend" "$dest/$name" || return 1
  fi
}

# ---------------- 桌面壳（desktop/shell.c + webview） ----------------
WV2_VER="1.0.2903.40"
ensure_webview2_sdk() {
  local d="$ROOT/.cache/webview2"
  [ -f "$d/build/native/include/WebView2.h" ] && [ -f "$d/shim/EventToken.h" ] && return 0
  mkdir -p "$d"
  have curl || return 1
  ( cd "$d" && curl -sL -o wv2.zip "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/$WV2_VER" --max-time 180 \
      && [ -n "$PYTHON" ] && "$PYTHON" -m zipfile -e wv2.zip . ) || return 1
  mkdir -p "$d/shim"
  printf '%s\n' '#ifndef __eventtoken_h__' '#define __eventtoken_h__' \
    'typedef struct EventRegistrationToken { __int64 value; } EventRegistrationToken;' '#endif' > "$d/shim/EventToken.h"
  [ -f "$d/build/native/include/WebView2.h" ]
}

build_shell_macos() { # <arch x86_64|aarch64> <outfile>
  local a="$1" out="$2"
  local flag="x86_64"; [ "$a" = aarch64 ] && flag="arm64"
  local cxxflags="-std=c++17 -O2 -DWEBVIEW_STATIC -I$THIRD/webview/include -arch $flag"
  local cflags="-O2 -I$THIRD/webview/include -arch $flag"
  c++ $cxxflags -c "$THIRD/webview/src/webview.cc" -o "$out.wv.o" 2>/dev/null || return 1
  cc $cflags -c "$DESK/shell.c" -o "$out.sh.o" 2>/dev/null || return 1
  c++ -arch "$flag" -o "$out" "$out.sh.o" "$out.wv.o" -framework WebKit -ldl -lpthread 2>/dev/null || return 1
  rm -f "$out.wv.o" "$out.sh.o"
  return 0
}

build_shell_linux() { # <arch x86_64|aarch64> <outfile>
  local a="$1" out="$2"
  local plat="linux/amd64"; [ "$a" = aarch64 ] && plat="linux/arm64"
  local img; img="$(linux_image "$plat")" || return 1
  echo "[release] building linux shell $a with $img" >&2
  docker_build "$plat" "$img" "
    set -e
    mkdir -p /out
    c++ -std=c++17 -O2 -DWEBVIEW_STATIC -Ithird_party/webview/include \$(pkg-config --cflags gtk+-3.0 webkit2gtk-4.1) \
      -c third_party/webview/src/webview.cc -o /tmp/wv.o
    cc -O2 -Ithird_party/webview/include \$(pkg-config --cflags gtk+-3.0 webkit2gtk-4.1) \
      -c desktop/shell.c -o /tmp/sh.o
    c++ -o /out/shell /tmp/sh.o /tmp/wv.o \$(pkg-config --libs gtk+-3.0 webkit2gtk-4.1) -ldl -lpthread
  " /out/shell "$out" || return 1
}

build_winres() { # <arch x86_64|aarch64> <out.o> [<end>]
  local a="$1" out="$2" e="${3:-}"
  local ico; ico="$(npath "$SHARED/assets/icons/veglia.ico")"
  [ -s "$SHARED/assets/icons/veglia.ico" ] || return 1
  local rc="$out.rc"
  local ver4; ver4="$(printf '%s' "$VERSION" | awk -F. '{printf "%d,%d,%d,%d", $1+0, $2+0, $3+0, $4+0}')"
  local desc="Veglia"; local iname="veglia"
  if [ -n "$e" ]; then
    desc="$(guititle "$e")"
    iname="veglia-$e"
  fi
  {
    printf '1 ICON "%s"\n' "$ico"
    printf '1 VERSIONINFO\nFILEVERSION %s\nPRODUCTVERSION %s\nFILEOS 0x40004\nFILETYPE 0x1\nBEGIN\n' "$ver4" "$ver4"
    printf '  BLOCK "StringFileInfo"\n  BEGIN\n    BLOCK "040904b0"\n    BEGIN\n'
    printf '      VALUE "CompanyName", "Chaotze"\n'
    printf '      VALUE "FileDescription", "%s"\n' "$desc"
    printf '      VALUE "FileVersion", "%s"\n' "$VERSION"
    printf '      VALUE "InternalName", "%s"\n' "$iname"
    printf '      VALUE "LegalCopyright", "Copyright (C) Chaotze"\n'
    printf '      VALUE "OriginalFilename", "%s.exe"\n' "$iname"
    printf '      VALUE "ProductName", "%s"\n' "$desc"
    printf '      VALUE "ProductVersion", "%s"\n' "$VERSION"
    printf '    END\n  END\n  BLOCK "VarFileInfo"\n  BEGIN\n    VALUE "Translation", 0x409, 1200\n  END\nEND\n'
  } > "$rc"
  zig rc "$(npath "$rc")" "$(npath "$out")" >/dev/null 2>&1 || { rm -f "$rc"; return 1; }
  rm -f "$rc"
  if [ "$a" = aarch64 ]; then
    # zig rc 只产出 x86_64 COFF 资源对象；资源段与架构无关，改 machine 字段即可链接进 arm64
    [ -n "$PYTHON" ] || return 1
    "$PYTHON" - "$(npath "$out")" <<'PY' || return 1
import struct, sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
if struct.unpack_from("<H", b, 0)[0] != 0x8664:
    sys.exit(1)
struct.pack_into("<H", b, 0, 0xAA64)
open(p, "wb").write(b)
PY
  fi
  return 0
}

build_shell_windows() { # <arch x86_64|aarch64> <outfile> [<end>]
  local a="$1" out="$2" e="${3:-}"
  have zig || return 1
  ensure_webview2_sdk || return 1
  local tgt="x86_64-windows-gnu"; [ "$a" = aarch64 ] && tgt="aarch64-windows-gnu"
  local libarch="x64"; [ "$a" = aarch64 ] && libarch="arm64"
  local sdk="$ROOT/.cache/webview2"
  local out_n; out_n="$(npath "$out")"
  build_winres "$a" "$out.res.o" "$e" || return 1
  zig c++ -target "$tgt" -std=c++17 -O2 -DWEBVIEW_STATIC -I"$(npath "$THIRD/webview/include")" \
    -I"$(npath "$sdk/build/native/include")" -I"$(npath "$sdk/shim")" -c "$(npath "$THIRD/webview/src/webview.cc")" -o "$out_n.wv.o" 2>/dev/null || return 1
  zig cc -target "$tgt" -O2 -I"$(npath "$THIRD/webview/include")" -c "$(npath "$DESK/shell.c")" -o "$out_n.sh.o" 2>/dev/null || return 1
  zig c++ -target "$tgt" -o "$out_n" "$out_n.sh.o" "$out_n.wv.o" "$out_n.res.o" \
    "$(npath "$sdk/build/native/$libarch/WebView2LoaderStatic.lib")" \
    -lole32 -lshell32 -ladvapi32 -luser32 -lgdi32 -loleaut32 -luuid -lversion -lshlwapi -lws2_32 -static 2>/dev/null || return 1
  rm -f "$out_n.wv.o" "$out_n.sh.o" "$out_n.res.o"
  return 0
}

# ---------------- 打包：命令行（darwin / linux） ----------------
pkg_cli() { # <end> <plat> <arch> <backend>
  local e="$1" p="$2" a="$3" backend="$4"
  local stage="$STAGE_ROOT/veglia-$e-$p-$a-cli"
  fresh "$stage"
  local dir="$stage/veglia-$e"
  mkdir -p "$dir"
  place_backend "$e" "$backend" "$dir" "veglia-$e" || return 1
  [ "$e" = publisher ] && cp -R "$EX" "$dir/examples"
  render_readme "$e" "$dir/README.txt"
  [ "$e" = analyzer ] || chmod +x "$dir/veglia-$e"
  local name="veglia-$e-$p-$a-cli.tar.gz"
  rm -f "$DIST/$name"
  tar -czf "$DIST/$name" -C "$stage" "veglia-$e" || return 1
  ok "$name"
}

# ---------------- 打包：macOS .app + .dmg ----------------
pkg_darwin_dmg() { # <end> <arch> <backend> <shell>
  local e="$1" a="$2" backend="$3" shell="$4"
  local stage="$STAGE_ROOT/veglia-$e-darwin-$a-gui"
  fresh "$stage"
  local app="$stage/Veglia $(guiend "$e").app"
  mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
  place_backend "$e" "$backend" "$app/Contents/MacOS" "veglia-$e" || return 1
  cp "$shell"   "$app/Contents/MacOS/veglia-$e-gui"
  [ "$e" = publisher ] && cp -R "$EX" "$app/Contents/Resources/examples"
  cp "$SHARED/assets/icons/Veglia.icns" "$app/Contents/Resources/Veglia.icns"
  sed -e "s|__VEGLIA_END__|$e|g" \
      -e "s|__VEGLIA_DISPLAY_NAME__|$(guititle "$e")|g" \
      -e "s|__VEGLIA_VERSION__|$VERSION|g" \
      "$SHARED/assets/Info.plist" > "$app/Contents/Info.plist"
  chmod +x "$app/Contents/MacOS/veglia-$e-gui"
  [ "$e" = analyzer ] || chmod +x "$app/Contents/MacOS/veglia-$e"
  if have codesign; then
    codesign --force --deep --sign - "$app" >/dev/null 2>&1 || true
  fi
  ln -s /Applications "$stage/Applications"
  local name="veglia-$e-darwin-$a-gui.dmg"
  rm -f "$DIST/$name"
  hdiutil create -quiet -volname "$(guititle "$e")" -srcfolder "$stage" -ov -format UDZO "$DIST/$name" || return 1
  ok "$name"
}

# ---------------- 打包：Linux AppImage ----------------
appimagetool_ok() { # <path> <arch x86_64|aarch64>
  local f="$1" a="$2" want
  [ -s "$f" ] || return 1
  [ "$(od -An -tx1 -N4 "$f" 2>/dev/null | tr -d ' \n')" = "7f454c46" ] || return 1
  want="3e00"; [ "$a" = aarch64 ] && want="b700"
  [ "$(od -An -tx1 -j18 -N2 "$f" 2>/dev/null | tr -d ' \n')" = "$want" ] || return 1
  return 0
}

ensure_appimagetool() { # <arch x86_64|aarch64>
  local a="$1" apparch="x86_64"; [ "$a" = aarch64 ] && apparch="aarch64"
  local f="$ROOT/.cache/appimagetool/appimagetool-$apparch.AppImage"
  if ! appimagetool_ok "$f" "$a"; then
    mkdir -p "$(dirname "$f")"
    have curl || return 1
    local url="https://github.com/AppImage/AppImageKit/releases/download/continuous/appimagetool-$apparch.AppImage"
    local want_len=""
    want_len="$(curl -fsSLI --max-time 60 "$url" 2>/dev/null | awk 'tolower($1)=="content-length:"{v=$2} END{gsub(/\r/,"",v); print v}')"
    local try
    for try in 1 2 3; do
      rm -f "$f"
      curl -fsSL --retry 3 --max-time 600 -o "$f" "$url" || continue
      chmod +x "$f"
      appimagetool_ok "$f" "$a" || continue
      if [ -n "$want_len" ]; then
        local got; got="$(wc -c < "$f" | tr -d ' \n')"
        [ "$got" = "$want_len" ] || continue
      fi
      break
    done
  fi
  appimagetool_ok "$f" "$a" || { rm -f "$f"; return 1; }
  echo "$f"
}

pkg_linux_appimage() { # <end> <arch> <backend> <shell>
  local e="$1" a="$2" backend="$3" shell="$4"
  local apparch="x86_64"; [ "$a" = aarch64 ] && apparch="aarch64"
  local tool; tool="$(ensure_appimagetool "$a")" || { warn "$e linux ${a}：appimagetool 下载失败，跳过 AppImage"; return 1; }
  local stage="$STAGE_ROOT/veglia-$e-linux-$a-gui"
  fresh "$stage"
  local appdir="$stage/AppDir"
  mkdir -p "$appdir/usr/bin"
  cp "$shell"   "$appdir/usr/bin/veglia-$e-gui"
  place_backend "$e" "$backend" "$appdir/usr/bin" "veglia-$e" || return 1
  [ "$e" = publisher ] && cp -R "$EX" "$appdir/examples"
  cp "$SHARED/assets/icons/veglia-icon-256.png" "$appdir/veglia-$e.png"
  cp "$appdir/veglia-$e.png" "$appdir/.DirIcon"
  cat > "$appdir/cn.chaotze.veglia.$e.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=$(guititle "$e")
Name[zh_CN]=$(guititle_zh "$e")
Comment=$(enddesc "$e")
Exec=veglia-$e-gui
Icon=veglia-$e
Categories=Utility;
Terminal=false
StartupWMClass=veglia-$e-gui
X-AppImage-Name=$(guititle "$e")
X-AppImage-Version=$VERSION
DESKTOP
  local backend_rel="usr/bin/veglia-$e"
  [ "$e" = analyzer ] && backend_rel="usr/bin/veglia-$e/veglia-$e"
  cat > "$appdir/AppRun" <<APPRUN
#!/bin/sh
DIR="\$(dirname "\$(readlink -f "\$0")")"
cd "\$DIR" || exit 1
export VEGLIA_BACKEND="\$DIR/$backend_rel"
exec "\$DIR/usr/bin/veglia-$e-gui" "\$@"
APPRUN
  chmod +x "$appdir/AppRun" "$appdir/usr/bin/veglia-$e-gui"
  [ "$e" = analyzer ] || chmod +x "$appdir/usr/bin/veglia-$e"
  local name="veglia-$e-linux-$a-gui.AppImage"
  rm -f "$DIST/$name"
  local plat="linux/amd64"; [ "$a" = aarch64 ] && plat="linux/arm64"
  if [ "$HOST_OS" = linux ] && [ "$(uname -m)" = "$apparch" ]; then
    ( cd "$appdir" && ARCH="$apparch" APPIMAGE_EXTRACT_AND_RUN=1 "$tool" --no-appstream "$appdir" "$DIST/$name" ) || return 1
  else
    local img; img="$(linux_image "$plat")" || { warn "$e linux ${a}：缺少 docker 镜像，跳过 AppImage"; return 1; }
    local cid
    cid="$(docker create --platform "$plat" -w /tmp "$img" bash -lc "set -e; command -v file >/dev/null || { apt-get update -qq >/dev/null && apt-get install -y -qq file >/dev/null; }; mkdir -p /tmp/AppDir /out; ARCH=$apparch APPIMAGE_EXTRACT_AND_RUN=1 /tmp/appimagetool --no-appstream /tmp/AppDir /out/app.AppImage")" || { echo "[release] appimage docker create failed" >&2; return 1; }
    docker cp "$tool" "$cid":/tmp/appimagetool >/dev/null 2>&1 || { echo "[release] docker cp appimagetool failed" >&2; docker rm -f "$cid" >/dev/null; return 1; }
    # 校验容器内 appimagetool 与目标容器架构一致（避免 Exec format error）
    local host_magic; host_magic="$(od -An -tx1 -j18 -N2 "$tool" | tr -d ' \n')"
    local want_magic="3e00"; [ "$a" = aarch64 ] && want_magic="b700"
    if [ "$host_magic" != "$want_magic" ]; then
      echo "[release] appimagetool arch mismatch ($host_magic != $want_magic)" >&2
      docker rm -f "$cid" >/dev/null 2>&1; return 1
    fi
    docker cp "$appdir/." "$cid":/tmp/AppDir >/dev/null 2>&1 || { echo "[release] docker cp AppDir failed" >&2; docker rm -f "$cid" >/dev/null; return 1; }
    local alog; alog="$(mktemp "${TMPDIR:-/tmp}/veglia-appimage.XXXXXX.log")"
    if docker start -a "$cid" >"$alog" 2>&1; then
      rm -f "$alog"
      docker cp "$cid":/out/app.AppImage "$DIST/$name" >/dev/null 2>&1 || { docker rm -f "$cid" >/dev/null; return 1; }
      chmod +x "$DIST/$name"
      docker rm -f "$cid" >/dev/null 2>&1
    else
      echo "[release] appimagetool failed:" >&2
      tail -20 "$alog" | sed 's/^/    | appimagetool: /' >&2
      rm -f "$alog"
      docker rm -f "$cid" >/dev/null 2>&1
      return 1
    fi
  fi
  [ -s "$DIST/$name" ] || return 1
  ok "$name"
}

# ---------------- 打包：Windows 单文件 exe ----------------
pkg_windows_zip() { # <end> <arch> <launcher> <backend>
  local e="$1" a="$2" launcher="$3" backend="$4"
  local stage="$STAGE_ROOT/veglia-$e-windows-$a"
  fresh "$stage"
  local res="$stage/.res"
  mkdir -p "$res"
  [ "$e" = publisher ] && cp -R "$EX" "$res/examples"
  find "$res" -name '.DS_Store' -delete 2>/dev/null || true
  [ -n "$PYTHON" ] || { warn "$e windows ${a}：未找到 Python，跳过打包"; return 1; }
  "$PYTHON" "$(npath "$ROOT/scripts/pack-windows.py")" "$(npath "$launcher")" "$(npath "$backend")" \
    "$(npath "$res")" "$(npath "$stage/veglia-$e.exe")" || return 1
  rm -rf "$res"
  render_readme "$e" "$stage/README.txt"
  [ "$e" = publisher ] && cp -R "$EX" "$stage/examples"
  local name="veglia-$e-windows-$a.zip"
  rm -f "$DIST/$name"
  ( cd "$stage" && "$PYTHON" - "$(npath "$DIST/$name")" <<'PY'
import os, sys, zipfile
out = sys.argv[1]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for dirpath, dirnames, filenames in os.walk("."):
        dirnames[:] = sorted(d for d in dirnames if d != ".res")
        for fn in sorted(filenames):
            if fn == ".DS_Store" or fn.startswith("._"):
                continue
            full = os.path.join(dirpath, fn)
            z.write(full, os.path.relpath(full, ".").replace(os.sep, "/"))
PY
  ) || return 1
  ok "$name"
}

# ---------------- 统一构建循环 ----------------
rm -rf "$STAGE_ROOT"; mkdir -p "$STAGE_ROOT"
BUILT=0; SKIPPED=0
declare -a SKIPLIST=()

for e in "${SELECTED[@]}"; do
  for p in "${PLATFORMS[@]}"; do
    [ "$p" = linux ] && [ "$SKIP_LINUX" = "1" ] && continue
    for a in "${ARCHS[@]}"; do
      ext=""; [ "$p" = windows ] && ext=".exe"
      bstage="$STAGE_ROOT/.backend-$e-$p-$a"
      mkdir -p "$bstage"
      if [ "$e" = analyzer ]; then backend="$bstage/veglia-$e"; else backend="$bstage/veglia-$e$ext"; fi
      blog="$bstage/build.log"
      backend_build "$e" "$p" "$a" "$backend" >"$blog" 2>&1
      if [ "$e" = analyzer ]; then
        [ -d "$backend" ] && [ -s "$backend/veglia-analyzer$ext" ] || backend=""
      else
        [ -s "$backend" ] || backend=""
      fi
      if [ -z "$backend" ]; then
        warn "$e $p $a 后端构建失败，跳过该端该平台该架构"
        [ -s "$blog" ] && tail -15 "$blog" | sed 's/^/    | /'
        SKIPLIST+=("$e-$p-$a"); SKIPPED=$((SKIPPED+2))
        rm -rf "$bstage"; continue
      fi
      case "$p" in
        darwin)
          pkg_cli "$e" "$p" "$a" "$backend" && BUILT=$((BUILT+1))
          shell="$bstage/veglia-$e-gui"
          if build_shell_macos "$a" "$shell" && pkg_darwin_dmg "$e" "$a" "$backend" "$shell"; then
            BUILT=$((BUILT+1))
          else
            warn "$e darwin ${a}：GUI 壳或 DMG 构建失败，跳过"; SKIPLIST+=("$e-darwin-$a-gui"); SKIPPED=$((SKIPPED+1))
          fi ;;
        linux)
          pkg_cli "$e" "$p" "$a" "$backend" && BUILT=$((BUILT+1))
          shell="$bstage/veglia-$e-gui"
          slog="$bstage/shell.log"
          if build_shell_linux "$a" "$shell" >"$slog" 2>&1 && pkg_linux_appimage "$e" "$a" "$backend" "$shell" >>"$slog" 2>&1; then
            BUILT=$((BUILT+1))
          else
            warn "$e linux ${a}：GUI 壳或 AppImage 构建失败，跳过"
            [ -s "$slog" ] && tail -15 "$slog" | sed 's/^/    | /'
            SKIPLIST+=("$e-linux-$a-gui"); SKIPPED=$((SKIPPED+1))
          fi ;;
        windows)
          launcher="$bstage/veglia-$e-launcher.exe"
          if build_shell_windows "$a" "$launcher" "$e" >"$blog" 2>&1 && pkg_windows_zip "$e" "$a" "$launcher" "$backend" >>"$blog" 2>&1; then
            BUILT=$((BUILT+1))
          else
            warn "$e windows ${a}：单文件启动器构建失败，跳过"
            [ -s "$blog" ] && tail -15 "$blog" | sed 's/^/    | /'
            SKIPLIST+=("$e-windows-$a"); SKIPPED=$((SKIPPED+1))
          fi ;;
      esac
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
