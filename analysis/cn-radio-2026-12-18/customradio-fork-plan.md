# GTA6 Custom Radio（owofile fork）改造方案：删外国源 + 只留 B站 / 网易云

> 分析对象：`D:\game\gta6-custom-radio`（owofile fork，上游 kunaiss/GTA-6-Custom-Radio-Station）
> 版本：VERSION 1.9.0 · 宿主：VISE 0.6.2（LarpCity AMD，已验证 6829/6829）· 目标游戏 build 1.0.2.1
> 日期：2026-12-17 · 状态：只读分析，未修改任何源码，未编译
>
> 图例：**【已确认】** = 源码/文件证据；**【推断】** = 由源码逻辑或公开资料合理推断，需实测验证

---

## 0. 结论速览

| 需求 | 结论 |
|---|---|
| 删 YouTube/SoundCloud | 保留 `youtube.cpp`（B站/网易云复用），只改行为：白名单、id 过滤、`yt_page_url`、文案 |
| 删 Spotify/Apple/TIDAL/Plex | **推荐最小侵入**：保留 `.cpp` 编译，运行时禁用 + 菜单字段隐藏 + 默认配置关；**备选**真删文件（改动面大、风险中） |
| 加 B站（bilibili） | **yt-dlp 原生支持**（BV/av 号、多P合集、UP主视频/音频、收藏夹、歌单、番剧、音乐区AU）。复用 `yt_start`/`yt_add`/`PcmProcess` 管线，**只需 3 处改动**：`link_url` 白名单 + `youtube_identity` canonical + `list()` id 过滤放宽 + `yt_page_url` 分类 |
| 加 网易云（music.163.com） | **yt-dlp 原生支持**（song/album/artist/playlist/toplist/MV/radio，内置 eapi 加密 + Referer 防盗链）。同样复用 yt 管线，改动与 B站一致。**防盗链 403 风险需实测**（见 §4.3） |
| 编译链路 | VS 2022 Build Tools 17.14 + CMake 3.31.6（VS 自带）+ Rust 1.98.1（msvc）+ VISE SDK 0.6.2（本机已备）。无预置构建脚本，用 README 的 `cmake -B build -A x64 -DVISE_ROOT=...` |

---

## 1. 源注册架构（引用图）

### 1.1 核心数据模型（radio_engine.hpp）

`fm::Station`（radio_engine.hpp:24-29）—— 一个"电台源"：

```cpp
struct Station {
    std::wstring name;    // 显示名
    std::string  url;     // 空 = 本地音乐
    bool youtube = false; // url 走 yt-dlp 拉流（列表来自 set_tracks）
    int  media  = 0;      // 1=Spotify 2=Apple 3=TIDAL：媒体控件 steer
};
```

播放分流（radio_engine.cpp worker，**【已确认】**）：
- `s.youtube == true` → YtTrack 列表播放（`open_youtube` / `open_plex`，radio_engine.cpp:1255-1306）
- `s.url.empty() && !s.youtube && s.media==0` → 本地文件（:1307-1323）
- `s.media != 0` → 媒体控件 steer（Spotify/Apple/TIDAL，is_spotify :154）
- 其余（`url` 非空 && !youtube）→ `open_stream(s.url)` 直连流（:1324-1326，**这是现成的"直链流"通道**，备选方案可用）

槽位：`kMaxLibraryStations=64` + `kMaxStations=67`（+3 = Spotify/Apple/TIDAL 各一槽，:91）。`library_slot_limit()`（plugin.cpp:1935-1936）扣除媒体源槽与 Local 回退槽。

### 1.2 源从哪进来 —— 引用图

每个源有"**注册点**"（构建 Station 并 push 进 `stations`）和"**入口点**"（用户配置/菜单/URL 识别）。

```
┌─────────────────────────────────────────────────────────────────────────────┐
│  plugin.cpp::plugin_load（VISE 入口，3129-3340 一带）                        │
│  - 读 radio.ini  → Config（spotify/apple/tidal 开关，208-218）                │
│  - scan_music()  → Local Music 源（3182）                                    │
│  - spotify/tidal/apple 开关 → Station{media=1/2/3}（3186-3213） ★删          │
│  - load_youtube(youtube.txt) → Station{url,youtube=true}（3221-3230） ○保留  │
│  - load_plex(plex.txt)     → Station{url="plex:name",youtube=true}（3233-3259）★删│
│  - g_engine.start(stations...) → 交给 RadioEngine worker                     │
└─────────────────────────────────────────────────────────────────────────────┘
```

各源引用分布（**【已确认】**）：

| 源 | 注册/构建 | 入口/URL识别 | 播放 | 菜单 | CMake |
|---|---|---|---|---|---|
| **YouTube** | plugin.cpp `load_youtube` 896-920；`take_added_youtube` 1999-2012；startup 3221-3230 | `menu_settings.cpp::link_url` 177-202（host 白名单）；`youtube_identity` 203-239；`menu_integration.inc::add_youtube_link_from_menu` 210-229 | radio_engine.cpp `open_youtube` 320-322 → `yt_page_url` | menu_ui.cpp:428 "Add copied YouTube / SoundCloud link"；page2 源列表 | youtube.cpp |
| **SoundCloud** | 同 YouTube（youtube.txt 里 sc 链接） | 同上；`youtube.cpp::soundcloud_entry/soundcloud_id` 333-350；`youtube.hpp::soundcloud_track` 18-23 | youtube.cpp `yt_page_url` 733（`api.soundcloud.com`） | 同上 | youtube.cpp |
| **Spotify** | plugin.cpp 3191-3197 `Station{media=1}` | `menu_catalog.inc:92-95`；`spotify.cpp::streaming_app_installed(1)` 889 | media steer：radio_engine `is_spotify`/`request_media` 47-53 | menu_ui.cpp:281-285,345-346；menu_spotify_live.inc | spotify.cpp |
| **Apple** | plugin.cpp 3199-3205 `Station{media=2}` | `menu_catalog.inc:96-99` | 同上 | menu_ui.cpp:288-292,346 | apple_music.cpp |
| **TIDAL** | plugin.cpp 3207-3213 `Station{media=3}` | `menu_catalog.inc:100-101` | 同上 | menu_ui.cpp:287,345 | spotify.cpp（tidal 逻辑在内） |
| **Plex** | plugin.cpp `take_added_plex` 2104-2108；startup 3243-3256 `Station{url="plex:name",youtube=true}` | `load_plex` 954+（plex.txt server/token）；`kDefaultPlex` 922-946 | radio_engine.cpp `open_plex` 1296-1298；youtube.cpp `plex_track` 等 767-799 | menu 无独立项（走 youtube 机制） | plex.cpp |

### 1.3 yt-dlp 管线（B站/网易云复用，**【已确认】**）

`youtube.cpp` 是唯一下载器，三个外部工具（首次下载到 `plugins\gta6-custom-radio\tools`）：
- `yt_start`（youtube.cpp:716-727）→ 后台线程 `setup()`（600-642）
- `setup()` 逐个 `list(url)`（376-415）：`yt-dlp --flat-playlist -J <url>` 解析 JSON → `YtTrack{id,title,artist,duration}`，回调 `on_list(i,tracks)`
- 游戏内加链接：`yt_add`（737+）→ 队列 → `setup` 循环里 `list(job.url)`
- `PcmProcess::start`（809-859）：`yt-dlp -q -f bestaudio/best --no-playlist -o - <input>` → 管道 → `ffmpeg -vn -f s16le -ac 2 -ar 48000 pipe:1`（48kHz stereo s16）
- 缓存：`cache\`，`yt_cached`/`yt_prefetch`/`yt_preload`；`prune_cache`（418-450）按 id 形状删文件
- `yt_page_url(id)`（731-735）：**把 YtTrack.id 还原成可下载 URL**（soundcloud→api，其余→`youtube.com/watch?v=`）—— B站/网易云必须改这里

**yt-dlp 命令**（youtube.cpp:188-192）：`yt-dlp --no-config --no-warnings --js-runtimes deno:deno.exe --ffmpeg-location tools <args>`，**无 `--cookies`**（默认不登录）。

---

## 2. 删外国源：具体改动点清单

### 2.1 决策：最小侵入（推荐） vs 真删

**推荐：最小侵入 —— 保留全部 `.cpp` 编译，只"关掉"注册 + 隐藏菜单 + 改白名单。**
- 理由：① 不碰 `game_audio.cpp`（xapu 指纹注入）、`wheel_inject.cpp`（joaat 0xF60CF1EA）、`.lsix`、`LARP_AUDIO_ASYNC` 等核心；② 避免在 plugin.cpp（177KB）/menu_ui.cpp 里做大量条件编译；③ 后续加回 B站/网易云零阻力；④ Spotify/Apple/TIDAL/Plex 的 `is_spotify`/`open_plex` 等只在"对应 Station 存在"时才触发，禁用后自然不执行，代码留而无害。
- 代价：spotify/apple/plex 三个 .cpp 仍参与编译（多编译几个文件，不引入运行时行为）。CMake 源列表**不改**。

**备选：真删文件** —— 更彻底，但要动以下耦合点，改动面大、风险中（见 §2.4）。

### 2.2 最小侵入改动点（文件:位置 -> 改动）

#### A. 关闭媒体源注册（plugin.cpp）
| 位置 | 改动 |
|---|---|
| plugin.cpp:208-218 `Config` | 默认值 `spotify=false`、`tidal=false`、`apple_music=false`（原来 true/true/false→true） |
| plugin.cpp:492-521 `kDefaultIni` | `spotify=0`、`tidal=0`、`apple_music=0`（原 1/1/0） |
| plugin.cpp:3186 `spotify_on` | 强制 `const bool spotify_on = false;`（或 `g_cfg.spotify && false`） |
| plugin.cpp:3187 `tidal_on` | 同上 `false` |
| plugin.cpp:3199 `g_cfg.apple_music` | 强制不构建 Apple 源（`if (false && g_cfg.apple_music)`） |
| plugin.cpp:3190-3213 | 三个源构建块保持不动（条件为 false 即跳过），**或**用 `#if 0` 包住 —— 推荐只改条件，避免大块注释 |

> 注：改默认值不足以覆盖用户已有 `radio.ini`（可能存了 `spotify=1`），所以**必须强制条件**。最稳：`spotify_on = false` 等三处直接写死。

#### B. 隐藏菜单字段（menu_catalog.inc）
| 位置 | 改动 |
|---|---|
| menu_catalog.inc:92-95 | 删除 `spotify`/`spotify_player`/`spotify_launch`/`spotify_boost` 4 条 |
| menu_catalog.inc:96-99 | 删除 `apple_music`/`apple_music_player`/`apple_music_launch`/`apple_music_boost` 4 条 |
| menu_catalog.inc:100-101 | 删除 `tidal`/`tidal_launch` 2 条 |

> 删除字段后，menu_ui.cpp 的 `show_field`（281-292）引用的 `get("spotify")` 等仍能读 radio.ini（字段不在目录只是不显示），`get` 返回默认 "1"，但注册已强制 false，不会出现。**无需改 menu_ui.cpp**。

#### C. 关闭 Plex（plugin.cpp + menu）
| 位置 | 改动 |
|---|---|
| plugin.cpp:3234 `PlexSetup plex = load_plex(...)` | 强制 `PlexSetup plex{};`（不读 plex.txt，`plex.on()` 恒 false → 不注册） |
| plugin.cpp:3339-3340 `plex_start` | 包在 `if (plex.on())` 或条件里（`plex.on()` 已 false，自然不跑，可不动） |
| plugin.cpp:3401 `plex_stop` | 保留（stop 无副作用） |

#### D. URL 白名单：去掉 YouTube/SoundCloud（menu_settings.cpp）
| 位置 | 改动 |
|---|---|
| menu_settings.cpp:194-196 host 列表 | 删除 `youtube.com|www.youtube.com|music.youtube.com|m.youtube.com|youtu.be|www.youtu.be|` 与 `soundcloud.com|www.soundcloud.com|m.soundcloud.com|on.soundcloud.com`（阶段1留空；阶段2/3加 bilibili/163） |
| menu_settings.cpp:224-230 SoundCloud canonical | 删除 `if (host.ends_with("soundcloud.com")) {...}` 分支 |
| menu_settings.cpp:231-238 YouTube canonical | 删除 `youtube_identity` 里 YouTube 部分（阶段1），或整体重写（阶段2/3 加 B站/网易云） |
| menu_ui.cpp:428 | 文案 "Add copied YouTube / SoundCloud link" → "Add copied link" |
| menu_integration.inc:213 | "Copy a YouTube, YouTube Music or SoundCloud link first." → "Copy a bilibili or NetEase link first." |
| menu_ui.cpp:953,982,993 `youtube_access` | 提示文案改（"YouTube" → "bilibili / NetEase"） |
| plugin.cpp:878-889 `kDefaultYoutube` | 头部注释与示例改成 B站/网易云 |

> 阶段1 白名单删掉 YouTube/SoundCloud 后 `link_url` 会拒绝所有链接（空白名单）—— 此时 `load_youtube` 恒空、菜单加不了链接，属**预期**（"只删源"阶段无任何在线源）。**阶段2 必须马上加 bilibili/163**，否则电台只剩 Local。

#### E. yt-dlp 管线内的外国源残留（youtube.cpp）—— 保留，勿删
| 位置 | 说明 |
|---|---|
| youtube.cpp:333-350 `soundcloud_entry/soundcloud_id` | 死代码（白名单已拦），可留可删，**推荐留**（后续不回溯，删了要改 track_from:355 引用） |
| youtube.cpp:393-405 SoundCloud 分支 | 死代码，留 |
| youtube.cpp:507,687,767-799 `plex_track` 等 | 死代码（Plex 已禁用），留 |
| youtube.cpp:731-735 `yt_page_url` | **阶段2/3 必须重写**（见 §3/§4），阶段1 可暂留 |
| youtube.hpp:18-23 `soundcloud_track` | 留 |

### 2.3 推荐实施（最小侵入）小结

改 5 个文件：`plugin.cpp`、`menu_catalog.inc`、`menu_settings.cpp`、`menu_ui.cpp`、`menu_integration.inc`。**不改** `CMakeLists.txt`、`game_audio.cpp`、`wheel_inject.cpp`、`radio_engine.cpp`、`youtube.cpp`（阶段1）。

### 2.4 备选：真删文件（可选，评估后）

若坚持真删，需处理以下耦合（**【已确认】**，改动面较大）：

- **CMakeLists.txt:49**：从 `gta6-custom-radio` 源列表删除 `spotify_capture.cpp`、`spotify.cpp`、`apple_music.cpp`、`apple_uia.cpp`、`plex.cpp`（**保留** `youtube.cpp`）。
- **plugin.cpp** 引用（条件编译 `#if 0` 或删）：
  - `#include "spotify_capture.hpp"`（:39）、`#include "spotify.hpp"`（:42）、`#include "plex.hpp"`（含 load_plex/kDefaultPlex）
  - Config 字段 208-218、kDefaultIni 492-521、load_config 733-750
  - `spotify_repeat`（1610-1611）、`library_slot_limit` 1931-1936（g_spotify/apple/tidal_station）
  - 注册 3186-3213、`source_ids` 3292-3296、`spotify_set_available/start/spotcap` 3322-3330、`plex_start` 3339-3340、`plex_stop` 3401、`spotify_stop` 3414
- **menu_spotify_live.inc**（整个文件）：被 plugin.cpp:2130 include，真删则删该 include 和全部内容；引用 `g_cfg.spotify_player` 等。
- **menu_integration.inc**：`:78-80` spotcap boost、`:285-286` `spotify_capture_failed/apple_capture_failed`。
- **menu_ui.cpp**：`:77,106` 字段过滤、`:281-292` show_field、`:345-346` 捕获失败标记；**menu_ui.hpp**:22,250 `spotify_capture_failed/apple_capture_failed/opened_without_*`。
- **radio_engine.cpp**：`:13` include spotify_capture、`:47-53` request_media、`:86` media_source、`:154` is_spotify、`:1335` no_songs 的 `s.media==0`（保留 media==0 判断即可）。
- **spotify.cpp / spotify_capture.cpp / apple_music.cpp / apple_uia.cpp / plex.cpp / 对应 .hpp**：整文件删。
- **risk**：radio_engine `is_spotify`/`request_media`/`media_source` 被 game_audio/world_mix 等外部调用（`media_source()` 在别处用）—— 真删需全面检查这些接口的使用，**推荐不做**。

> **结论：真删收益有限、风险偏高（尤其 media steer 接口散落多处），不推荐。** 最小侵入已满足"删外国源"的用户目标（用户看不到也用不了），且为 B站/网易云留了干净载体。

---

## 3. 加 B站（bilibili）

### 3.1 yt-dlp 原生支持（**【已确认】，源码证据**）

yt-dlp 有完整 bilibili extractor（`yt_dlp/extractor/bilibili.py`），支持：

| 类型 | URL 形式 | extractor |
|---|---|---|
| 单曲/合集 | `bilibili.com/video/BV…`（含 `av…`，自动转 BV）| `BiliBiliIE` |
| 多P 合集 | `video/BV…?p=N`，无 p 参数时自动成 playlist | `BiliBiliIE` |
| 番剧 | `bangumi/play/ep/ss`、`bangumi/media/md` | `BiliBiliBangumi*/Season*` |
| UP主视频 | `space.bilibili.com/<uid>/video` | `BilibiliSpaceVideoIE` |
| UP主音频(音乐区) | `space.bilibili.com/<uid>/audio` | `BilibiliSpaceAudioIE` |
| 合集/系列 | `space.bilibili.com/<uid>/lists?type=season/series` | `BilibiliCollectionListIE`/`BilibiliSeriesListIE` |
| 收藏夹 | `space.bilibili.com/<uid>/favlist?fid=`、`medialist/detail/ml` | `BilibiliFavoritesListIE` |
| 歌单/稍后再看 | `medialist/play`、`list/<id>` | `BilibiliPlaylistIE`/`BilibiliWatchlaterIE` |
| 音乐区AU单曲/专辑 | `bilibili.com/audio/au…` | `BilibiliAudioIE`/`BilibiliAudioAlbumIE` |

- **音频流**：`extract_formats` 从 `dash.audio`（含 dolby/flac）取，`vcodec:'none'` → `-f bestaudio/best` 能拿纯音频（m4a/mp3/opus）。**【已确认】**
- **防盗链**：extractor 内置 `_HEADERS={'Referer':'https://www.bilibili.com/'}` + `_DL_OPTS={'http_chunk_size':10<<20}`（分块，避开 CDN 拒 range）。**【已确认】**
- **登录/cookie**：`is_logged_in` 检查 `SESSDATA` cookie；未登录拿免费格式，**高音质/大会员专属/会员视频需登录**。**电台用途免费音频足够**（通常 192/320k）。**【已确认：需登录才高音质；推断：免费音频够用】**

### 3.2 复用 yt 管线的最小改动（**【已确认】需要的 4 处**）

现有 `yt_start`/`yt_add`/`list()`/`PcmProcess` 完全通用，**不需要新写下载器**。只需：

#### (1) `menu_settings.cpp` 白名单 + canonical（menu_settings.cpp:194-238）
- `link_url` host 白名单（:194-196）加入：`bilibili.com|www.bilibili.com|m.bilibili.com|space.bilibili.com`（网易云见 §4）
- `youtube_identity`（:203-239）加 B站 canonical：
  - `video/BV…` → `https://www.bilibili.com/video/<BV>`（保留 `?p=N` 用于分P）
  - `space.bilibili.com/<uid>/video|audio|favlist?fid=|<uid>/lists?…` → 对应规范形
  - `bangumi/…`、`medialist/…` → 原样规范
- 同时**删掉 YouTube/SoundCloud 分支**（阶段1已删，此处就是新实现）

#### (2) `youtube.cpp::list()` id 过滤放宽（youtube.cpp:393-398）
现逻辑只放行 `t.id.size()==11`（YouTube 11位）与 SoundCloud。**必须放宽**，否则 B站 BV 号（12字符）/网易云数字 id 全被过滤：

```cpp
// 原（youtube.cpp:396）
} else if (t.id.size() == 11 && t.title != "[Deleted video]" && ...) {
// 改为：接受 YouTube 11位、B站 BV 12位、网易云纯数字
} else if ((t.id.size() == 11 || is_bilibili_id(t.id) || all_digits(t.id))
           && t.title != "[Deleted video]" && t.title != "[Private video]") {
```
新增 helper：`bool is_bilibili_id(const std::string& id){ return id.size()==12 && id.rfind("BV",0)==0; }`（或放宽为 `id.rfind("BV",0)==0` 兼容前缀）。

#### (3) `youtube.cpp::yt_page_url` 按源分类（youtube.cpp:731-735）
```cpp
std::string yt_page_url(const std::string& id) {
    if (soundcloud_track(id)) return "https://api.soundcloud.com/tracks/" + id.substr(3); // 可留可删
    if (id.rfind("BV",0)==0) return "https://www.bilibili.com/video/" + id;   // B站（含 av? 若 id 是 av 数字需前缀处理）
    if (all_digits(id))   return "https://music.163.com/#/song?id=" + id;      // 网易云
    return "https://www.youtube.com/watch?v=" + id;                            // 原 YouTube（已删源，可保留）
}
```
> 注：bilibili 多P 的 `id` 可能是 `BV…_p1`（带 `_p`），此时 `yt_page_url` 需还原成 `video/BV…?p=1`；`BiliBiliIE` 单P 的 `id` 是纯 `BV…`。若 `list()` 返回 `BV…_pN`，`yt_page_url` 要处理 `_p` 后缀 → 补一个 `parse_bili_page(id)`。**【推断：需按实际返回的 id 形状适配，实测确认】**

#### (4) `youtube.cpp::prune_cache` id 识别放宽（youtube.cpp:431-435）
现只认 11 位 / `sc-`，否则 B站/网易云缓存文件永远不会被清（也不影响播放，只是缓存不回收）。加 `is_bilibili_id` / `all_digits` 到 `youtube_id` 判定。

> **可选优化**：`single_video_id`（youtube.cpp:586-598）可加 B站 BV 识别，用于"单曲立即预取"。非必须（不预取也能播，只是慢一点）。

### 3.3 B站是否需要 cookie/登录？

- **免费视频的音频流**：不需要 cookie。**【已确认】**（extractor 对未登录走 `try_look` 路径拿免费格式）
- **高音质（1080p+/高码率音频）/ 大会员专属 / 会员视频 / 收藏夹"稍后再看"**：需要 `SESSDATA` cookie。**【已确认源码：is_logged_in 判断 SESSDATA】**
- **推荐**：默认不加 cookie（免费够用）。若用户要高音质，给 `ytdlp_cmd` 加可选 `--cookies <file>`（本机浏览器导出），**列为阶段2 的"可选增强"，非必须**。

---

## 4. 加 网易云（music.163.com）

### 4.1 yt-dlp 原生支持（**【已确认】，源码证据**）

`yt_dlp/extractor/neteasemusic.py` 完整实现，支持：

| 类型 | URL 形式 | extractor |
|---|---|---|
| 单曲 | `music.163.com/#/song?id=`（含 `y.music.163.com/m/song?…`）| `NetEaseMusicIE` |
| 专辑 | `music.163.com/#/album?id=` | `NetEaseMusicAlbumIE` |
| 歌手 | `music.163.com/#/artist?id=` | `NetEaseMusicSingerIE` |
| 歌单 | `music.163.com/#/playlist?id=` | `NetEaseMusicListIE` |
| 榜单 | `music.163.com/#/discover/toplist?id=` | `NetEaseMusicListIE` |
| MV | `music.163.com/#/mv?id=` | `NetEaseMusicMvIE` |
| 电台节目/电台 | `music.163.com/#/dj\|program?id=`、`djradio?id=` | `NetEaseMusicProgramIE`/`NetEaseMusicDjRadioIE` |

- **eapi 加密**：`_create_eapi_cipher`（AES-ECB `e82ckenh8dichen8`）+ `interface3.music.163.com/eapi/…`，yt-dlp 内置实现，**无需我们写**。**【已确认】**
- **防盗链**：`_download_eapi_json` 带 `Referer: https://music.163.com` + Cookie 头。**【已确认】**
- **音质分级**：`standard(128k)/higher(192k)/exhigh(320k)/lossless(FLAC,VIP)/hires/VIP/jyeffect/jymaster(VIP)/sky`；`_extract_formats` 从 standard 起逐级试，**未登录拿 free tier（standard~exhigh），VIP 登录（MUSIC_U cookie）拿 lossless+**。**【已确认源码；推断：未登录最高 320k，需实测】**
- **歌词**：extractor 自动提取 lrc（radio 的 lyrics.cpp 可用）。**【已确认】**

### 4.2 复用 yt 管线改动（与 B站相同 4 处）

与 §3.2 完全一致，只需：
- **白名单**（menu_settings.cpp:194-196）加：`music.163.com|y.music.163.com`
- **canonical**（:203-239）加网易云：`song|album|artist|playlist|discover/toplist|mv|dj|program|djradio` → 规范形 `https://music.163.com/#/<type>?id=<id>`（用 `id` 参数稳定去重）
- **`list()` 过滤**（youtube.cpp:396）：接受纯数字 id（`all_digits`）
- **`yt_page_url`**（youtube.cpp:731-735）：`all_digits(id)` → `https://music.163.com/#/song?id=<id>`
- **`prune_cache`**（:433-435）：接受纯数字

### 4.3 防盗链 403 风险（**【推断，需实测】**）

**风险点**：`NetEaseMusicIE._extract_formats` 返回的 `format.url`（`song['url']`）**不带 `http_headers`**（源码里 formats.append 只有 url/ext/abr/filesize）。下载时 `PcmProcess` 用 `yt-dlp -o - <url>`，yt-dlp 对网易云 URL 可能不带 `Referer`。

**评估**：
- 网易云 `/song/url` 返回的 CDN 地址是**带签名的临时 URL**（`m7.music.126.net/…/xxx.mp3?params=…` 类），**此类 URL 通常自身已签名、不校 Referer** → 大概率能下。**【推断】**
- 若实测 403：给 `ytdlp_cmd` 针对网易云输入加 `--add-header "Referer:https://music.163.com"`（youtube.cpp:190 或 PcmProcess start :838 按 `input` 判断 `music.163.com`），**只对网易云 URL 加**，避免影响其他源。

**对策清单**：
1. 先实测：`yt-dlp -f bestaudio/best --no-playlist -o - "https://music.163.com/#/song?id=xxx" | ffmpeg ...` 是否出流（本机在中国，网易云可达）。
2. 403 → 加 `--add-header Referer:https://music.163.com`（按 input 条件）。
3. 仍失败 → 走备选（§4.4）。

### 4.4 备选方案（评估）

| 方案 | 工作量 | 推荐度 |
|---|---|---|
| **(b) yt-dlp generic extractor** | 小，但网易云是 SPA（`#/` hash 路由），generic 抓不到音频（拿不到 eapi 加密流）。**基本不可行** | 否 |
| **(a) 网易云开放 API（`/api/song/url` + eapi 加密）** | 大：需自己实现 eapi AES-ECB 加密 + cookie（`MUSIC_U`/`__csrf`）+ Referer + 音质协商；还要处理歌单/专辑/歌手列表。≈ 重写半个 `neteasemusic.py`（500+ 行 C++）。且要接进 `YtTrack`/`PcmProcess` 之外的新管线 | 否（除非 4.3 彻底失败） |
| **(c) 独立 provider（复用 PcmProcess，直链流）** | 中：用 `Station{url=直链, youtube=false}` 走 `open_stream`（radio_engine.cpp:1324）。但需先拿到直链（仍要 eapi/API），且丢失列表/缓存/歌词。**只是把 (a) 的流塞进现成直链通道** | 否 |
| **yt-dlp 原生 NeteaseMusic（推荐）** | **小**：与 B站相同 4 处改动 | **是** |

**结论：推荐 yt-dlp 原生 `NetEaseMusic*` extractor**，工作量与 B站相同（4 处小改），无需写 provider。防盗链风险按 §4.3 实测后处理。

### 4.5 网易云 cookie/登录

- 免费：standard~exhigh（128/192/320k）无需登录。**【已确认源码逻辑】**
- 无损 FLAC（lossless/hires/jymaster）：需 VIP，登录（`MUSIC_U` cookie）。**【已确认源码逻辑】**
- 推荐：默认不登录（320k 够电台用）。可选：`ytdlp_cmd` 加 `--cookies`（网易云 cookie 文件）。**列为阶段3 可选增强**。

---

## 5. 编译链路

### 5.1 环境（本机已核验）

| 组件 | 要求 | 本机状态 |
|---|---|---|
| Visual Studio 2022 | C++ + Windows SDK | **已装**：`D:\game\toolchain\VSBuildTools`，17.14.45（Build Tools 2022） |
| CMake | 3.24+ | **已装**：VS 自带 `D:\game\toolchain\VSBuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`（3.31.6-msvc6） |
| Rust + Cargo | stable，`x86_64-pc-windows-msvc` | **已装**：`D:\game\toolchain\cargo\bin\cargo.exe`，rustc 1.98.1-msvc（toolchains\1.98.1-x86_64-pc-windows-msvc） |
| VISE SDK | 0.6.2（ABI 1.7），`vise::sdk_cpp` target | **已备**：`D:\game\shinen-amd\downloads-vise\sdk-extracted\VISE-Offline-Luau-0.1.0-windows-x64`（zip 名 `VISE-Developer-SDK-0.6.2-windows-x64.zip`，内含 C++20 header-only SDK，`vise_game.hpp` 注明 GTA VI 1.0.2.1） |
| MinHook | 仓库自带 `third_party/minhook` | 仓库内 |
| decoders | 仓库自带 `src/decoders_impl.c`/`vorbis_impl.c` | 仓库内 |

**VISE SDK 从哪拿**：
- 本机 zip：`D:\game\shinen-amd\downloads-vise\VISE-Developer-SDK-0.6.2-windows-x64.zip`，已解压到 `sdk-extracted\VISE-Offline-Luau-0.1.0-windows-x64`。
- 注意包结构：根下有 `include/vise_game.hpp`、`lib/cmake/VISE/VISEConfig.cmake`（提供 `vise::sdk_cpp`）。**无 `sdk/include/` 前缀**，所以 `-DVISE_ROOT` 方式（检查 `${VISE_ROOT}/sdk/include/vise_game.hpp`）**不适用**，用 `-DCMAKE_PREFIX_PATH=<SDK根>` 走 `find_package(VISE CONFIG)`。
- 若走 VISE checkout：`git clone --branch v0.4.0 --depth 1 https://github.com/letilav0/VISE vise-sdk-src` 且 `-DVISE_ROOT=vise-sdk-src`（README 写法，但那是 ABI 1.1 旧版，CMakeLists 需要 `${VISE_ROOT}/sdk/include/vise_game.hpp`）。

### 5.2 完整编译步骤（**【已确认，从 README + CMakeLists 推导】**）

```bat
rem 进入项目根
cd /d D:\game\gta6-custom-radio

rem 1) 配置：用 VS 生成器 + x64，指向 VISE SDK 包（CMAKE_PREFIX_PATH 方式）
"D:\game\toolchain\VSBuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" ^
  -S . -B build -A x64 ^
  -DCMAKE_PREFIX_PATH="D:\game\shinen-amd\downloads-vise\sdk-extracted\VISE-Offline-Luau-0.1.0-windows-x64" ^
  -DCARGO_EXE="D:\game\toolchain\cargo\bin\cargo.exe"

rem 2) 构建
"D:\game\toolchain\VSBuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" --build build --config Release

rem 3) 产物
rem   build\modules\Release\gta6-custom-radio.asi
```

- 首次构建会编译 Rust `radio-native`（cargo 拉 crates，**需网络**）与 MinHook、decoders。
- `radio-native` 用 `RUSTFLAGS=-C target-feature=+crt-static`（CMakeLists:24），要求 cargo 目标 `x86_64-pc-windows-msvc` 已装（rustup target add）。
- 可选：`-DCARGO_EXE` 指定 cargo 路径（默认 `find_program(CARGO_EXE cargo REQUIRED)`，若 cargo 不在 PATH 需指定）。
- **本机注意**：cargo/rustc 不在 PATH（在 `D:\game\toolchain\cargo\bin`），cmake 也不在 PATH → **必须显式传 `-DCARGO_EXE` 或用 `D:\game\toolchain\cargo\bin` 加 PATH**。

### 5.3 是否有预置构建脚本

- **无**。`tools/` 只有数据生成器（`make_station_table.py` 等，生成 `station_table.inc`/`.lsix`，**非构建**）；`installer/Install-GTA6-Custom-Radio.cmd` 是**用户侧安装**（拷贝 .asi 到 VISE 插件目录），非编译。**【已确认】**
- 因此改动后需按 §5.2 手动配置/构建。
- **`.lsix` 匹配 1.0.2.1**：`custom-index.lsix`/`dj-index.lsix` 在 `package/plugins/gta6-custom-radio/`，由 `tools/make_song_index.py`/`make_dj_index.py` 从 `audio.rpf`+`catalog.json` 生成（需上游 research 模块，本仓库未含）。**改动 .asi 不要求重生成 .lsix**（.lsix 只描述游戏原音轨指纹，与源无关）。**【已确认】**
- 部署：把 `build\modules\Release\gta6-custom-radio.asi` 放进 VISE 的 `plugins`（或 `script-host\plugins`），配 `plugins\gta6-custom-radio\` 数据目录（music/youtube.txt/radio.ini/cache/tools）。

---

## 6. 分阶段实施步骤

> 原则：每阶段结束都**跑通编译**，避免一次改太多难定位。

### 阶段 1：删外国源 + 跑通编译（最低风险）
1. `plugin.cpp`：`Config` 默认 spotify/tidal=false、apple=false；`kDefaultIni` 三项=0；**强制** `spotify_on=false`/`tidal_on=false`/Apple 源不构建；`PlexSetup plex{};`
2. `menu_catalog.inc`：删 92-101 共 10 条字段
3. `menu_settings.cpp`：`link_url` host 白名单删 YouTube/SoundCloud；`youtube_identity` 删 YouTube/SoundCloud 分支（阶段1 白名单可为空）
4. `menu_ui.cpp`/`menu_integration.inc`：文案去 "YouTube / SoundCloud" 字样（改通用）
5. `plugin.cpp::kDefaultYoutube`：注释改（暂不放链接，或放 B站占位）
6. 编译验证：`cmake --build build --config Release` → 出 .asi
7. 部署 .asi，游戏内验证：电台只剩 Local Music，设置页无 Spotify/Apple/TIDAL/Plex 项

### 阶段 2：加 B站
1. `menu_settings.cpp`：白名单加 `bilibili.com|www.bilibili.com|m.bilibili.com|space.bilibili.com`；`youtube_identity` 加 B站 canonical
2. `youtube.cpp`：`list()` 过滤放宽（`is_bilibili_id`）；`yt_page_url` 加 B站分支；`prune_cache` 加 BV 识别
3. `plugin.cpp::kDefaultYoutube`：示例加一条 B站链接（如 `我的歌单=https://space.bilibili.com/<uid>/favlist?fid=…`）
4. 编译 + 实测：粘贴 `bilibili.com/video/BV…` → "Add copied link" → Ready → 播放音频流；实测多P/收藏夹/UP主
5. （可选增强）`ytdlp_cmd` 加 `--cookies bilibili.txt`，高音质

### 阶段 3：加 网易云
1. `menu_settings.cpp`：白名单加 `music.163.com|y.music.163.com`；`youtube_identity` 加网易云 canonical
2. `youtube.cpp`：`list()` 过滤接受纯数字；`yt_page_url` 加网易云分支；`prune_cache` 加数字识别
3. `plugin.cpp::kDefaultYoutube`：示例加一条网易云歌单（`https://music.163.com/#/playlist?id=…`）
4. 编译 + 实测单曲/歌单/专辑；**重点实测防盗链 403**（§4.3），失败则加 `--add-header Referer`
5. （可选增强）`--cookies` 拿 VIP 无损

---

## 7. 风险与回归关注点

| 风险 | 说明 | 等级 | 对策 |
|---|---|---|---|
| **game_audio 指纹注入** | `game_audio.cpp` 用 xapu.dll 覆盖注入 + `custom-index.lsix` 指纹；本方案**不动** `game_audio.cpp`/`.lsix`/`game_audio_install` | 极低 | 阶段1 回归验证：进车听 Custom，声音走游戏音箱（`game_sound=1`）正常 |
| **wheel_inject** | `wheel_inject.cpp` joaat `VIP_RADIO_CUSTOM=0xF60CF1EA`；本方案不动 | 极低 | 轮盘出现 Custom 源、切源正常 |
| **菜单** | 删 menu_catalog.inc 字段可能让 `menu_ui.cpp::show_field` 的 `get("spotify")` 读到默认 "1"（字段不存在）；但注册已强制 false，不会出现源 | 低 | 阶段1 验证设置页无媒体源项、无崩溃；`field()` 返回 null 时 `show_field` 已判空（menu_ui.cpp:280 附近） |
| **空白名单** | 阶段1 删 YouTube/SoundCloud 后 `link_url` 恒拒 → `load_youtube` 空 → 电台只剩 Local；**阶段2 必须尽快加回** | 中（仅阶段1 过渡态） | 阶段1+2 合一次提交；或阶段1 白名单暂留空但文档标注 |
| **yt_page_url 错误映射** | 未改前 B站 BV/网易云 id 会被拼成 `youtube.com/watch?v=` → 下载 403/失败 | 高（若跳过阶段2/3 改动） | 必须改 `yt_page_url`（§3.2(3)） |
| **list() 过滤误杀** | 未放宽前 B站（12字符 BV）/网易云（数字）id 被 `size()==11` 过滤 → 歌单空 | 高（若跳过） | 必须放宽（§3.2(2)） |
| **网易云防盗链 403** | `format.url` 不带 http_headers，可能被 CDN 拒 | 中（需实测） | §4.3：`--add-header Referer:https://music.163.com`（按 input 条件加） |
| **bilibili 多P id 形状** | 多P `id` 可能带 `_pN` 后缀，`yt_page_url` 需还原 `?p=N` | 中（推断） | 实测多P，`yt_page_url` 解析 `_p` 后缀 |
| **缓存 id 不匹配** | `prune_cache` 不认 BV/数字 → 缓存不回收（只占盘，不影响播放） | 低 | 放宽 prune_cache |
| **cargo 不在 PATH** | 本机 cmake/cargo 均不在 PATH，`find_program(CARGO_EXE)` 可能失败 | 中（编译期） | 显式 `-DCARGO_EXE=...` 或加 PATH |
| **VISE SDK 结构** | `VISE-Offline-Luau-0.1.0-windows-x64` 无 `sdk/include/`，`-DVISE_ROOT` 方式不适用 | 中（编译期） | 用 `-DCMAKE_PREFIX_PATH=<SDK根>` 走 `find_package(VISE)` |
| **保留 media steer 死代码** | Spotify/Apple/TIDAL 禁用后 `is_spotify`/`request_media` 等仍编译但恒不触发 | 低 | 无需处理；如介意可 `#if 0`（不推荐，牵连广） |

### 核心机制保真核对（改完后自查）
- [ ] `game_audio.cpp` 未改（xapu 指纹注入、`custom-index.lsix` 路径）
- [ ] `wheel_inject.cpp` 未改（`VIP_RADIO_CUSTOM=0xF60CF1EA`）
- [ ] `station_table.inc` / `.lsix` 未改（1.0.2.1 匹配）
- [ ] `LARP_AUDIO_ASYNC` 兼容路径未动
- [ ] `radio_engine.cpp` 未改（阶段1），`is_spotify`/`media` 分支保留（禁用后不触发）
- [ ] `youtube.cpp` 仅改 3 处（list 过滤 / yt_page_url / prune_cache），`PcmProcess`/`yt_start`/`yt_add` 未动

---

## 附：关键源码位置速查

| 文件 | 关键行 |
|---|---|
| src/radio_engine.hpp | Station 24-29；kMaxStations 91；is_spotify 154；is_stream 153 |
| src/radio_engine.cpp | 分流 1255-1326；open_youtube 320-322；open_plex 1296-1298；open_stream 1325 |
| src/youtube.cpp | ytdlp_cmd 188-192；list() 376-415；过滤 393-398；prune_cache 418-450；single_video_id 586-598；setup 600-642；yt_page_url 731-735；PcmProcess::start 809-859 |
| src/youtube.hpp | soundcloud_track 18-23；yt_page_url 25；YtTrack 27-32；PcmProcess 73-93 |
| src/plugin.cpp | Config 208-218；kDefaultIni 492-521；load_config 733-750；kDefaultYoutube 878-889；load_youtube 896-920；load_plex 954+；library_slot_limit 1935-1936；注册 3186-3259；source_ids 3292-3296；spotify_start 3322-3330；plex_start 3339-3340 |
| src/menu_settings.cpp | link_url 177-202；youtube_identity 203-239；without_link 240-248 |
| src/menu_settings.hpp | link_url/youtube_identity 声明 29-31 |
| src/menu_catalog.inc | 媒体源字段 92-101 |
| src/menu_ui.cpp | groups 13；常量 37-38；"Add copied" 428；page2 835-842；show_field 281-292；youtube_access 11 |
| src/menu_ui.hpp | Actions 12-22；spotify_capture_failed 22,250 |
| src/menu_integration.inc | clipboard 150-163；add_youtube_link_from_menu 210-229；Actions 填充 285-324 |
| src/menu_spotify_live.inc | 整个文件（媒体源 live 控制） |
| CMakeLists.txt | 源列表 49；链接 53；radio-native 19-34；SDK 4-15 |
