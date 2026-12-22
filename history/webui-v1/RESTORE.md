# WebUI v1 备份（深色玻璃 / 霓虹渐变风格）

2026-11-30 被 v2（中性色、明暗双主题、企业现代风）替换前的完整备份。

## 恢复方法

```bash
cp history/webui-v1/publisher-index.html  publisher/web/index.html
cp history/webui-v1/analyzer-index.html   analyzer/analyzer/web/index.html
cp history/webui-v1/subscriber-index.html subscriber/web/index.html
# 容器生效：docker compose build publisher analyzer subscriber && docker compose up -d
```
