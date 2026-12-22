# WebUI v3 备份（分层毛玻璃 · 环境光，2026-11-30）

被 v4（Precision Instrument：表面色阶 · 发丝线 · 单一强调色）替换前的完整备份。
v1（深色霓虹玻璃）、v2（中性扁平）备份在同目录上级。

## 恢复
```bash
cp history/webui-v3/publisher-index.html  publisher/web/index.html
cp history/webui-v3/analyzer-index.html   analyzer/analyzer/web/index.html
cp history/webui-v3/subscriber-index.html subscriber/web/index.html
chmod 644 publisher/web/index.html analyzer/analyzer/web/index.html subscriber/web/index.html
docker compose build publisher analyzer subscriber && docker compose up -d
```
