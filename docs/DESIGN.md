# Veglia Design v5 · Carbon

三端（发布 / 分析 / 订阅）共用的设计体系。**目标：去掉 AI 味，呈现大厂企业级界面。**
不是「像 IBM 的配色」，而是照搬 IBM 的结构语言——这是 2026-11-30 实地抓取
[ibm.com](https://www.ibm.com/) 与 [Carbon Design System](https://carbondesignsystem.com/) 计算样式后落地的值。

## 从 IBM 实测到的关键事实

| 项 | 实测值 | 落地方式 |
|---|---|---|
| 字体 | `IBM Plex Sans`（正文 400 / 大标题 300 / 强调 600），等宽 `IBM Plex Mono` | 自托管 woff，离线可用 |
| 正文 | 16px / 400 / 字距 `0.16px` | 14px 起，全局 `letter-spacing:.16px` |
| 大标题 | 53.6px / **300** / 行高 1.17 | 页面标题 24px / 400，`h1` 不用粗体 |
| 主色 | 链接与 CTA `#0f62fe`（Blue 60），hover `#0043ce` | `--blue` / `--blue-hover` |
| 圆角 | **0px**（按钮、卡片、输入框、导航全部直角） | 全站 0 圆角 |
| 唯一圆角 | Tag 胶囊 `16px` / 高 24px | 状态标签 |
| UI Shell | 高 **48px**、导航项选中底部 **3px 蓝条**；浅色为白底 `#ffffff`+`#e0e0e0` 底边，深色为 `#161616`+`#393939` 底边 | 三端顶栏，随主题取色 |
| 侧栏 | 白底 + 仅右侧 1px `#e0e0e0` 阴影线 | 左面板 |
| 输入框 | **下划线式**：无边框、底部 1px、聚焦 2px 内描边 | 所有 input/select |
| 代码块 | Plex Mono 12.25px / 字距 `0.32px` / 背景 `#e0e0e0` / 圆角 4px | 指标 ID、topic、数值 |
| 数据表 | 表头大写 11px / 单元格 1px 网格线 | 异常记录表 |
| 层次 | 用「灰阶层级」而非阴影（Carbon 层次模型） | `--bg` / `--layer` / `--layer-2` |

## 色彩（Carbon 语义 token）

### Light（White 主题）
`--bg #ffffff` · `--layer #f4f4f4`（Gray 10）· `--layer-2 #e0e0e0`（Gray 20）
`--line #e0e0e0` · `--line-strong #8d8d8d`（Gray 50）
`--text #161616` · `--text-2 #525252` · `--text-3 #8d8d8d`
`--blue #0f62fe` · `--blue-hover #0043ce` · `--blue-soft #edf5ff` · `--blue-tag #d0e2ff`
语义：`--ok #00b37e`（翡翠绿，替换原 Carbon 复古绿 `#24a148`）· `--warn #f1c21b` · `--err #da1e28` · `--violet #8a3ffc`（各配 `-soft` 背景与 `-text` 前景）

### Dark（Gray 100 主题）
`--bg #161616` · `--layer #262626`（Gray 90）· `--layer-2 #393939`（Gray 80）
`--line #393939` · `--line-strong #6f6f6f`
`--text #f4f4f4` · `--text-2 #c6c6c6` · `--text-3 #8d8d8d`
`--blue #4589ff`（饱和）· `--blue-hover #78a9ff` · `--blue-tag #0043ce`
`--ok #2ee6a8`（亮翡翠绿）· `--warn #f1c21b` · `--err #fa4d56` · `--violet #be95ff`

> 语义色一律成对使用：底色用 `-soft`，文字用 `-text`，保证对比度达标。

## 字标（LOGO）

三端顶栏字标为 **蓝色横线条纹的衬线字**：IBM Plex Serif **700** 字形、**200px** 字身，填充横线 pattern（`url(#vstripes)`，22 单位周期），颜色取强调色 `--blue`（浅 `#0f62fe` / 深 `#4589ff`），渲染尺寸 67.5×22px。
viewBox 严格贴合字形墨迹（`2 85 580 189`），并对字形**顶部/底部各 15 单位做实心封边**（clipPath），使横线不覆盖衬线的上下端；`.shell-brand` 设 `line-height:1` 保证字标在 48px 顶栏内垂直居中。

## 版式

- 字体栈：`"IBM Plex Sans", "PingFang SC", "Microsoft YaHei", -apple-system, sans-serif`。
- 等宽：`"IBM Plex Mono"`，用于所有数值、指标 ID、MQTT topic、时间戳。
- 全局 `letter-spacing:.16px`；小标签 `11px / .32px / 大写`（Carbon eyebrow 风格）。
- 数值 `font-variant-numeric: tabular-nums`。
- 大标题用 400（不用 600），靠字号与留白建立层级，避免「AI 味」的粗体堆叠。

## 结构与间距

- 8px 网格：4 / 8 / 12 / 16 / 24 / 40。
- 顶栏 48px；左面板 320px；内容区 `20px 24px` 内边距。
- 卡片用 **1px 网格线拼接**：每个 tile 自带 `border-right/bottom`，容器只保留上/左外框，`gap:0`，未占满的网格不留任何底色（背景即画布色）。
- 分节标题使用 `eyebrow`（11px 大写 + 右侧延伸细线）。

## 组件规则

- **按钮**：主按钮实心蓝、0 圆角、高 40px；`tertiary` 描边；`ghost` 无边框蓝字；`subtle` 描边灰。
- **输入框**：下划线式，高 40px，聚焦 `outline:2px solid var(--focus); outline-offset:-2px`。
- **Tag**：全站唯一圆角元素（16px 胶囊，高 20px），状态色成对使用。
- **导航**：选中项 3px 蓝色下划线 + 白字。
- **数据表**：表头灰底大写，单元格 1px 网格线，hover 整行变色。

## 主题切换

顶栏右侧三段控件：**自动 / 亮 / 暗**，写 `localStorage['veglia-theme']`。
`auto` 跟随 `prefers-color-scheme`，系统变化时实时响应；ECharts 按新配色重绘。

## 左栏布局

左侧面板 `position:sticky; top:48px; height:calc(100vh - 48px); align-self:stretch; overflow-y:auto`，背景灰色一直铺到视口底部。
普通分节 `flex:none`（不被压扁）；最后一个分节 `.psec-grow{flex:1 1 auto; min-height:280px; display:flex; flex-direction:column}` 吃掉剩余高度，
其中的列表（事件 / 异常事件 / 原始消息）`flex:1; min-height:0; overflow:auto`。窗口较矮时整个左栏纵向滚动，底部内容始终可达。

## Favicon

三端共用：`favicon.ico`（16/32/48 多尺寸）、`favicon.png`、`favicon.svg`（矢量）、`apple-touch-icon.png`（180px）。
图形为 **白底 + 品牌蓝 VEG**（完全直角，无圆角）；16/32px 用实心 V 保证清晰，48px 以上用 VEG 字标。

## 独立编译版本的应用图标

- macOS 26（Tahoe）风格：1024 画布、824 内容区、圆角 186、浅色渐变底板 + 投影，蓝色 VEG 字标。
  源文件 `shared/assets/icons/veglia-icon.svg` / `veglia-icon-1024.png`；`.icns` 为 `shared/assets/icons/Veglia.icns`。
- macOS 桌面版以 `shared/assets/Info.plist` 为模板生成 `Veglia <End>.app` 的 `Contents/Info.plist`，图标取自 `shared/assets/icons/Veglia.icns`，Finder 与程序坞直接显示。
- Windows 单文件 exe 内嵌 `shared/assets/icons/veglia.ico` 作为程序图标；Linux AppImage 使用 `veglia-icon-256.png`。

## 连接状态文案（三端统一）

- 导航与页面标题：三端统一使用 **「实时总览」「异常事件」**（发布端原「实时预览」、订阅端原「实时数据」、分析端原「异常记录」已统一）。
- 顶栏状态胶囊：已连接 → **「MQTT 已连接」**；断开 → **「MQTT 重连中…」**；初始 → 「连接中…」。
- 侧栏「MQTT 状态」行：已连接 → 「已连接」；断开 → 「重连中…」。
- 设备在线状态：「在线 / 离线」。

## 顶栏指标与版本（三端统一）

- 速率标签统一为 **「消息速率」**，单位统一 **msg/min**。卡片内速率同样用 msg/min。
- 侧栏均显示 **「版本」**（三端样式统一：`.kv` 行、7px 上下内距、mono 12px），格式带 `v` 前缀（`v1.0.0`），取自各端 `/api/health` 的 `version`。

## 停传指标隐藏（三端）

卡片默认显示徽章；**鼠标靠近 X 热点**（30×24，绝对定位覆盖徽章位置并略外扩，`opacity:0` 但仍可命中）时徽章淡出、**×** 淡入并缩放到位（切换有动画）。**只有悬停到 X 图标本身（12×12）才变红** `--err`——显示区明显大于变红区。点击仅**隐藏显示**（不停止采集/发布/存储），状态记入 `localStorage`。
被隐藏的卡片在网格末尾汇总为「已隐藏 N 个…」提示条，点击 chip 即可恢复。

## 空态

不使用灰色填充块或虚线框。空态 = 画布底色 + 顶部一条 28×2px 蓝色短线（`::before`）+ 17px 标题 + 12px 灰色说明，整体居中留白。

## 禁用项（去 AI 味清单）

- 渐变色、彩色光斑、毛玻璃、发光阴影、玻璃拟态。
- 大圆角卡片（>8px）、卡片投影。
- 多色图表默认配色、彩虹标签。
- 加粗大标题、居中大 hero、emoji 图标。

## 备份

- v1（深色霓虹）`history/webui-v1/`
- v2（中性扁平）`history/webui-v2/`
- v3（分层毛玻璃）`history/webui-v3/`
- v4（Precision Instrument）`history/webui-v4/`
- v5（Carbon 首版，深色 header / 复古绿 / 绿竖线）`history/webui-v5/`
- v6（浅色 header / 翡翠绿 / 左栏不铺满 / 图标 LOGO）`history/webui-v6/`
