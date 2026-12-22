# WebUI v6 备份（2026-11-30）

被 v7（细节微调）替换前的完整备份。
v1–v5 备份在同目录上级。

## 恢复
```bash
cp history/webui-v6/publisher-index.html  publisher/web/index.html
cp history/webui-v6/analyzer-index.html   analyzer/analyzer/web/index.html
cp history/webui-v6/subscriber-index.html subscriber/web/index.html
chmod 644 publisher/web/index.html analyzer/analyzer/web/index.html subscriber/web/index.html
docker compose build publisher analyzer subscriber && docker compose up -d
```
