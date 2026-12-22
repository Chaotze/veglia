# WebUI v5 备份（Carbon 首版，2026-11-30）

被 v6 微调（浅色 header / 翡翠绿 / 去网格灰底 / 去分析端绿竖线）替换前的完整备份。
v1–v4 备份在同目录上级。

## 恢复
```bash
cp history/webui-v5/publisher-index.html  publisher/web/index.html
cp history/webui-v5/analyzer-index.html   analyzer/analyzer/web/index.html
cp history/webui-v5/subscriber-index.html subscriber/web/index.html
chmod 644 publisher/web/index.html analyzer/analyzer/web/index.html subscriber/web/index.html
docker compose build publisher analyzer subscriber && docker compose up -d
```
