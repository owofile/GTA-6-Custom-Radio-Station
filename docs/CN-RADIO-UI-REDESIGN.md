# CN 歌单 UI 重设计方案（设计稿，未实施）

日期：2026-12-18
状态：设计评审用。本文档不改任何 .cpp/.hpp，只描述方案与实现要点。

---

## 1. 背景与问题

CN 版一台电台、多个歌单（bilibili / gura）。当前有两个角落卡片：

| | 切歌弹窗（nowplaying） | 歌单卡（playlist card） |
|---|---|---|
| 位置 | 右上角 (win_w-w-24, 24) | 左上角 (24, 24) |
| 内容 | 当前歌封面 + 中文歌名 + 上传者 | 歌单封面 + 歌单名 |
| 生命周期 | 切歌后淡入 0.18s / 停留 3s / 淡出 0.55s | 电台轮盘打开期间常驻 |

问题：两者调用**同一个 `render_card()`**（`src/nowplaying.cpp:208`），同尺寸（460x118）、同深色底、同字体层级，肉眼上是两张一样的卡片。歌单卡没有任何"电台台标"的身份感，用户认为它和弹窗重复、没有风格。

---

## 2. 现有实现事实（读码结论）

- 卡片渲染：`nowplaying.cpp render_card(cover, title, artist)`
  - 画布 `kImgW=460, kImgH=118`；底为不透明 `RGB(18,18,24)`；
  - 封面 94x94 左侧（`kMargin=12`，双线性缩放 `composite_cover`）；
  - 标题 Microsoft YaHei SemiBold -23 白色（y 16..64），-14 灰色 `RGB(190,190,196)`（y 66..106），均 `DT_END_ELLIPSIS`；
  - 末尾把全图 alpha 强制 255（弹窗靠 `draw_image` 的整体 alpha 淡入淡出）。
- 歌单卡入口：`nowplaying_playlist(name, cover_path)`（`nowplaying.cpp:456`），plugin.cpp `apply_playlist()` 调用；worker 线程（detach）出图 → `save_png` → `playlist_N.png` 递增序号改名（VISE 按路径缓存纹理）。
- 每帧绘制：`nowplaying_playlist_draw(b, sw, sh, show)`（`nowplaying.cpp:496`），`show = OverlayState.playlist_card`（plugin.cpp:2937 = `session.visible`），在 `overlay.cpp:847` 调用。scale = `min(1, win_w/1280)`，alpha 恒 1。
- 注释 bug：`nowplaying.hpp:37` 与 `nowplaying.cpp:454` 写 "bottom-left"，实际代码画**左上角**（cpp:503 注释解释左下角被地图/导航占用）。实施时顺手改注释。

## 3. VISE 硬限制（方案必须遵守）

1. VISE 字体无 CJK 字形，中文必须 GDI 渲染进 PNG 再 `draw_image`（现有管线即是如此）。
2. `draw_image` 只接受 scripts 目录相对路径的 PNG，纹理上限 2048x2048；按路径缓存，换内容必须换文件名（`playlist_N.png` 机制已有）。
3. `UiBridge` 可用绘制原语：`draw_rect(x,y,w,h,r,g,b,a,radius)`（支持圆角）、`draw_line`、`draw_image(x,y,w,h,r,g,b,a)`（tint+整体 alpha）、`draw_text_ex` + `measure_text`、`load_font`。
4. `draw_image` 支持逐像素 alpha——证据：`overlay.cpp:915-917` 用透明背景按键贴图（`radio-menu-theme/prompts/*.png`）叠在面板上。因此圆角、外阴影可以**烘进 PNG 的 alpha 通道**，不需要 VISE 做任何额外事。
5. 无旋转变换、无 per-corner 圆角 API——所有异形都靠 PNG 烘焙；`draw_image` 每帧调用成本极低（贴图缓存）。

## 4. 设计语言（贴合 GTA6 电台风格）

直接取项目已有的"电台菜单主题"色板（`src/menu_theme.hpp`，与游戏原生电台菜单同源）：

| 角色 | 值 |
|---|---|
| 渐变紫 顶 | `#915187` |
| 渐变紫 中 | `#5F3C67` → `#503359` |
| 渐变紫 底 | `#432B4F` |
| 霓虹粉 accent | `#FD8AB4`（播放条 fill 同色） |
| 主文字 ink | `#F9F9F9` |
| 弱化文字 muted | `#C4AFC7` |
| 描边 stroke | `#24202B` |

弹窗保持现有中性深色不动（它是"通知"，要克制）；歌单卡改走**紫底 + 霓虹粉台标**方向，材质上也区分：弹窗 = 不透明实心票根，歌单卡 = 半透明玻璃铭牌（烘进 alpha，整体约 88%）。

---

## 5. 方向 A（主推）："ON AIR" 电台铭牌

一句话：左上角一块横向电台铭牌——紫色渐变半透明底板、左侧霓虹粉信号条、左缘出血的封面、"ON AIR" 眉题 + 大号歌单名，轮盘打开时带 16px 右滑淡入。

### 5.1 线框（设计像素，PNG 按 2x 绘制）

```
  画布 560 x 160（四周留透明边距给阴影：左20 上16 右20 下24）
  卡片体 520 x 120，位于画布 (20,16)

  (20,16) ┌─────────────────────────────────────────────────────┐
          ▌ ┌──────┐                                            │
          ▌ │      │   O N   A I R          ← 眉题 12px 霓虹粉  │  左角 r=8
          ▌ │ 封面 │   bilibili / 绊爱电台   ← 歌单名 30px 白   │  右角 r=22
          ▌ │ 88²  │                     ▍▍▍ ←（可选）频谱点阵 │
          ▌ └──────┘                                            │
  (140,136)└─────────────────────────────────────────────────────┘
          ↑    ↑
        粉条8px 封面紧贴粉条（出血，无缝隙）
```

### 5.2 与弹窗的差异化对照

| 维度 | 切歌弹窗（保持） | 歌单卡（新） |
|---|---|---|
| 轮廓 | 460x118 等距边距、直角贴底 | 520x120 半透明圆角牌 + 外阴影，非对称圆角（左 8 / 右 22） |
| 封面 | 四周留 12px 空隙、94px | 88px，**左缘贴死霓虹粉条出血**、右侧小圆角 |
| 底色 | 不透明 `#121218` | 渐变紫顶到底、整体 alpha 88% 玻璃感 |
| 字体 | 歌名 23 + 上传者 14（同权重层级） | 眉题 12 宽字距粉 + 歌单名 30 SemiBold 白（层级差更大） |
| 身份元素 | 无 | 左侧 8px 信号条（常驻）+ 可选 3 根跳动频谱 |
| 动效 | 淡入/停留/淡出 | 打开轮盘时 16px 右滑 + 0.2s 淡入；轮盘自身淡出时交还给 `WheelFade` |

### 5.3 参数表（设计像素；实施时全部乘 2 烘图，绘制时缩回）

| 项 | 值 |
|---|---|
| PNG 画布 | 560x160 @1x → 1120x320 @2x（< 2048 上限） |
| 透明边距 | 左 20 / 上 16 / 右 20 / 下 24（下边大是因为阴影下移 5px、模糊半径 8） |
| 卡片体 | (20,16) 起 520x120 |
| 背景渐变 | 顶 `#915187` → 40% `#503359` → 底 `#432B4F`；整层 alpha 224（88%） |
| 圆角 | 左上/左下 r=8，右上/右下 r=22，边缘 1px smoothstep 抗锯齿 |
| 描边 | inset 1px 同圆角矩形 `#FFFFFF` alpha 26 |
| 信号条 | x=20..28，全卡片高，`#FD8AB4` alpha 255，跟左圆角 |
| 封面 | 88x88 于 (28, 32)，左直角、右 r=8；1px 内描边 `#FFFFFF` alpha 31 |
| 文本区 | x 从 136 起，右缘留 24 |
| 眉题 | "ON AIR"，Segoe UI Semibold -12（回退 Microsoft YaHei UI），`#FD8AB4` alpha 235，字距 +2.5px，y 带 (卡片顶+18, +40) |
| 歌单名 | Microsoft YaHei SemiBold -30，`#FFFFFF`，`DT_END_ELLIPSIS`，y 带 (卡片顶+46, 卡片底-14) |
| 频谱（可选 v2） | 卡片右侧 3 根 4x22 圆角条，x=卡宽-40/-30/-20，`#FD8AB4` 高 60%/100%/40%，纯静态烘图；如要跳动见 7.4 |
| 阴影 | 卡片剪影垂直偏下 5px、盒模糊 8px，黑色 alpha 峰值约 88（0.35 x 255） |
| 屏幕位置 | PNG 左上画在 (24-20, 24-16) = (4, 8)，卡片体净落在 (24, 24)；scale = min(1, win_w/1280) |
| 入场 | show 上升沿记 t0：k = ease(clamp((now-t0)/200ms))，x 偏移 (1-k)*16px，alpha = k（`WheelFade::ease`，`overlay.hpp:49`，可直接复用） |

---

## 6. 方向 B（备选）："黑胶封套" 竖式台标

一句话：把歌单卡做成一张唱片封套——大封面压在封套上，粉色黑胶从右侧露出一弯，底部一条深色名条写歌单名。

```
  画布 360 x 264 @1x
  ┌ 封套底板 #14121F α0.80 r=12 ────────────┐
  │ ┌ 封面 144x144 ┐      ░░░░ ← 粉胶盘     │
  │ │ (16,16) r=10 │   ░░ 半露 r=78 圆心     │
  │ │ 1.5px 粉描边 │  ░   (236,88) 被裁切    │
  │ └──────────────┘ ░                      │
  │ ┌ 名条 328x40 α0.92 r=10 ─────────────┐ │
  │ │  gura                     ON AIR 粉  │ │
  │ └──────────────────────────────────────┘ │
  └──────────────────────────────────────────┘
```

- 名条字体：歌单名 YaHei SemiBold -24 白；右端 "ON AIR" -11 `#FD8AB4`。
- 动效同 A（淡入 + 从 0.92 缩放到 1，draw_image 改 w/h 即可）。

**作为备选的理由**：剪影变化最大（竖式方形 vs 弹窗横条），"电台=唱片"意象最强；但占位约 360x264，比 A 高一倍，左上角离轮盘中心更近、容易被游戏 HUD 干扰，且胶盘细节在 88% 半透明底上容易显脏。故不主推；如果用户想要"完全不像卡片"的台标，选 B。

---

## 7. 实现要点（评审通过后再动代码）

改动集中在 `src/nowplaying.cpp`，**签名全不变**，弹窗路径 `render_card` 一行不动。

### 7.1 新增（nowplaying.cpp 匿名 namespace 内）

```
constexpr int kPlW = 560, kPlH = 160;         // 1x 画布；烘图时 *2
constexpr int kPlBodyX = 20, kPlBodyY = 16;   // 卡片体在画布内位置
constexpr int kPlBodyW = 520, kPlBodyH = 120;
constexpr int kPlBar = 8, kPlCover = 88;      // 信号条宽 / 封面边长
constexpr int kPlTextX = 136;                 // 文本左缘（画布坐标）
```

新函数：

1. `render_playlist_card(const std::vector<uint8_t>* cover, const std::wstring& name)`
   → 返回 2x 的 BGRA 缓冲。步骤：
   1. 建 `kPlW*2 x kPlH*2` 的 32bpp top-down DIB（同 `render_card` 的 DIB 套路）；
   2. 画渐变底：逐行线性插值三色段（可直接抄 `menu_theme.hpp:stock_gradient` 的分段思路，改成纵向），颜色写入 RGB，暂不管 alpha；
   3. 画信号条、`composite_cover()` 复合封面（复用现有函数，坐标偏移改为 2x）、GDI 文本（眉题 + 歌单名）；
   4. 生成圆角 mask（下 7.2）与阴影 mask（下 7.3）；
   5. 最终逐像素：`a = max(card_alpha * corner_mask, shadow_alpha)`，其中 `card_alpha = 224 * 边缘smoothstep`，阴影为黑色、在卡片外按 shadow_alpha 混入。
2. `tracked_text(dc, x, y, text, tracking_px)`：`TextOutW` 逐字 + `GetCharWidth32` 累加实现眉题宽字距（GDI 无字距 API）。
3. `save_png`、`composite_cover`、序号改名机制直接复用。

### 7.2 圆角 mask

对画布内每个像素：求其到卡片体矩形的有向距离，用所在象限选 `r`（左上/左下 8，右上/右下 22，均 *2 换算 2x），`alpha = smoothstep(0.5, -0.5, dist)`（1px 抗锯齿）。卡片内 = 1，外 = 0，边缘渐变。

### 7.3 阴影 mask

卡片剪影（不透明、下移 5px）做 3 次一维盒模糊（半径 8，横/纵/横，整画布 1120x320 一次 < 5ms，worker 线程无所谓），`shadow_alpha = 88 * blurred`。与圆角 mask 合成 `max`，得到"玻璃牌 + 投影"一体的 alpha。

### 7.4 改动点清单

| 文件:位置 | 改动 |
|---|---|
| nowplaying.cpp `nowplaying_playlist()` (456) | worker 内 `render_card(...)` → `render_playlist_card(...)`；`save_png` 尺寸传 `kPlW*2, kPlH*2` |
| nowplaying.cpp `nowplaying_playlist_draw()` (496) | 尺寸改 `kPlW, kPlH`；落点 (4,8)*scale；加 show 上升沿的 200ms 淡入+右滑（static 记 t0 与上一帧 show 即可，无需新状态字段） |
| nowplaying.cpp `render_playlist_card()` 等新函数 | 见 7.1-7.3 |
| nowplaying.hpp / overlay.cpp / plugin.cpp / radio_hud.hpp | **不改**（`OverlayState.playlist_card` 通道已够用） |
| 注释修正 | nowplaying.hpp:37 与 nowplaying.cpp:454 的 "bottom-left" 改为 "top-left" |

不动的东西：`render_card`（弹窗）、`nowplaying_draw`（弹窗）、`apply_playlist` 调用序列、`playlist_N.png` 序号机制、封面解码链路（WIC→256 RGBA）。

### 7.5 可选扩展（默认不做）

- **歌单序号**：`nowplaying_playlist(name, cover, index, total)` 追加参数，名条右下角画 "2/5"。需要动签名与 plugin.cpp 一处调用，评审时单独确认。
- **跳动的频谱条**：`draw_image` 不能动纹理内容，"动"只有两条路：(a) worker 按节拍（如 4Hz）重烘 `playlist_N.png`——每 250ms 一次整卡重烘，成本可接受但会持续产生文件；(b) 放弃烘图、用 `draw_rect` 每帧画 3 根高度按正弦变化的条叠在 PNG 右侧——不动封面文本，推荐 (b)，实现约 10 行。v1 建议先上静态频谱（方向 A 图里的 3 根条直接烘死），确认要动再做 (b)。

---

## 8. 边界情况与风险

| 情况 | 处理 |
|---|---|
| 歌单名超长 | `DT_END_ELLIPSIS`，可用文本宽约 400px @1x，中文约 13 字 |
| 封面缺失/解码失败 | 现逻辑不动：回落 `g_default`（default_cover.png） |
| 窗口 < 1280 宽 | scale = min(1, win_w/1280)，与弹窗同步缩小 |
| 4K 下卡片偏小 | 现 scale 上限为 1，卡片保持 520px；如需放大只改 scale 表达式（如 `clamp(win_w/1920, 0.62, 1.15)`），列为实施时确认项 |
| `draw_image` 万一不认逐像素 alpha（预期不会，透明贴图已在用） | 降级：去掉透明边距与半透明底，卡片烘成不透明直角版（色彩方案不变） |
| VISE 纹理缓存 | 序号改名机制已解决；换歌单立即出新文件 |

## 9. 验收清单（实施后自查）

1. 开轮盘：左上出现紫底铭牌，bilibili 与 gura 两歌单各自封面正确；关轮盘即消失。
2. X / Menu / View 切歌单：铭牌在 1 秒内换新（worker 出图），日志有 `playlist card '<名>' ready`。
3. 弹窗（右上）外观与之前逐像素一致，未受牵连。
4. 长歌单名末尾省略号正确；无封面歌单用默认 logo。
5. 1920x1080 与 2560x1440 各截一帧，圆角与阴影边缘无白边、无锯齿。
