# GTA6 Custom Radio（CN 版）架构说明

面向要改这个 mod 的人：模块划分、VISE 集成方式、渲染管线、来源/电台模型、下载管线、关键数据流。配套看 [CN-RADIO-MANUAL.md](CN-RADIO-MANUAL.md)（使用/配置）与 [SETTINGS.md](../SETTINGS.md)（全部设置）。

版本基线：CN 版基于 kunaiss 上游，叠加 B站/网易云支持；运行于 GTA6 1.0.2.1 + VISE 0.6.2（`bin\vise_core.dll`）。本机为 AMD 平台（shinen-amd / 官方 larpcity larp AMD 构建）。

---

## 1. 模块划分（src/）

| 文件 | 职责 |
| --- | --- |
| `plugin.cpp` | 入口：VISE 回调（on_tick）、OverlayState 填充、`o.np_art` 封面设置、controls_list 控制标签、youtube.txt 来源增删、service_pause_menu |
| `overlay.cpp` | VISE UI 桥：`bridge_draw`、`UiBridge` 结构（240 字节）、`load_ui_font`、`cover_abs_path`/`cover_load`（WIC→RGBA）、canvas 封面绘制 |
| `overlay.hpp` | `OverlayState`（含 `np_art`） |
| `radio_hud.hpp` | HUD 卡片：`Card`（labels/glyphs/boxes + `art` 封面槽）、`layout()` 正在播放卡片 + 封面槽 |
| `radio_engine.hpp/.cpp` | 播放引擎：`Station`、`RadioEngine`（add_station/set_tracks/next_track）、`kMaxStations=67`（64 库 + Spotify/Apple/TIDAL） |
| `youtube.cpp/.hpp` | B站/网易云下载与播放：yt-dlp 封装、`yt_cached`（音频白名单）、`prune_cache`、`remove_partial`、`PcmProcess`（流式）、`yt_config` |
| `menu_*.hpp/.inc/.cpp` | 设置菜单：catalog/native/draw/integration/local_files/settings/settings_layout/spotify_live/shared_pause/surface_main/vise_pause/pause_row |
| `menu_gdi.hpp` | GDI 设置页（UTF-8↔UTF-16 CP_UTF8 转换） |
| `menu_stock_assets.hpp` | 内置字体/素材：`StockFaces`（body.ttf/heading.ttf→Barlow） |
| `level.cpp` | 响度均衡（ReplayGain / 后台测量） |
| `lyrics.cpp` | 歌词（LRCLIB） |
| `ds_pad.cpp` | 手柄枚举（usage page 1 usage 5 = game pad） |

辅助库：`gta6fm_decoders`（音频解码）、`radio_pause_reader`（暂停菜单读取）。

---

## 2. VISE 集成（关键）

- **运行时**：`bin\vise_core.dll` + `bin\vise.ini`（`root=<bin>`、`scripts_dir='scripts'`、`plugins_dir='plugins'`、`tick_hz=60`、`enable_overlay=true`）。`bin\plugins` 下加载 `gta6-custom-radio.asi`（VISE 启动时注入）。
- **UI 桥**：`vise_core_get_ui_bridge` 返回 size=240 结构（反汇编确认），字段偏移 `draw_image=0x80`、`load_font=0x88`、`draw_text_ex=0xA8`、`create_canvas=0xB0`、`draw_canvas=0xC0`。mod 用 `offsetof` + `b->size` 检查字段是否存在再调用。
- **资源根 = `<bin>\scripts\`**：`load_font`/`draw_image` 的相对路径都解析到 scripts 目录；scripts 外的路径被拒（VISE 硬性检查）。mod 数据目录（`bin\plugins\gta6-custom-radio\`）**不是** VISE 资源根。
- **渲染线程**：bridge 每帧在 VISE 渲染线程调用；游戏暂停时无 script tick，设置页从 overlay 的帧跑（`pause_menu_frame`，见 plugin.cpp）。

### 字体（中文限制）

`load_font` 走 Dear ImGui `ImFont` 管线（DLL 字符串 `Calling PopFont() too many times!` 佐证），而 **vise_core.dll 内没有 CJK glyph range 表**（0x4E00-0x9FFF、PUA、`GetGlyphRangesChineseSimplifiedCommon` 特征表全 0 命中）→ **VISE 字体不含中文字形，中文必显示 "?"，VISE 侧硬编码，mod 换字体无效**。本版 UI 已回退英文。

`load_ui_font`（overlay.cpp）顺序：主题字体 `radio-menu-theme/body.ttf`（或 heading）→ `fonts/Barlow*.ttf` → 系统 `bahnschrift.ttf`/`segoeuib.ttf`。全部拉丁无 CJK。

### 图片（2048 限制与 canvas 兜底）

- `draw_image` 硬上限 **2048x2048**（DLL 字符串 `source image is empty or exceeds 2048x2048`）。
- 默认封面 `default_cover.png` 是 2945x2896 → 走 **canvas 通道**：`cover_load()` 用 WIC 解码、保持比例缩到 ≤512、转 RGBA8，再 `create_canvas`→`update_canvas`→`draw_canvas` 上传绘制；失败回退 `draw_image`。路径基准 `cover_abs_path()`：`<bin>\scripts\`（VISE 资源根）优先，`<bin>\plugins\...\scripts\` 兜底。

---

## 3. 来源 / 电台模型

- `Station { name, url, youtube, media }`；`media` 1=Spotify 2=Apple 3=TIDAL。
- `RadioEngine`：`kMaxStations = kMaxLibraryStations(64) + 3`（Spotify/Apple/TIDAL 各一槽）。`library_slot_limit()` = 67 − 已用专用槽 −（Local Music 是否存在）。
- **来源 = youtube.txt 一行**（或菜单粘贴），每个来源 add_station 成一个 Custom 下的源。`youtube=true` 的源歌曲来自 `set_tracks()`（yt-dlp 拉取）。
- **源生命周期**：文件改动 1-2 秒内热生效（queue_youtube_read / reload_youtube_txt）；`set_station_off` 下线不移索引。
- **切换**：来源切换键（xbox 长按 Menu/View 4s；键盘 PGDN/PGUP）。
- **CN 版复合电台**：一个电台（`station` 名）里 N 个歌单，每歌单 = 一个 engine Station，
  切歌单 = `select_station`（X 键 / PGDN / hold Menu-View）。详见 [CN-RADIO-PLAYLISTS.md](CN-RADIO-PLAYLISTS.md)。

---

## 4. 下载 / 播放管线（youtube.cpp）

- **命令**：yt-dlp `-f bestaudio/best --write-thumbnail --convert-thumbnails jpg --no-playlist --no-mtime --max-filesize 50M`（下载）+ 流式 `-o -`（播放）。
- **缓存**：`g_cache`（数据目录 `cache\`）；`yt_cached(id, have)` 用 **音频扩展名白名单**（webm/m4a/mp4/opus/ogg/mp3/aac），**不认 jpg/webp**（修复：此前 `<id>.*` 通配先匹配到封面 jpg → 0 帧 → didn't play）。
- **50MB 跳过**：`kMaxSongBytes=50MiB`。下载命令 `--max-filesize 50M` 已知大小即跳；下载后兜底 `file_size(have)>50MiB` → 删除 + 标记跳过（含 preload 前进）。
- **清理**：`prune_cache()` LRU（纳入 jpg/webp，最久未播先删，上限 `g_cache_mb`=512）；`remove_partial()` 删 `.part/.ytdl/.temp`。
- **预载**：`g_pre`（songs/size 模式），`youtube_preload=off` 本机。
- **日志**：`youtube: saved %s in %.1f s (%.1f MiB)`；`file_size(have)` 是音频大小（修复后非 0）。

---

## 5. HUD / 正在播放卡片（radio_hud.hpp + overlay.cpp）

- `Card`：labels/glyphs/boxes + `art`（封面路径）、`art_x/y/w/h`。
- `layout()`：正在播放卡片，`has_art = !s.np_art.empty()` → 左侧封面槽（`max(em*2.6, sw*.040)`），文字右移。
- `plugin.cpp`：`o.np_art = card ? "default_cover.png" : ""`（当前统一默认封面；逐曲 `cache/<id>.jpg` 为第二阶段，逐源封面为增强）。
- 绘制：`bridge_draw` 里 label 用 `draw_text_ex`（有则换字体，否则 `draw_text`）；封面用 canvas（见 §2）。

---

## 6. 菜单

- **设置页**：注册 VISE `pause_menu` API（menu_pause_row.cpp `Custom Radio Settings registered via VISE pause_menu API`），游戏暂停时从 overlay 帧跑（`service_pause_menu` / `pause_menu_frame`，plugin.cpp）。无 script tick 时由 overlay 驱动。
- **GDI 设置页**：`menu_gdi.hpp`，UTF-8↔UTF-16 全部 CP_UTF8（menu_gdi.hpp:195、overlay.cpp:197、plugin.cpp:848）。
- **菜单主题**：`radio-menu-theme\`（body.ttf/heading.ttf、prompts\ 键帽图），在 VISE scripts 根（`<bin>\scripts\radio-menu-theme\`）。

---

## 7. 数据文件布局（bin\plugins\gta6-custom-radio\）

```
youtube.txt          B站/网易云来源（一行一个，名字=链接）
cookies.txt          登录态（SESSDATA / MUSIC_U）
radio.ini            设置（controls_preset=xbox, youtube_cache_mb=512, custom_logo=logo.png）
radio.log            运行日志
cache\               音频缓存（LRU 512MB）
music\               本地音乐
default_cover.png    默认封面（实际读 <bin>\scripts\default_cover.png）
tools\               yt-dlp / FFmpeg / Deno
radio-menu-theme\    菜单主题（备份）
fonts\               Barlow 字体
```

VISE 资源根 `<bin>\scripts\`（非 mod 目录）：
```
scripts\default_cover.png          默认封面（draw_image/canvas 读这里）
scripts\radio-menu-theme\          菜单主题（body/heading.ttf + prompts\）
scripts\fonts\                     Barlow（g_font_times 数字 fallback）
```

---

## 8. 已知限制 / 后续

| 项 | 现状 | 后续 |
| --- | --- | --- |
| 中文 UI | 回退英文（VISE 无 CJK 字形，硬限制） | 除非换渲染通道（canvas+GDI+ 自渲染，风险高） |
| 逐曲封面 | 未接入（缩略图已下载） | 接 `cache\<id>.jpg` 进卡片 |
| 逐来源封面 | 未实现（统一 default_cover.png） | 加"来源→封面"映射 |
| 轮上多电台 | Custom 单条目多来源 | 拆多电台（大改） |
| 音质/码率 | 50MB 上限兜底 | 可选码率/格式白名单 |

---

## 9. 切歌弹窗 / 电台改名（本次新增）

### 9.1 切歌弹窗（nowplaying.cpp/.hpp）

- **目的**：右上角弹一张卡片（封面 + 中文歌名 + 上传者），几秒后淡出，让用户知道切到了哪首。
- **文件**：`src/nowplaying.cpp/.hpp`，独立 worker 线程（`nowplaying_start/stop`），不阻塞音频。
- **数据源**：B站走 view API（`api.bilibili.com/x/web-interface/view?bvid=`）取真实 `title`/`owner.name`/`pic`；网易云/其他用引擎 publish 的回落标题。view API 失败时跳过弹窗（不下发假数据）。
- **封面下载**：`http_get`（winhttp，B站 pic 需 `Referer: https://www.bilibili.com`）；失败**重试一次** + 打日志（`cover download failed` / `cover decoded` / `cover=real|default`）。
- **中文渲染**：VISE 无 CJK 字形，所以用 **GDI**：`CreateFontW(L"Microsoft YaHei")` + `DrawTextW` 到 top-down 32bpp BGRA DIB，WIC 存 PNG。这是硬限制，中文不能用 VISE 文本。
- **alpha 镂空坑（已修）**：GDI ClearType 把文字像素的 **alpha 通道写成 0**（全透明），VISE 按 alpha 混合后文字镂空。渲染后**强制整卡 alpha=255**（文字已在 RGB 里与深背景正确混合）。卡片 460x118，背景不透明。
- **VISE draw_image 按路径缓存纹理（关键坑）**：固定文件名 `now_playing.png` 永远显示第一首 → **每首递增** `now_playing_<seq>.png`（`g_seq` atomic），`seq>=2` 时删 `seq-2` 文件。路径相对 `<bin>\scripts\` 根。
- **启动抑制**：引擎只在你**真正按切歌**（next/prev track）时置 `user_switched_`；启动自动恢复/自动播放**一律不弹**（之前"忽略第一首"不够，启动恢复的电台第二首就弹了）。`nowplaying_on_song` 只响应 `user_initiated=true`，且过滤空 id、同 id 去重。
- **坐标**：`overlay.cpp` `bridge_draw` 前移 `sw/sh`，弹窗用 swap chain 尺寸（3 秒内有 Present）否则窗口客户区。
- **时序**：`kFadeInMs=180 / kHoldMs=3000 / kFadeOutMs=550`，`GetTickCount64` 计时，超时 `g_show=false`。

### 9.2 电台改名 Custom → bilibili

- 电台名来自 `g_cfg.station_name`（`plugin.cpp`），配置 `radio.ini` `station_name=...`；源码默认 4 处（plugin.cpp 定义、INI 模板、fallback）改为 `bilibili`。
- 设置目录 `menu_catalog.inc` 的 `station_name` 默认值也改 `bilibili`。
- **产品名 / 模块名 "Custom" 不动**（`Custom Radio Settings` 设置页、`custom_logo` 等是 mod 标识）。

### 9.3 崩溃根因（已修）

- `menu_ui.cpp` `get("spotify")` 判空（去 Spotify 后菜单仍引用）→ 已加空检查。
- `radio_engine.cpp` `YtSource::id` 封面 id 遮蔽 bug → 已修。

### 9.4 给 AI 的快速添加电台

- `docs/CN-RADIO-AI-GUIDE.md`：AI 按它把任意 B站收藏夹/UP 主/歌单、网易云歌单加进电台——**只改 `youtube.txt` 一行**，游戏内 1-2 秒自动生效，不需要重编译/重启。

### 9.5 缓存 / 长视频过滤（youtube.cpp）

- **只留"歌"**：`list()` 构建来源后，对 B站 BV id 逐首查 view API 时长，**>360s（6分钟）当非歌曲剔除**（原声集/合集/直播/长混音），不进播放、不缓存。时长查询失败保守保留（宁多勿漏）。多 P 用对应页时长。`YtTrack.duration` 缓存到 track，避免重复查。某电台 `allow_long` 时**不剔除**，但照查时长（好让下面"长视频流式"判断生效）。
- **长视频流式**（CN 新增）：>6 分钟（`kLongSongSec`，youtube.hpp）的歌/视频**一律不下载整段**——`YtSource` 直接 `PcmProcess` 流式（`yt-dlp -o -` → `pipe:0`），即点即播、缓冲 ~1MB、放完即弃、不占缓存。时长记进 `g_dur`（`note_duration`/`yt_note_duration`），缓存/预载据此跳过：`yt_prefetch`、`yt_preload`、`next_preload`、`cacher` 都过滤长内容。覆盖：B站 `allow_long` 电台、YouTube/网易云等非 B站长内容、工具里 `radio.songs` 手动加的长曲。
- **单曲兜底**：`cacher()` 下载完成后 >200MB 删 + 跳过（防 YouTube/漏网长内容，正常已被流式拦截）。
- **`.part` 残留清理（关键修复）**：旧 `prune_cache` 只认完整音频扩展名，`.part`/`.ytdl`/`.temp` 永不清理、也不计入占用（磁盘实际超上限却不触发 LRU）。现在**先无条件删所有非正在下载的残留**，再按 LRU 压到 `youtube_cache_mb` 上限。`g_downloading` 保护正在写的。
- **播放不落盘**：未缓存的歌由 `PcmProcess::start` 流式喂 ffmpeg（`-f bestaudio/best -o -`），不写缓存——所以跳过缓存不影响播放，只省空间。
- 实测：清理前缓存 575MB（含 157MB 原声集 + 87MB `.part` 残留），清理后 34.2MB 全是 ≤6 分钟短歌。

### 9.6 复合电台（radios.json v2 + 外部工具）

- **模型（v2）**：顶层 `station` = 电台名（wheel 单格），`radios[]` = 歌单列表。每个歌单独立
  `name`/`cover`/`shuffle`/`allow_long`/`sources[]`/`songs[]`。没有该文件时用 `youtube.txt`
  作默认歌单（`src/radios.cpp` 的 `load_radios`，含迁移；v1 无 `station` 回退 `radios[0].name`）。
- **每歌单 = 一个 `Station`**（`src/plugin.cpp` 加载循环 `g_radio_station[i]` = engine station index），
  切歌单 = `select_station`。曲库 = 该歌单所有来源合并（`RadioEngine::append_tracks`，多来源去重）。
- **wheel 单格**：只推 `station` 名（`wheel_setup_radios`），歌单不占 wheel 格。
- **切歌单**：X 键（列表打开时，`pad_combo(XINPUT_GAMEPAD_X) && session.visible`）+ 键盘 PGDN/PGUP +
  hold Menu/View（仅列表开）。`switch_playlist(dir)` → `select_station` + `apply_playlist`。
- **外部工具**：`package/radio-tool/server.js`（Deno 后端，代理 B站 API + 读/写 radios.json + 封面上传）
  + `index.html`（前端）+ `radio-tool.cmd`（双击启动，开 `127.0.0.1:8787`）。带 `cookies.txt` 的 SESSDATA。
- **生效时机**：`radios.json` 存在时改 `youtube.txt` 不热载；改 `radios.json` 需完全重启。
- **json 布尔注意**：`json_lite` 的 `n()` 只读 `Kind::Num`，布尔（`Kind::Bool`）要按 kind 判断
  （`radios.cpp` 的 `bool_of`），否则 `true` 读成 0。
- **排障经验（重要）**：所有踩过的坑与根因（X 键 preset 覆盖、wheel-tuned 拉回导致
  "UI 变歌没变"、select_station 返回 false、SDL 映射、hold 放宽误截游戏键等）见
  [CN-RADIO-PLAYLISTS.md](CN-RADIO-PLAYLISTS.md) §4——**改这个 fork 先读那节**。
