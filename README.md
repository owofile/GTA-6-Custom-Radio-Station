# GTA6 Custom Radio · CN 版

> 本仓库是 [kunaiss/GTA-6-Custom-Radio-Station](https://github.com/kunaiss/GTA-6-Custom-Radio-Station)
> 的**中文定制 fork**（分支 `cn`，[owofile/GTA-6-Custom-Radio-Station](https://github.com/owofile/GTA-6-Custom-Radio-Station)）。
> 我们在上游的基础上做了大量改动：换了电台源、加了复合电台与管理页面、重做了中文 UI 与缓存机制。
> 本文档以**我们改了什么**为主；上游英文说明（安装、控制、设置、FAQ、构建）保留在文末"上游参考"。

---

## 这是什么

把 bilibili / 网易云音乐作为 **GTA6 电台源**（替代上游的 Spotify / Apple / TIDAL / Plex），
支持**一台电台、多个歌单**（复合电台），轮盘上切换歌单、左上角显示歌单卡、右上角显示切歌弹窗。
游戏音频在车内、隔门、走远都有对应衰减；B 站只保留 6 分钟内歌曲；缓存自动清理不塞满。

![游戏内截图：轮盘 + 左上歌单卡 + 右上切歌弹窗](docs/screenshot.png)

*游戏内：电台轮盘打开时，左上角是苹果玻璃方形歌单卡（封面 + 歌单名），右上角是切歌弹窗（封面 + 歌名 + 上传者）。*

![电台管理工具界面](docs/images/radio-tool.png)

*电台管理工具（radio-tool）：左侧歌单列表（可拖放）、中间编辑（名称 / 封面 / 随机 / 时长豁免 + 来源与歌曲两个列表）、右侧曲库浏览器（列出 B 站收藏夹，点"看歌曲"展开，每首可加，>6 分钟标注将被跳过）。*

---

## 快速开始

1. 装好（见 [设置说明书](docs/CN-RADIO-MANUAL.md)）。
2. 双击 **`radio-tool.cmd`**（仓库根）→ 浏览器打开电台管理界面 → **"列出我的收藏夹"** 直接看到你所有
   B 站收藏夹名字（不用手输 id）→ 点"看歌曲"把歌列出来 → 逐首"+"加入 / "整夹加为来源" / 拖到左侧歌单
   → 填名字、上传封面 → **保存**。
3. **完全重启游戏**，wheel 上出现一个电台（`station` 名），**按 X**（列表打开时）在歌单间切换
   （如 bilibili ↔ gura），左上角一张**苹果玻璃方形卡**实时显示当前歌单封面和名字。

---

## 我们改了什么（相对上游）

### 电台源：bilibili + 网易云（替代上游流媒体）

- 上游的 Spotify / Apple / TIDAL / Plex 换成 **bilibili + 网易云**（yt-dlp 下载）。
- 默认电台名 `bilibili`；`cookies.txt` 支持 B 站私密收藏夹 / 高音质、网易云无损。

### 复合电台：一台电台、多个歌单

- `radios.json` + 外部 HTML 工具（`radio-tool.cmd`，本地 Deno 服务）。
- wheel 上一个电台（`station` 名）+ 里面 N 个歌单，每个歌单独立 **名字 / 来源 / 封面 / 播放模式 / 时长豁免**。
- **X 键（列表打开时）在歌单间切换**。
- 详见 [CN-RADIO-RADIOS.md](docs/CN-RADIO-RADIOS.md)（数据契约）与 [CN-RADIO-PLAYLISTS.md](docs/CN-RADIO-PLAYLISTS.md)（实现 + 排障经验）。

### 中文 UI（VISE 无 CJK 字形，用 GDI 渲染）

- **切歌弹窗**（右上）：封面 + 中文歌名 + 上传者，几秒淡出。B 站走 view API 取真实标题/封面。
- **歌单卡**（左上）：**苹果玻璃方形卡**——深色半透明玻璃、对称圆角、上方圆角封面居中、下方歌单名居中、
  柔和投影、带外间距，轮盘打开期间常驻，切换歌单约 1 秒内换新。
  设计与实现见 [CN-RADIO-UI-REDESIGN.md](docs/CN-RADIO-UI-REDESIGN.md)，
  修复复盘（含"五颜六色撕裂线"根因）见 [analysis/cn-radio-2026-12-18/UI-PLAYLIST-CARD-FIX.md](analysis/cn-radio-2026-12-18/UI-PLAYLIST-CARD-FIX.md)。
- 中文一律用 **Microsoft YaHei / Segoe UI 系统字体**渲染进 PNG 再交给 VISE（GDI 路径）。

### 播放策略：只留 6 分钟内 + 长视频流式

- **只留 6 分钟内**：B 站视频 >360s 当非歌曲（原声集/合集/直播），不进播放、不下载、不占缓存；
  单曲 >200MB 兜底删。某电台勾"时长豁免"则保留，走流式播放。
- **长视频流式**：任何 >6 分钟的歌/视频不下载整段，管道流式喂 ffmpeg（即点即播、缓冲 ~1MB、放完即弃、
  不占缓存、无需删除），缓存/预载自动跳过。

### 缓存机制：上限 + LRU + 孤儿清扫

- 上限 `youtube_cache_mb`（本机 512MB），`.part` 下载残留自动清，超限 LRU 清理。
- 三处堆积 bug 已修（P1/P2/P3，详见 [analysis/cn-radio-2026-12-18/README.md](analysis/cn-radio-2026-12-18/README.md)）：
  - **P1** 歌单/弹窗快照 PNG 跨会话孤儿残留 → 启动清扫 `now_playing_N.png` / `playlist_N.png`。
  - **P2** radio-tool 上传封面替换/删歌单不删旧文件 → 保存后扫未引用 `cover_*`。
  - **P3** cache 会话启动不主动 prune → 启动后唤醒 cacher 清 `.part/.ytdl/.temp`。

### radio-tool 管理页面

- 本地 Deno 服务（127.0.0.1:8787），`radio-tool.cmd` 一键启动。
- 列出我的 B 站收藏夹（不用手输 id）、看歌曲、加歌、整夹加为来源、拖拽排歌单、上传封面、随机 / 时长豁免。

---

## 操作

| 操作 | 键盘 | Xbox（`controls_preset=xbox`） | 说明 |
| :--- | :--- | :--- | :--- |
| 切歌单（列表打开时） | Page Down | X | wheel 上电台内切换歌单 |
| 下一首 / 上一首 | End / Home | D-pad ↑ / ↓ |  |
| 播放 / 暂停 | Pause | — |  |
| 音量 - / + | `-` / `=` | B / Y |  |

自定义键位与手柄预设见上游 [Controls presets](#controls-presets)（`controls_preset=xbox` 即只用 Xbox 手柄键）。

---

## 数据与日志位置

| 内容 | 位置 |
| :--- | :--- |
| 插件（ASI） | `<runner>\bin\plugins\gta6-custom-radio.asi` |
| 电台数据 | `<runner>\bin\plugins\gta6-custom-radio\`（radios.json / radio.ini / music / cache / cookies.txt） |
| 日志 | 同目录 `radio.log`（当前运行）、`radio.log.1`（上一次）、`vise.log`（加载错误） |
| 歌单卡/弹窗快照 | 同目录 `scripts\playlist_N.png` / `now_playing_N.png` |

---

## 安装与更新

1. **完全关闭游戏**。
2. 运行安装器（上游 [Install-GTA6-Custom-Radio.cmd](https://github.com/kunaiss/GTA-6-Custom-Radio-Station/releases/latest/download/Install-GTA6-Custom-Radio.cmd)）或手动替换：
   - 更新：覆盖 `plugins\gta6-custom-radio.asi` 与 `custom-index.lsix` / `dj-index.lsix`（保留自己的 `radio.ini`、`music`、`cookies.txt`）。
   - 新装：先装 [VISE](https://github.com/letilav0/VISE/releases/latest)，复制 `plugins` 目录；删除旧 `gta6-fm.asi`。
3. **改 `.asi` 必须完全重启游戏**才生效（非热重载）。

VISE 兼容：本 mod 面向 VISE **0.6.2**，兼容 0.4.0 / 0.5.0 / 0.5.2 / 0.6.2。其他版本可能可用；
若报 `abi_mismatch`，请确认 VISE 版本匹配。

---

## 排障（CN 常见）

| 症状 | 先查 |
| :--- | :--- |
| 没有 `radio.log` | 检查 `<runner>\bin\plugins\gta6-custom-radio\`；`vise.log` 看加载错误 |
| 无 Custom 电台 | 出车再进；看 `wheel:` 日志；找旧 `gta6-fm.asi` |
| 歌单卡/弹窗没图 | 看 `scripts\` 是否有 PNG；VISE 纹理按路径缓存，换歌单需新文件名（机制已有） |
| 中文乱码/方块 | VISE 无 CJK，靠 GDI 系统字体；确认系统有 Microsoft YaHei |
| B 站歌不进播放 | 多为 >6 分钟（被当非歌曲）或私密无 cookies；看 `radio.log` 的 `youtube:` 行 |
| 封面颜色不对 | 已修复（RGBA 源直写进 BGRA DIB 的 R/B 交换 bug），见 `analysis/cn-radio-2026-12-18/covercheck.ps1` |
| 歌单卡渐变撕裂 | 已修复（unsigned 下溢），见 `analysis/cn-radio-2026-12-18/UI-PLAYLIST-CARD-FIX.md` |
| 两个音源同时响 | 检查 `.lsix` 与游戏版本匹配；或设 `silence_clone=1` |
| 输入重复 | 关闭 `plugins\vise-mnk.asi`（改名 `.off`）并重启 |

---

## 上游参考（安装、控制、设置、FAQ 等，保留自上游）

上游英文说明：Add your own station to GTA VI's radio wheel. Play local music, YouTube playlists, Plex or Spotify.
Rename the station, change controls and manage music from the pause menu. Tune in from a car or a speaker.

**[Download installer](https://github.com/kunaiss/GTA-6-Custom-Radio-Station/releases/latest/download/Install-GTA6-Custom-Radio.cmd)** ·
**[Download ZIP](https://github.com/kunaiss/GTA-6-Custom-Radio-Station/releases/latest/download/GTA6-Custom-Radio.zip)** ·
[All settings](SETTINGS.md) · [Credits](#credits)

### Music sources (upstream)

- **Local files**: 放 `music` 文件夹，支持 MP3/FLAC/WAV/OGG/MP4/M4A/AAC/WMA，自动扫描。
- **YouTube / YouTube Music**: 链接须公开或 unlisted；首次用会下载 yt-dlp/Deno/FFmpeg（约 150MB）。
- **Spotify**: 经 Windows 媒体控制接管；**Plex**: `plex.txt` 配置服务器与 token。

### Controls (upstream)

| Action | Keyboard | Xbox | PlayStation |
| :--- | :--- | :--- | :--- |
| Next / previous song | End / Home | D-pad ↑ / ↓ | D-pad ↑ / ↓ |
| Play / pause | Pause | — | — |
| Rewind / fast-forward | U / O | LT / RT | L2 / R2 |
| Volume down / up | `-` / `=` | B / Y | Circle / Triangle |
| Next source | Page Down | X | Square |
| Previous source | Page Up | — | — |

### Controls presets

`controls_preset` in `radio.ini`（改后重启）：`custom`（默认）/ `auto` / `xbox` / `dualsense` / `keyboard`。

### In-game settings

Pause → Custom Radio Settings。常用：**Playback → Shuffle / Repeat / Even out song volume**、
**Appearance → Station name / Show lyrics / Show progress bar**、**World → Genre filter → Custom Radio chance**。
见 [menu guide](docs/pause-row.md) 与 [settings reference](SETTINGS.md)。

### Station logo

放一张正方形 `logo.png`（理想 256x256）在 `radio.ini` 旁，重启生效；`custom_logo=logo.png` + `station_icon=-1`。

### Where your files live

| Setup | Radio folder |
| :--- | :--- |
| Standalone | `<runner EXE folder>\plugins\gta6-custom-radio\` |
| Frontier | `<runner>\bin\script-host\gta6-custom-radio\` |

### FAQ

- **Can I add music while playing?** Yes, local files / YouTube links.
- **Can I use a private YouTube playlist?** No, make it unlisted or public.
- **Will an update delete my music or settings?** No, use Install / Update, not Uninstall.

---

## Building from source

Visual Studio 2022 + Windows SDK + CMake 3.24+ + stable Rust (x86_64-pc-windows-msvc)：

```bat
git clone --branch v0.4.0 --depth 1 https://github.com/letilav0/VISE vise-sdk-src
cmake -S . -B build -A x64 -DVISE_ROOT=vise-sdk-src
cmake --build build --config Release
```

输出：`build\modules\Release\gta6-custom-radio.asi`。

---

## Credits

- 上游 PC/VISE 移植：**kunaiss**（GTA6 Custom Radio），基于 **mastersword64** 的 **GTA6-FM**（PS5 原版）。
- 运行于 **VISE** by letilav0：https://github.com/letilav0/VISE
- 本 CN fork：**owofile**（复合电台、B 站/网易云源、中文 UI、缓存修复、radio-tool）。
