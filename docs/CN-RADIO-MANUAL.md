# GTA6 Custom Radio（CN 版）设置说明书

本文档说明如何把 B站 / 网易云音乐的"收藏夹、歌单、专辑"配成 Custom 电台的播放来源，以及如何随意增减来源、命名、加封面。上游英文通用设置见同仓库 [SETTINGS.md](../SETTINGS.md) 与 [README.md](../README.md)。

数据目录（下文称"数据目录"）：`<游戏目录>\bin\plugins\gta6-custom-radio\`，本机为 `D:\game\shinen-amd\bin\plugins\gta6-custom-radio\`。

---

## 一、收藏夹播放目前靠什么（直接回答）

**不是"某个写死的指定收藏夹"**，而是**你手动指定的任意链接**，放在 `youtube.txt` 里，一行一个来源。每个来源可以是一个 B站收藏夹、UP主空间、歌单、专辑、单个视频，或网易云的歌单/专辑/歌手/电台，**可以混合**（多个来源并存，用切源按钮切换）。

- **收藏夹 = B站收藏夹集合链接**，格式：
  - 指定某个收藏夹：`space.bilibili.com/<UID>/favlist?fid=<收藏夹ID>`（`fid` 参数会被保留）
  - 或整个收藏夹页：`space.bilibili.com/<UID>/favlist`
- **歌单 = 网易云歌单**：`music.163.com/#/playlist?id=<歌单ID>`（网易云是 hash 路由，带 `#/`）
- **单个视频 = B站 BV 号**：`bilibili.com/video/BV...`（多 P 可加 `?p=N`）
- **UP主空间**：`space.bilibili.com/<UID>/video`（全部投稿）、`.../audio`（音频）、`.../lists`（收藏夹列表）
- **其他**：B站 `audio/au...`（音频）、`bangumi`（番剧）、`medialist`；网易云 `song/album/artist/toplist/mv/dj`

来源列表上限 **64 个库来源**（另有 Local Music、Spotify/Apple/TIDAL 专用槽位）。满了会提示 "No free slot"（无空闲槽位），移除未用来源后重启游戏。

### 混合播放

是，支持混合：`youtube.txt` 里可以同时放 B站收藏夹、网易云歌单、本地音乐（`music` 文件夹），它们都是 Custom 电台下的独立来源。当前用**来源切换键**切换：手柄在电台轮内点按 Menu / View（xbox 预设），键盘 `Page Down` / `Page Up`。

### 私密收藏夹 / 无损音质

需要 `cookies.txt`（Netscape 格式，从已登录浏览器导出）放在数据目录：
- B站：`SESSDATA` cookie → 解锁私密收藏夹 + 高音质
- 网易云：`MUSIC_U` cookie → 解锁无损
- 没有 cookies 只播放免费音质格式

本机已配好 `cookies.txt`（B站 SESSDATA → 2027-06、网易云 MUSIC_U → 2028-01）。

---

## 二、如何添加 / 管理来源（收藏夹、歌单等）

### 方式 1：游戏内粘贴（推荐，即时生效）

1. 复制 B站 / 网易云链接。
2. 游戏内 `Pause → Custom Radio Settings → Sources → YouTube Links → Add copied link`。
3. 状态变 **Ready** 后，调到 Custom，切到新来源。若 **Failed**，打开条目选 **Retry link**。

### 方式 2：直接编辑 `youtube.txt`

一行一个链接，`#` 开头是注释。**命名**：`名字=链接`，例如：

```
Chill Mix=https://space.bilibili.com/123456/favlist?fid=789
夜曲歌单=https://music.163.com/#/playlist?id=12345
```

文件保存后游戏内 1-2 秒生效（加的行被加入、删的行被移出 Custom）。**注意**：用 UTF-8 编码保存（无 BOM 亦可，程序按 CP_UTF8 读）。

### 移除 / 恢复

- 游戏内：`Sources → YouTube Links` 选中来源 → 移除。
- 文件：删掉对应行。被移除的来源从 Custom 下线（索引不移动，切换跳过它）。

---

## 三、封面（正在播放卡片左侧）

- **当前**：卡片左侧封面 = `default_cover.png`，对所有来源、所有歌曲都一样。它是你给的 `D:\Art\test.png` 复制而来（2945x2896），程序用 WIC 解码、保持比例缩到 512 内再显示。
- **文件位置**：VISE 只读它自己的资源根 `<bin>\scripts\`，所以封面放 `D:\game\shinen-amd\bin\scripts\default_cover.png`（不是 mod 数据目录）。
- **逐曲封面**（每首歌的真实封面 `cache\<id>.jpg`）：`--write-thumbnail` 已在下歌时生成，但**尚未接入卡片显示**——第二阶段。
- **逐来源封面**（每个收藏夹/来源一个专属封面）：需要一小段代码改动（把"来源 → 封面文件"的映射接进正在播放卡片的封面逻辑），当前未实现，可作为增强。

> 提示：图片需 ≤2048x2048 才能走 VISE `draw_image`；超过则当前 canvas 路径兜底（自动缩放）。建议直接用默认封面即可，后续接逐曲封面时无需改图片。

---

## 四、缓存与下载（防"满"）

- **缓存上限**：`radio.ini` 的 `youtube_cache_mb=512`（本机设为 512MB）。超限自动按 LRU 清理，最久未播的歌先删。
- **单曲上限 50MB**：任何 >50MB 的音频（如无损 flac 大文件）**直接跳过，不下载也不播放**，避免一首占满缓存。
- **只下音频不下视频**：`-f bestaudio/best`。
- **下歌同时存封面**：`--write-thumbnail --convert-thumbnails jpg`，但封面暂不显示（见"逐曲封面"）。
- 下载失败自动清理 `.part/.ytdl/.temp` 残留。

---

## 五、控制与手感（当前 xbox 预设）

`radio.ini` 已设 `controls_preset=xbox`（手柄电台轮控制）。

| 动作 | xbox 预设 |
| --- | --- |
| 进/出电台轮 | 长按 十字左 |
| 下一曲 / 上一曲 | 点按 Menu / View |
| 下一源 / 上一源 | 长按 Menu / View（4s） |
| 音量加 / 减 | Y / B |
| 快进 / 快退 | RT / LT |
| 播放 / 暂停 | 按住 R3（2s） |
| 单曲循环 | 按住 X（2s） |

键盘预设/自定义：`controls_preset=keyboard` 或 `custom`，逐键改 `key_*` / `pad_*`。改预设需**重启游戏**生效。

---

## 六、增加"新电台 / 新收藏夹"怎么理解

- **新收藏夹**：往 `youtube.txt` 加一行新链接（或菜单粘贴）就是一个新来源，无需重启（秒级生效）。
- **新来源 = 新"电台条目"**：当前 Custom 是电台轮上的**一个**条目，内部可挂多个来源；要"轮上多个独立电台条目"是更大的改动（把 Custom 拆成多电台），当前未实现，可作后续需求。
- **新封面**：见第三节——当前是统一 `default_cover.png`；逐来源/逐曲封面是后续增强。

---

## 七、常用设置速查（本机现状）

| 项 | 值 | 说明 |
| --- | --- | --- |
| `controls_preset` | `xbox` | 手柄电台轮控制 |
| `youtube_cache_mb` | `512` | 缓存上限（MB），超限 LRU 清理 |
| `youtube_preload` | `off` | 预载策略（off/songs/size） |
| `custom_logo` | `logo.png` | 电台轮 Custom 图标（数据目录内） |
| `station_name` | `Custom` | 电台轮上 Custom 的名称 |

全部设置与默认值见上游 [SETTINGS.md](../SETTINGS.md)。

---

## 八、故障排查

- **没声音**：先看 `radio.log` 尾部。`didn't play (YouTube refused it...)` = 解码 0 帧（曾因把封面 jpg 当音频，已修）；`saved ... (0.0 MiB)` = 取到封面而非音频（已修，只认音频扩展名）。
- **UI 显示 "?"**：VISE 字体系统**不含中文字形**（硬编码），换字体无效。本版 UI 已回退英文。
- **某首歌超大被跳过**：正常，>50MB 一律跳（日志 `over the 50 MiB song limit; skipping this song`）。
- **封面不显示**：确认 `D:\game\shinen-amd\bin\scripts\default_cover.png` 存在；重启游戏（VISE 启动时探测 scripts）。
- **加不了来源**：来源已满 64 个，或链接格式不对（见第一节格式表）。

---

## 九、文件清单（数据目录）

| 文件 | 用途 |
| --- | --- |
| `youtube.txt` | B站/网易云来源列表（一行一个，`名字=链接`） |
| `cookies.txt` | 登录态（B站 SESSDATA / 网易云 MUSIC_U）→ 私密收藏夹 + 无损 |
| `radio.ini` | 设置（控制、缓存、封面、预载等） |
| `radio.log` | 运行日志（`youtube:` 行 = 下载/播放进度） |
| `cache\` | 音频缓存（自动按 512MB LRU 清理） |
| `music\` | 本地音乐文件夹 |
| `default_cover.png` | 默认封面（实际读 `<bin>\scripts\default_cover.png`） |
| `tools\` | yt-dlp / FFmpeg / Deno 等下载工具 |
