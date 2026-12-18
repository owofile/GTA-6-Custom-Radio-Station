# 复合电台（CN 版）——radios.json v2 + 外部 HTML 工具

本文是"复合电台"功能的**已实现**说明：CN 版把电台做成 **wheel 上一个电台名 + 里面 N 个歌单**
（每个歌单独立名字 / 封面 / 来源 / 播放模式 / 时长豁免），用外部 HTML 工具管理。
数据契约与排障经验见 [CN-RADIO-PLAYLISTS.md](CN-RADIO-PLAYLISTS.md)。

## 1. 模型：radios.json（v2）

数据目录（`<游戏>\bin\plugins\gta6-custom-radio\`）下的 `radios.json`：

```json
{
  "version": 2,
  "station": "bilibili",
  "radios": [
    {
      "id": "bilibili",
      "name": "bilibili",
      "cover": "",
      "shuffle": true,
      "allow_long": false,
      "sources": [
        { "name": "音乐", "url": "https://www.bilibili.com/medialist/detail/ml3653523891" }
      ],
      "songs": [
        { "id": "BV1oy4y1Y7Yk", "title": "赛博朋克2077主题曲 REMIX", "duration": 192 }
      ]
    }
  ]
}
```

- 顶层 **`station`**：**电台名**（wheel 单格显示，用户看到的"电台"）。缺省（v1 文件无此字段）
  回退 `radios[0].name`，再回退 `"bilibili"`。
- `radios[]`：**歌单列表**（用户切换的对象），每个歌单独立：
  - `id`：稳定标识（改名不变）。
  - `name`：歌单名（左上角卡片 + 内部标识）。
  - `cover`：数据目录相对路径，该歌单封面（空 = 用全局 `logo.png`）。
  - `shuffle`：该歌单随机/顺序（存储；生效与否见 §2）。
  - `allow_long`：true = 该歌单豁免 6 分钟限制（B站长视频也进曲库、流式播放不下载）。已生效。
  - `sources[]`：来源列表（B站收藏夹 / UP主 / 歌单 / BV号、网易云歌单 / 专辑 / 歌手）。
  - `songs[]`：单曲列表（`{id,title,duration}`，工具里逐首加，无需 URL 解析）。

**迁移**：没有 `radios.json` 时，用 `youtube.txt` 作**默认歌单** `bilibili` 的来源（自动兼容不丢配置）；
无 `station` 的 v1 文件自动回退（见上）。工具第一次保存时生成 `radios.json`。

## 2. 引擎行为

- **复合电台**：wheel 上一个电台条目（显示 `station` 名），不是每歌单一格。
- **每歌单 = 一个引擎 Station**（`g_radio_station[i]` = 歌单 i 的 station index），
  切歌单 = `g_engine.select_station`（真切曲库）。
- **曲库 = 该歌单所有来源合并**（`RadioEngine::append_tracks`，多来源去重）。
- **切歌单**：X 键（列表打开时，一个按钮循环）+ 键盘 PGDN/PGUP + hold Menu/View。
  详见 [CN-RADIO-PLAYLISTS.md](CN-RADIO-PLAYLISTS.md) §3-4。
- **长视频流式播放**：任何 >6 分钟（`kLongSongSec=360`）的歌/视频**不下载整段**，由
  `PcmProcess` 管道流式喂 ffmpeg（yt-dlp `-o -` → `pipe:0`），即点即播、缓冲 ~1MB、放完即弃。
- **B站 6 分钟过滤**：默认仍排除 >6 分钟 B站视频；歌单勾 `allow_long` 则保留并流式播。
- **`radios.json` 存在时，运行期改 `youtube.txt` 不再热载**；改 `radios.json` 需重启游戏。

## 3. 外部 HTML 工具

**启动**：双击仓库根 `radio-tool.cmd` → 起本地 Deno 服务（`127.0.0.1:8787`，复用 `tools\deno.exe`）
→ 自动开浏览器。纯 HTML 直连 B站被 CORS 拦，Deno 后端代理。

- 左侧：歌单列表（"来源数 · 歌曲数 · 播放模式"）；"+ 添加歌单" / 删除；拖放目标。
- 中间：歌单名、封面上传（空 = 预览全局 `logo.png`）、随机 / 时长豁免开关；来源区 + 歌曲区。
- 右侧：**曲库浏览器**——"列出我的收藏夹"列出你所有 B站收藏夹名，点"看歌曲"展开，每首"+"
  加为本歌单歌曲，或"整夹加为来源"；也可输 BV 号 / 链接"解析"成单曲。
- **拖放**：右侧歌曲 / 收藏夹拖到左侧歌单名上即加入。
- 底部："保存 radios.json"（UTF-8 到数据目录；中文正确）。保存后需重启游戏生效。

后端 API（`package/radio-tool/server.js`）：`/api/radios`（读/写）、`/api/sources`、
`/api/bili/view`、`/api/bili/folders`、`/api/bili/fav`、`/api/source/songs`、`/api/cover`。
带 `cookies.txt` 的 SESSDATA（私密收藏夹 / 高音质）。

## 4. 文件

- `docs/CN-RADIO-PLAYLISTS.md`（**复合电台实现 + 排障经验，AI 先读这篇**）
- `docs/CN-RADIO-RADIOS.md`（本文，数据契约）
- `package/radio-tool/server.js`（Deno 后端）、`package/radio-tool/index.html`（前端）、
  `radio-tool.cmd`（启动脚本）
- `src/radios.cpp/.hpp`（radios.json 解析，`load_radios(..., &station_name, ...)` v2 出参）
- `src/radio_engine.hpp/.cpp`（`append_tracks` 合并曲库；`select_station`）
- `src/plugin.cpp`（加载建歌单 station、`apply_playlist`/`switch_playlist`、X 键、wheel 单格）

## 5. 用法示例

```bat
rem 1) 双击 radio-tool.cmd，浏览器打开 http://127.0.0.1:8787
rem 2) 添加歌单 -> 输入名字 -> 右侧加 BV/链接 或 拖入现有来源 -> 保存
rem 3) 完全重启游戏，wheel 上出现一个电台（station 名），按 X 在歌单间切换
```
