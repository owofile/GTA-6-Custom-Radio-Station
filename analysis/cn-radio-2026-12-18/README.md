# 2026-12-18 CN 电台开发复盘分析件

## 背景

本轮开发（git 分支 `cn`）：复合电台（顶层 `station` + 可切换歌单 `radios[]`）、
弹窗封面偏色修复（BUG A）、radio-tool UI 重设计。本目录保存关键验证产物与复盘：

- [UI-PLAYLIST-CARD-FIX.md](UI-PLAYLIST-CARD-FIX.md) —— 歌单卡重设计（方向 A→C）复盘，
  含"渐变背景五颜六色撕裂线"根因（unsigned 减法下溢）与修复、方向演进决策、实现要点、经验教训。
- [customradio-fork-plan.md](customradio-fork-plan.md) —— fork 改造方案。
- [radios_test_main.cpp](radios_test_main.cpp) + [radios_run.log](radios_run.log) —— 复合电台回归夹具与运行日志。

## covercheck.ps1 —— BUG A 根因复现器

- 来源：开发会话中为定位"弹窗封面颜色不对"编写的像素级验证脚本。
- 价值：按插件 cover -> 256 -> 93 两级双线性 + alpha 合成路径逐像素重算，
  与游戏实际生成的卡片 PNG 比对；R/B 交换假设 MAD=0（逐字节吻合），
  正确合成假设 MAD 显著非零，证明 bug 是 RGBA 源数据被直写进 BGRA DIB。
  根因与修复见 `src/nowplaying.cpp` 的 `composite_cover()`。
- 用法（路径可传参，默认指向本机 shinen-amd 数据目录）：
  `powershell -File covercheck.ps1 [cover] [card]`
  示例：`powershell -File covercheck.ps1 <游戏>\bin\plugins\gta6-custom-radio\default_cover.png <游戏>\bin\scripts\playlist_7.png`
  对修复后的构建，两个 MAD 应对调（bug 版显著非零、correct 版归零）。

## radios-v1.schema.example.json / radios-v2.example.json

- 来源：v1 取自开发前真实 radios.json 快照（已脱敏：收藏夹 id 与 BV 曲目替换为占位符）；
  v2 按当前 `package/radio-tool/server.js` 的 v2 读写逻辑构造的合成夹具。
- 价值：展示 v1（顶层无 `station`，回退取首个歌单名）与 v2（顶层 `station` = wheel 槽位名）
  的 schema 差异，作为迁移说明附件或回归夹具。数据契约详见 `docs/CN-RADIO-RADIOS.md`。

## 已清理的临时物（不保留原因）

- `index.html.orig` / `server.js.orig`：`57a6ca2 -> ac33ebc` 之间的 WIP 快照，
  git 历史已含设计演进两端，中间态无复现价值，删除。
- `radio-sandbox\`（测试沙箱副本）与 `ff-verify\`（一次性 Firefox 临时 profile）：
  含完整 B 站登录态（cookies.txt 的 SESSDATA/bili_jct/DedeUserID）与浏览历史/登录库，
  纯隐私垃圾，删除。
- `radio-sandbox\logo.png` / `cover_*.png`：与真实数据目录字节一致的拷贝（真实副本在用），删除。
- `radios.json.snapshot` 原件：含真实收藏夹 id 与曲目，删除（脱敏版见上方 v1 schema 样例）。

## 缓存机制审计（2026-12-18 后台 agent 只读分析）

- 音频缓存（yt-dlp 歌曲）：上限 LRU 淘汰、半成品清理、长音频流式不落盘、无重复下载、
  radio.log 双文件轮转、radio.ini 原子保存 —— 全部正常。**无"越堆越大"风险**（512MB 硬上限）。
- 确认堆积 bug **P1**：`scripts\now_playing_N.png` / `playlist_N.png` 跨会话残留。序列号每会话
  归零、只删 seq-2，旧会话高编号文件成永久孤儿（实测残留 43/44、62/63 两组 + 旧版固定名
  now_playing.png）。
  **修复**：`src/nowplaying.cpp` `nowplaying_start()` 新增 `sweep_stale_snaps()`，启动时清扫
  `now_playing_<数字>.png` / `playlist_<数字>.png` / 旧版 `now_playing.png`。游戏刚重启、VISE
  纹理缓存为空，零副作用。已部署 asi sha `B6DF07C4`。
- 确认堆积 bug **P3**：cache 会话启动不主动 prune，崩溃遗留 `.part/.ytdl/.temp` 要等本会话
  第一次成功下载才清。**修复**：`src/youtube.cpp` `yt_start()` 启动后设 `g_prune=true` 唤醒 cacher。
- 确认泄漏 bug **P2**（radio-tool）：上传封面写 `cover_<timestamp>.<ext>` 新文件，替换旧封面/
  删歌单均不删旧文件，无上限堆积（每个 1-3MB）。
  **修复**：`package/radio-tool/server.js` `/api/radios` POST 保存后扫描数据目录 `cover_*`、删除
  未被 radios.json 引用的。上传封面是替换语义，保存时旧封面自然未被引用；**不在** `/api/cover`
  加 prev 删除是避免"上传未保存即刷新 → 旧封面破图"的回归。
- 知悉项（未改，记录留档）：
  - cache 里 13 个 `BV*.jpg`（1.8MB，12/17 产生）是开发实验遗留，prune 只认音频/`.part` 扩展名，
    永不回收，静态不增长。可人工删，未删（涉及运行数据目录，需用户确认）。
  - `scripts\radio-now-probe.txt`（15B）是开发调试探针，代码不产生。可人工删，未删。
  - `loudness.txt` 只追加不压缩（当前 3.1KB，可忽略）；`installer` 的 `%TEMP%\GTA6-Custom-Radio-Setup\`
    WorkRoot 无清理语句（当前不存在该目录，暂无害）。
  - `touch()` 只在 preload 扫描时刷新 LRU 时间戳，常听歌可能被先淘汰（质量问题，非堆积）。
