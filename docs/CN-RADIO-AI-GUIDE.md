# 给 AI 的快速添加电台指南（CN 版）

本文是写给 **AI 助手**的操作手册：当用户说"把 X 收藏夹 / 歌单 / 某 UP 主加进电台"时，AI 照着本文就能快速完成。人工版见 [CN-RADIO-MANUAL.md](CN-RADIO-MANUAL.md)。

## 核心原则：只改一个文件

把来源加进电台 = **往 `youtube.txt` 里追加一行**。没有别的步骤，不需要改代码、不需要重编译。

> **CN 版多电台（阶段1）**：数据目录已有 `radios.json` 时，电台由它驱动（每个电台独立名字/来源），
> 此时改 `youtube.txt` 不再热载。AI 应改 `radios.json` 里对应电台的 `sources`（需**完全重启游戏**生效），
> 或直接建议用户用外部工具 `radio-tool.cmd`。格式与用法见
> [CN-RADIO-RADIOS.md](CN-RADIO-RADIOS.md)。没有 `radios.json` 时照本文走 `youtube.txt`（1-2 秒热载）。
>
> **复合电台（一个电台名 + 若干歌单）的模型与切歌单排障**（X 键、wheel-tuned 拉回、preset 覆盖等）
> 见 [CN-RADIO-PLAYLISTS.md](CN-RADIO-PLAYLISTS.md)——改这个 fork 前先读那篇。

- 文件位置（数据目录）：`<游戏目录>\bin\plugins\gta6-custom-radio\youtube.txt`
  - 本机：`D:\game\shinen-amd\bin\plugins\gta6-custom-radio\youtube.txt`
- **编码必须是 UTF-8**（无 BOM 也行），含中文来源名时尤其重要（程序按 CP_UTF8 读）。
- 格式：**一行一个来源**，`名字=链接`。`#` 开头是注释，会被忽略。
  ```
  我的B站收藏夹=https://space.bilibili.com/123456/favlist?fid=789
  夜曲歌单=https://music.163.com/#/playlist?id=12345
  ```
- **命名可选**：不加 `名字=` 时用链接自动生成的默认名。

## 支持哪些链接（一行一个）

| 想要的东西 | 链接格式 |
|---|---|
| B站收藏夹（指定某个） | `space.bilibili.com/<UID>/favlist?fid=<收藏夹ID>` |
| B站收藏夹（整个收藏夹页） | `space.bilibili.com/<UID>/favlist` |
| B站 UP 主全部投稿 | `space.bilibili.com/<UID>/video` |
| B站 UP 主音频 | `space.bilibili.com/<UID>/audio` |
| B站收藏夹列表页 | `space.bilibili.com/<UID>/lists` |
| B站单个视频 | `bilibili.com/video/BV...`（多 P 加 `?p=N`） |
| B站歌单/合集 | `bilibili.com/medialist/detail/ml...` |
| B站音频 / 番剧 | `bilibili.com/audio/au...`、`bangumi` |
| 网易云歌单 | `music.163.com/#/playlist?id=<歌单ID>` |
| 网易云专辑 / 歌手 / 电台 | `music.163.com/#/album|artist|dj?id=...` |

不同来源可**混合**（B站 + 网易云 + 本地 `music` 文件夹并存），游戏内用来源切换键切换（键盘 `Page Down`/`Page Up`，手柄在电台轮内点 Menu/View）。

## 私密收藏夹 / 无损音质

需要 `cookies.txt`（Netscape 格式）放数据目录：
- B站：`SESSDATA` cookie → 私密收藏夹 + 高音质
- 网易云：`MUSIC_U` cookie → 无损
- 没有 cookies 只播免费音质

本机已配好（B站 SESSDATA → 2027-06、网易云 MUSIC_U → 2028-01）。cookies 失效时下载/播放会失败，日志见 `radio.log` 的 `youtube:` 行。

## AI 操作步骤（新增一个来源）

1. 确认用户给的链接是上面表格里的某种（不确定就贴给我，我来归类）。
2. 读 `youtube.txt`，确认该来源不在（避免重复；同一链接计一次）。
3. **追加一行** `名字=链接`（用 `write`/`edit` 工具，整文件重写，保持 UTF-8；不要用 `Add-Content`/`Out-File -Append`，会破坏编码）。
4. 保存后**游戏内 1-2 秒自动生效**（引擎轮询 `youtube.txt`）：加的行进电台、删的行退出。不需要重启游戏。（**若数据目录已有 `radios.json`，改的是它、需完全重启**，见上方说明。）
5. 验证：看 `radio.log` 的 `youtube:` 行——应出现新来源的链接和 `N song(s)` 数量。数量为 0 或 `Failed` 说明链接无效/私密（需 cookies）。

## 注意事项

- **来源上限 64 个**。满了会提示 "No free slot"，需先移除未用来源。
- **B站只保留 6 分钟内**：超过 360 秒（原声集 / 合集 / 直播 / 长混音）自动当"非歌曲"跳过——不进播放、不下载、不占缓存。时长用 B站 view API 查，查询失败则保守保留（宁多勿漏）。某电台勾"时长豁免"（`allow_long`）则保留，并走流式播放。
- **长视频流式**：任何 >6 分钟的歌/视频不下载整段，`PcmProcess` 管道流式喂 ffmpeg（yt-dlp `-o -`），即点即播、缓冲 ~1MB、放完即弃；缓存/预载自动跳过。覆盖 `allow_long` 电台的长 B站视频、YouTube/网易云长内容、工具里单曲加的长曲。
- **只下音频**（`-f bestaudio/best`），**单曲 >200MB 兜底删除**（防漏网的长内容，正常已被流式拦截）。
- **缓存上限**：`radio.ini` 的 `youtube_cache_mb`（本机 512MB），超限自动 LRU 清理；`.part` 下载残留自动清理（正在下载的除外）。
- 只下载允许使用的音乐；尊重版权（B站/网易云条款）。
- 改 `radio.ini`（音量、电台名等）或替换 `logo.png` **需要完全重启游戏**才生效；`youtube.txt` 不用。
- 日志文件 `radio.log` 每会话覆写，含中文，看它用 `read` 工具（shell `grep` 会乱码）。
