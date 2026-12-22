# WebUI v4 备份（Precision Instrument，2026-11-30）

被 v5（Carbon / IBM UI Shell）替换前的完整备份。
v1（深色霓虹）、v2（中性扁平）、v3（分层毛玻璃）备份在同目录上级。

## 恢复
```bash
cp history/webui-v4/publisher-index.html  publisher/web/index.html
cp history/webui-v4/analyzer-index.html   analyzer/analyzer/web/index.html
cp history/webui-v4/subscriber-index.html subscriber/web/index.html
chmod 644 publisher/web/index.html analyzer/analyzer/web/index.html subscriber/web/index.html
docker compose build publisher analyzer subscriber && docker compose up -d
```
