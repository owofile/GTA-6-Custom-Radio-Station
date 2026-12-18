# CN 版复合电台（1 电台 · N 歌单）——实现与排障笔记

本文写给**以后要改这个 fork 的 AI**：CN 版把"多电台"做成了**复合电台**（wheel 上一个电台名，
里面若干**歌单**可切换），本文记录数据契约、代码链路，以及**所有踩过的坑和根因**——
照着做就能一次定位，不用再花几个钟头重新摸一遍。

配套：[CN-RADIO-RADIOS.md](CN-RADIO-RADIOS.md)（radios.json 契约）·
[CN-RADIO-ARCHITECTURE.md](CN-RADIO-ARCHITECTURE.md)（模块）·
[CN-RADIO-MANUAL.md](CN-RADIO-MANUAL.md)（人工使用）。

---

## 1. 概念：复合电台

CN 版 **不是**"多电台各占一格"，而是：

```
wheel 上一个电台名（station，缺省 "bilibili"）
└─ 里面 N 个歌单（radios[]，每个有自己的 name / cover / 来源 / 歌曲）
   ├─ 歌单 0：bilibili（封面、曲库、随机、时长豁免独立）
   └─ 歌单 1：gura
```

- 用户看到的是**一个电台 + 左上角当前歌单卡片**（封面 + 歌单名）。
- 切歌单 = 切曲库（每个歌单 = 引擎的一个 station，见 §3）。
- 一个按钮循环切换（X，见 §4），**只在电台列表打开时**生效。

> 为什么不是每歌单一格？用户要求"电台名=bilibili、wheel 每电台一格、里面切换歌单"。
> 所以 wheel 只推 station 名（单格），歌单切换走按钮。

---

## 2. 数据契约（radios.json v2）

数据目录 `<游戏>\bin\plugins\gta6-custom-radio\radios.json`：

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
      "sources": [ { "name": "音乐", "url": "https://..." } ],
      "songs": [ { "id": "BV1...", "title": "歌名", "duration": 192 } ]
    }
  ]
}
```

- 顶层 `station`：**电台名**（wheel 单格显示）。缺省（v1 文件）回退 `radios[0].name` → `"bilibili"`。
- `radios[]`：**歌单列表**。每个歌单的 `id/name/cover/shuffle/allow_long/sources/songs` 语义同阶段1
  （见 [CN-RADIO-RADIOS.md](CN-RADIO-RADIOS.md)）。
- 解析：`src/radios.cpp` 的 `load_radios(..., &station_name, &err)`——**新增 `station_name` 出参**。
- 向后兼容 v1：无 `station` 时用 `radios[0].name`，仍无则 `default_name`（"bilibili"）。
- 没有 `radios.json` 时回退 `youtube.txt` 作单个默认歌单（不丢配置）。

---

## 3. 代码链路（关键）

### 3.1 加载（plugin.cpp `setup_radios` 附近，~3360-3407）

```
load_radios(dir\radios.json, dir\youtube.txt, L"bilibili", radios, &station_name, &err)
→ 遍历 radios（= 歌单），每个歌单建一个 engine Station：
   g_radio_station.push_back(idx)   // 歌单 i 的 engine station index
   g_playlist_names.push_back(r.name)
   g_playlist_covers.push_back(r.cover)
   stations.push_back(Station{name, url})   // 每个歌单一个 engine station
→ g_radio_names.push_back(station_name)     // wheel 单格：只推 station 名
→ fm::wheel_setup_radios(g_radio_names)     // 单克隆 wheel
→ 启动 apply_playlist(0)                    // 必须在 nowplaying_start 之后（见坑 12）
```

### 3.2 切歌单（plugin.cpp `switch_playlist` / `apply_playlist`，~1919-1939）

```cpp
void apply_playlist(int i) {              // 只更新 UI + 封面，不动播放
    cover = g_playlist_covers[i];
    if (g_cfg.wheel_mode) fm::custom_logo_set_playlist_icon(full);   // 封面槽 DE2B600
    fm::nowplaying_playlist(name, full);                              // 左上角歌单卡片
    logf("custom-radio: playlist %d = '%s'...");
}
void switch_playlist(int dir) {           // dir = +1 / -1，循环
    next = (cur + dir + n) % n;
    g_engine.select_station(g_radio_station[next]);   // 真正切曲库（可能返回 false）
    apply_playlist(next);                             // UI 无条件更新（不管 select 成败）
}
int current_playlist_index() {            // = current_radio_index()
    // g_radio_station[i] == engine.station_index() 的第一个 i，否则 -1
}
```

### 3.3 触发入口

| 入口 | 位置 | 条件 |
| --- | --- | --- |
| **X 键**（主方案） | plugin.cpp ~2855 | `pad_combo(XINPUT_GAMEPAD_X) && session.visible`（列表开）→ `switch_playlist(1)` |
| 键盘 PGDN / PGUP | plugin.cpp ~2357 | `(k_next\|k_prev) && custom_selected_prev && size()>1` |
| hold Menu / View | plugin.cpp ~2871 | `held_on_wheel.next/prev_source`（WheelHolds，仅列表开） |

`custom_selected_prev`（~2352）= `g_custom_live || g_custom_here ||
(g_game_sound && !in_vehicle && fm::game_audio_custom_heard(10000))`（耳机模式 10s 窗口）。

### 3.4 播放引擎

- `RadioEngine::select_station(i)`（radio_engine.cpp ~827）：检查
  `i < 0 || i >= count() || station_off(i)` → 失败返回 **false**（不改 station/gen）；
  成功置 `station_` + `station_gen_++`，worker 线程检测 gen 变化后重载曲库。
- 每个歌单一个 station（`kMaxStations` 内），切歌单 = 切 station，不是切源。

---

## 4. 踩过的坑（排障手册）

以下按"症状 → 根因 → 正确做法"记录，全部实测过。**未来改这个 fork 先看这节。**

### 坑 1：按 X 永远不切歌单（第一层）

**症状**：按 X 无反应，`radio.log` 无任何 X 相关行。
**根因**：`radio.ini` 是 `controls_preset=xbox`。preset **覆盖所有 `key_*/pad_*` 绑定**——
xbox preset（menu_settings.cpp `controls_presets()` 的 `pad` 表）**没有 `pad_wheel_source`**
（只有 `pad_wheel_hold_next/prev_source`、`pad_wheel_hold_repeat=X` 等），所以
`pad_wheel_source` 被覆盖成 **0**，`pad_combo(0)` 恒 false。
**正确做法**：CN 版 X 切歌单**直接检测 `pad_combo(XINPUT_GAMEPAD_X)`**，不依赖 `pad_wheel_source` 绑定。
**通用教训**：改任何手柄绑定前，先看 `radio.ini` 的 `controls_preset`——preset 会吞掉 INI 的绑定行。

### 坑 2：xbox preset 里 X 是"按住重复歌"，不是切源

**症状**：即使 X 绑对了，按 X 也只 repeat 不切源。
**根因**：xbox preset 的 source 键是 **hold Menu(START)/View(BACK) 4 秒**；X 是 `pad_wheel_hold_repeat`。
**正确做法**：CN 版 X 专用于切歌单（检测常量，见坑 1）；切歌单**不再依赖 preset 的 source 键语义**。

### 坑 3：SDL 手柄映射——PS ✕ 不是 X

**症状**：某键始终不触发 `pad_combo(X)`。
**根因**：`poll_pad` 的 SDL 按钮映射注释明确 **"Cross = A on both pads"**（PS 物理 ✕ = XInput **A**，
PS □ = XInput **X**）。按标 ✕ 的键落到 A 位，永远匹配不上 X。
**判别**：`radio.log` 有 `controller: no PlayStation controller found`（走 SDL3）/
`reading N controller(s)`；PS 手柄走 `ds_pad_state`（`g_pad_sony`）。
**正确做法**：确认手柄型号 + 日志 `controller:` 行，别凭键帽猜位。

### 坑 4：hold 键放宽是错误方向（已回退）

**症状**：游玩时按 Menu/View 被截获（游戏功能：地图/菜单被抢）。
**根因**：曾把 WheelHolds 的 open 参数放宽成 `wheel_buttons || custom_selected_prev`
（听歌时也轮询 hold），导致非列表状态下截获游戏键。
**正确做法**：**回退为 `wheel_holds.poll(input && wheel_buttons, ...)`**——hold 只在电台列表
（HUD 屏）打开时响应。`wheel_buttons = wheel_input_open(sample!=0, sample, now)`。

### 坑 5：切到 gura 但歌还在 bilibili（最隐蔽，播放 bug 元凶）

**症状**：`apply_playlist` 执行了（UI 变 gura、卡片/封面变 gura），但**歌还是 bilibili 的**。
**铁证（radio.log）**：
```
playlist 1 = 'gura' (cover_....png)      ← apply_playlist 跑了
station 2/2: gura (volume 50)            ← gura station 存在
wheel tuned to radio 0, engine station 0 ← engine 被拉回 station 0！
```
**根因**：plugin.cpp 的 **"wheel tuned" 同步逻辑**（~2506-2513）：游戏当前 radio hash 对应 Custom 时，
把 engine `select_station(g_radio_station[custom_ci])`。CN 版 Custom 是**一个 radio（单格）多歌单**，
wheel 永远返回 radio 0，所以每次切到 gura 后**下一 tick 就被拉回 station 0（bilibili）**。
**正确做法**：条件从 `engine.station_index() != g_radio_station[custom_ci]` 改为
**`current_playlist_index() < 0`**（engine 不在任何歌单上才拉回；已在某歌单上就留给切歌单逻辑管）。

### 坑 6：`select_station` 返回 false 时 `apply_playlist` 照跑

**症状**：UI 变、播放没变（同坑 5 的外部表现）。
**根因**：`switch_playlist` 无条件调 `apply_playlist(next)`，而 `select_station` 可能因
`station_off(i)` / `count()` 返回 false（不改 station）。
**正确做法**：再遇"UI 变歌没变"且无坑 5 日志，先查 `select_station` 返回值 / `station_off` /
`count()`；歌单 station 是否真的 add 成功（`radio_station` 是否 -1、engine `count()`）。

### 坑 7：启动 apply_playlist(0) 时序

**症状**：启动时歌单封面/卡片没就绪。
**根因**：`apply_playlist(0)` 若在 `nowplaying_start` 之前调用，封面槽/卡片未初始化。
**正确做法**：`apply_playlist(0)` 放在 `nowplaying_start` 之后（当前如此）。

### 坑 8：封面槽与克隆

- `kTemplateStationHash = 0xFD094486`（k13 Thrillbilly）→ 槽 **`0xDE2B600`**（packed 55167），
  按需加载可拦截。
- `kLogoOffset2 = 0xDE33D00`（隐藏电台）**已弃用**，别用。
- 每歌单封面经 `custom_logo_set_playlist_icon`（custom_logo.cpp ~820-838）写到 DE2B600 槽；
  歌单封面先于歌曲封面（wheel 图标 = 歌单封面）。
- 单克隆 wheel：`wheel_inject.cpp` `pick_clone_logo`（~261-279）只克隆 k13。

### 坑 9：UI 刷新时机

**症状**：切歌单后封面/卡片不实时，退出电台列表才刷新。
**根因**：多数是坑 5（engine 被拉回 → 歌曲卡片覆盖歌单卡片）。修好坑 5 后实时。
**正确做法**：优先排查坑 5；若仍不刷新，看 `nowplaying_playlist` 的卡片绘制是否被
`nowplaying` 歌曲卡覆盖（overlay 绘制顺序）。

### 坑 10：诊断日志行（radio.log）

| 行 | 含义 |
| --- | --- |
| `playlist N = 'name'` | `apply_playlist` 执行（UI 更新） |
| `station K/K: name` | 歌单 station 加载（K 共几个） |
| `wheel tuned to radio X, engine station Y` | **坑 5 的拉回铁证** |
| `custom-radio: 1 radio (N playlist(s)) on the wheel` | 加载成功，N 个歌单 |
| `game radio station HASH (wheel current=clone: X)` | 游戏 radio hash 变化 |

- **日志用 `read` 工具读**（shell `grep` 会乱码，中文）。`radio.log` 每会话覆写。
- 遗留**待清**的探测残留：`plugin.cpp` 的 `radio-dbg` / `src-dbg`（src-dbg 已删）、
  `custom_logo.cpp` 的 `g_red_picture` / `g_numbers` / `logo-probe`（刷屏，清掉）。

### 坑 11：改 .asi 必须完全重启游戏

**症状**：改了没生效。
**根因**：`.asi` 只在游戏启动时加载。
**正确做法**：**完全退出游戏**再部署；部署前检查 `larp`/`game_scarlett` 进程。

---

## 5. 构建 / 部署（本机）

```bat
rem 编译（VS2022 + CMake，仓库根）
D:\game\toolchain\VSBuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe ^
  --build D:\game\gta6-custom-radio\build --config Release --target gta6-custom-radio

rem 产物
D:\game\gta6-custom-radio\build\modules\Release\gta6-custom-radio.asi

rem 部署（先确认游戏没在跑；本机目标）
Copy-Item "D:\game\gta6-custom-radio\build\modules\Release\gta6-custom-radio.asi" `
  "D:\game\shinen-amd\bin\plugins\gta6-custom-radio.asi" -Force
```

改 `radio.ini`（`controls_preset`、音量、`station_name` 等）或换 `logo.png` 也要**完全重启**。

---

## 6. 操作（用户视角）

- 打开电台列表（平时按住 D-pad 左那样）。
- **按 X** → 切歌单（bilibili → gura → bilibili 循环）。只有列表开着时 X 才切歌单，
  平时 X 还是游戏自己的 X。
- 左上角卡片 + 电台图标实时变成当前歌单的封面和名字。
