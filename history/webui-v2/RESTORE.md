# WebUI v2 备份（中性扁平 · 双主题，2026-11-30）

被 v3（分层毛玻璃 · 环境光渐变 · 精致企业风）替换前的完整备份。
v1（深色霓虹玻璃）备份在同目录上级 webui-v1/。

## 恢复
```bash
cp history/webui-v2/publisher-index.html  publisher/web/index.html
cp history/webui-v2/analyzer-index.html   analyzer/analyzer/web/index.html
cp history/webui-v2/subscriber-index.html subscriber/web/index.html
chmod 644 publisher/web/index.html analyzer/analyzer/web/index.html subscriber/web/index.html
docker compose build publisher analyzer subscriber && docker compose up -d
```
