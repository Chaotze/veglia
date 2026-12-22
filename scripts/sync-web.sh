#!/usr/bin/env bash
# sync-web.sh — 把 shared/ 中的公共 Web 资源同步到三端 web/ 目录（仅 index.html 入库）
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
for web in "$ROOT/publisher/web" "$ROOT/analyzer/web" "$ROOT/subscriber/web"; do
  mkdir -p "$web"
  find "$web" -mindepth 1 -maxdepth 1 ! -name 'index.html' -exec rm -rf {} +
  cp -R "$ROOT/shared/assets/web/." "$web/"
  cp "$ROOT/shared/web/ui.css" "$ROOT/shared/web/ui.js" "$ROOT/shared/web/theme-init.js" "$web/"
  find "$web" -type f ! -name 'index.html' -exec chmod 644 {} +
  find "$web" -type d -exec chmod 755 {} +
done
if command -v python3 >/dev/null 2>&1; then
  python3 "$ROOT/scripts/embed-web.py" py "$ROOT/analyzer/web" "$ROOT/analyzer/analyzer/_web_bundle.py"
fi
echo "[sync-web] 已同步公共 Web 资源到 publisher/web、analyzer/web、subscriber/web"
