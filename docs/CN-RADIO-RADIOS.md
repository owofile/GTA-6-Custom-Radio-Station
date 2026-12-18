# 多电台（CN 版）——外部 HTML 工具 + radios.json

本文是"快速自定义电台"功能的**已实现**说明（阶段1）。目标：**用外部 HTML 工具管理多个电台**，
每个电台独立（名字 / 封面 / 一组来源 / 播放模式 / 时长豁免），游戏 wheel 上**每电台一个条目**。

## 1. 模型：radios.json

数据目录（`<游戏>\bin\plugins\gta6-custom-radio\`）下的 `radios.json`：

```json
{
  "version": 1,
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

- `id`：稳定标识（改名不变）；`name`：wheel 显示名。
- `cover`：数据目录相对路径，该电台的封面（空 = 用全局 `logo.png`）。阶段1 存储，阶段2 生效。
- `shuffle`：该电台随机/顺序。阶段1 存储，阶段2 生效。
- `allow_long`：true = 该电台**豁免 6 分钟限制**——B站 >6 分钟的原声集/合集也进该电台曲库，
  且一律**流式播放**（不下载、不占缓存）。已生效。
- `sources[]`：来源列表（B站收藏夹 / UP主 / 歌单 / BV号、网易云歌单 / 专辑 / 歌手）。
  整来源在游戏内解析成歌曲后并入该电台曲库。
- `songs[]`：**单曲列表**（工具里逐首加的，`{id,title,duration}`，BV 号 / 歌曲 id）。
  无需 URL 解析，引擎启动时直接构建曲目并入该电台曲库。一个电台可只有 `songs`、只有 `sources`、或两者都有。

**迁移**：没有 `radios.json` 时，用现有 `youtube.txt` 作为**默认电台** `bilibili` 的来源
（自动兼容，不丢配置）。工具第一次保存时会生成 `radios.json`。

## 2. 引擎行为

- **每电台 = 一个 Station**：wheel 上每电台一个条目，显示电台名。
- **曲库 = 该电台所有来源合并**（`RadioEngine::append_tracks`，多来源去重合并，不再互相覆盖）。
- 切电台 = 切到该电台的合并曲库（随机/顺序仍由全局设置，阶段2 改每电台）。
- **长视频流式播放**：任何 >6 分钟（`kLongSongSec=360`）的歌/视频**不下载整段**，由
  `PcmProcess` 管道流式喂 ffmpeg（yt-dlp `-o -` → `pipe:0`），即点即播、缓冲 ~1MB、放完即弃，
  不占缓存、无需删除。缓存 / 预载自动跳过这些长内容（`yt_prefetch`/`yt_preload`/`next_preload`）。
- **B站 6 分钟过滤**：默认仍排除 >6 分钟的 B站视频（原声集/合集/直播/长混音），不进曲库；
  某电台勾了 `allow_long` 则**该电台保留**这些长 B站视频，并走上面的流式播放。
- **`radios.json` 存在时，运行期改 `youtube.txt` 不再热载**——按"先外部设定、再进游戏"逻辑，
  改 `radios.json` 需重启游戏才生效（`youtube.txt` 单独使用、无 `radios.json` 时仍热载）。

## 3. 外部 HTML 工具

**启动**：双击仓库根 `radio-tool.cmd` → 起本地 Deno 服务（`127.0.0.1:8787`，复用
`tools\deno.exe`）→ 自动开浏览器。纯 HTML 直连 B站会被 CORS 拦，Deno 后端代理。

- 左侧：电台列表（显示"来源数 · 歌曲数 · 播放模式"）；"+ 添加" / 删除电台；**也是拖放目标**。
- 中间：电台名、封面上传（空 = 预览全局 `logo.png`）、随机开关（阶段2生效）/ 时长豁免开关（已生效）；
  **来源区**（每个来源可"歌单"展开列歌曲、"删"）+ **歌曲区**（逐首管理，每首"删"）。
- 右侧：**曲库浏览器**——"列出我的收藏夹"直接列出**你所有 B站收藏夹的名字**（不用手输
  `media_id`），点"看歌曲"把该夹的歌列到独立列表，每首"+"加为本电台歌曲，或"整夹加为来源"；
  也可输 BV 号 / 链接"解析"成单曲加入。
- **拖放**：把右侧歌曲 / 收藏夹直接拖到左侧某个电台名上，即加入该电台（歌曲或来源）。
- 底部："保存 radios.json"（写 UTF-8 到数据目录；中文正确）。保存后需重启游戏生效。

后端 API（`package/radio-tool/server.js`）：`/api/radios`（读/写）、`/api/sources`（现有来源）、
`/api/bili/view`、`/api/bili/folders`（**列出当前用户收藏夹**，用 cookies.txt 的完整 B站 cookie）、
`/api/bili/fav`、`/api/source/songs`（来源展开成歌曲列表，B站 API 优先、yt-dlp flat 兜底）、
`/api/cover`（上传/预览封面）。带 `cookies.txt` 的 SESSDATA（私密收藏夹 / 高音质）。

## 4. 文件

- `docs/CN-RADIO-RADIOS.md`（本文）
- `package/radio-tool/server.js`（Deno 后端）、`package/radio-tool/index.html`（前端）、
  `radio-tool.cmd`（启动脚本）
- `src/radios.cpp/.hpp`（radios.json 解析 / youtube.txt 迁移）
- `src/radio_engine.hpp/.cpp`（`append_tracks` 合并曲库）
- `src/plugin.cpp`（加载 radios.json 建电台；`yt_start` 回调改 `append_tracks`）

## 5. 阶段划分

- **阶段1（本次）**：radios.json 模型 + 引擎电台分组（wheel 电台级）+ HTML 工具
  （添加/改名/删电台、输 BV / 拖来源、设名字、上传封面）+ **长视频流式播放** +
  **每电台 `allow_long` 生效**（豁免 6 分钟过滤，长 B站视频流式播）。`shuffle` / `cover`
  字段存储但不生效。
- **阶段2（后续）**：每电台 `shuffle` 生效、每电台封面作为 wheel 图标
  （`cover` 非空时用该电台封面，否则全局 logo）。

## 6. 用法示例

```bat
rem 1) 双击 radio-tool.cmd，浏览器打开 http://127.0.0.1:8787
rem 2) 添加电台 -> 输入名字 -> 右侧加 BV/链接 或 拖入现有来源 -> 保存
rem 3) 完全重启游戏，wheel 上出现新电台
```
