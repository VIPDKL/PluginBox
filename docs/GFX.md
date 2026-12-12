# 绘制层（src/ui/gfx.cpp + src/ui/theme.c）

## 1. 结构

```
widget.c  (即时模式控件)
    │  逻辑像素：Rect / size / 线宽 / 圆角
    ▼
gfx.cpp   ── GDI+：抗锯齿形状（填充、描边、圆角、渐变、阴影、图标）
    │      ── GDI ：文字（ClearType）、整块清屏、最终 BitBlt
    ▼
32bpp top-down DIB Section（离屏）  ──BitBlt──▶  窗口 DC
```

- 一个 `Gfx` 实例 = 一个窗口。内部持有 HWND、离屏 DIB、内存 DC、
  绑定该 HDC 的 `Gdiplus::Graphics`、裁剪栈、字体缓存、Pen/Brush 缓存。
- DIB 用 `CreateDIBSection` 建，`biHeight` 取负值得到 top-down 行序，
  与 GDI+ 的坐标方向一致，省掉上下翻转。
- `GdiplusStartup` 全局只做一次，带引用计数：创建多少个 `Gfx` 就计多少次，
  最后一个 `gfx_destroy` 才 `GdiplusShutdown`。所有 GDI+ 对象（含缓存）
  都在 `Shutdown` 之前析构。

## 2. 坐标与 DPI

本层**不做 DPI 缩放**。`gfx_create(hwnd, w, h)` 的 `w/h` 是窗口客户区的物理像素，
其余所有接口收到的 `Rect`、字号、线宽、圆角都按逻辑像素处理，与 96dpi 一一对应。
需要 DPI 适配时由主程序在布局阶段把逻辑坐标换算成物理像素后传入，绘制层保持
"1 单位 = 1 像素"的简单语义。

文字像素高 = 传入的 `size` 四舍五入取整，交给 `CreateFontW(-px, ...)`。

## 3. 一帧的流程

1. `gfx_begin(g, bg)`：
   - 清空裁剪栈，`Graphics::ResetClip()`；
   - `RestoreDC` 回到帧基准状态（清掉上一帧残留的 GDI 裁剪与对象选择）；
   - 用 GDI `FillRect` 把整块 DIB 涂成 `bg`；
   - 把整块像素的 alpha 字节或上 `0xFF`。
     这一步不能省：GDI 写像素不写 alpha，底色如果留成 0，
     之后 GDI+ 的 `SourceOver` 会把它当透明，抗锯齿边缘会发黑、发脏。
2. 若干 `gfx_fill` / `gfx_icon` / `gfx_text` ……
3. `gfx_end(g)`：`Flush(FlushIntentionSync)` 后 `BitBlt` 整块到窗口 DC，
   `GetDC` / `ReleaseDC` 成对。

## 4. GDI 与 GDI+ 混用

两者画在同一块 DIB 上，但 GDI+ 有**延迟队列**：调用返回时图形可能还没落地。
所以**每一次 GDI 文字操作之前**都要 `Graphics->Flush(FlushIntentionSync)`，
把之前排队的形状先光栅化，否则文字会被后落地的形状盖住。

- `gfx_sync()` 就是这个 Flush，供外部显式调用；
- `gfx_text` / `gfx_text_ellipsis` / `gfx_text_wrap` 内部已经先 sync，
  调用方不必重复；
- `gfx_end` 也会 sync，保证 BitBlt 拿到的是最终画面。

## 5. 裁剪

`gfx_push_clip` 同时压两条栈：

- GDI：`SaveDC` + `IntersectClipRect`，`pop` 时 `RestoreDC`；
- GDI+：按"与父级求交"的结果做 `SetClip(..., CombineModeReplace)`，
  `pop` 时回退到上一层，栈空则 `ResetClip`。

只压 GDI+ 不够——文字走 GDI，不受 GDI+ 裁剪约束；只压 GDI 也不够——
GDI+ 的 `Graphics` 在构造时快照了 DC 裁剪，后续变化不保证跟随。
两条都做才能保证形状和文字都被裁住。

栈深上限 32。超限时压入一个 no-op 层（不改变裁剪），保证 push/pop 配平，
调用方写错层级也不会让后面所有绘制错位。

## 6. 缓存与性能

目标：1100x720 一帧 < 6ms。

- **Pen / Brush 缓存**：按 `(颜色, 线宽)` 哈希复用，各上限 128 个。
  典型的界面一帧只用到几十种颜色，命中率接近 100%，不会每帧大量 `new`。
  超过上限时先 `Flush` 再整表清空，保证不会删掉 GDI+ 队列里还引用着的对象。
- **字体缓存**：key = `字体名|像素高|字重`，上限 64。字体句柄创建很贵，
  必须复用；切换主题（`th.font` 变化）会自动落到新的 key 上。
- **圆角路径**：每次调用构造局部 `GraphicsPath`。GDI+ 的延迟队列可能持有
  路径引用，复用同一个路径对象反复 `Reset` 有踩踏风险，因此不复用；
  圆角为 0 时直接走 `FillRectangle`，连路径都不建。
- **阴影**：`gfx_shadow` 用 6~10 层同心圆角矩形叠加。每层 alpha 取
  `(1-(1-a)^(1/L))`，L 层叠加后中心收敛到目标 alpha，边缘自然衰减，
  视觉接近高斯模糊，成本只是 L 次填充（约 0.3~0.6ms）。
- **清屏的 alpha 修正**：一次整块 `|= 0xFF000000` 的线性扫描，
  1100x720 约 0.2ms，比逐像素分支便宜。

## 7. 图标

`gfx_icon` 全部矢量绘制，无位图资源。box 内居中，取
`s = min(box.w, box.h)` 作为边长单位，所有坐标按 `-0.5..0.5` 的归一化值给出：

- 线宽 `max(1.6f, s * 0.09f)`，端点圆头、连接圆角，缩到 16px 也不糊；
- 颜色只有一个，线性图标风格；
- `ICON_*` 共 33 个可绘制图标（`ICON_NONE` 与 `ICON_COUNT` 是哨兵值）。

`gfx_triangle` 的 `dir`：0 上、1 右、2 下、3 左。

## 8. 主题（theme.c）

- `Theme th` 是全局唯一实例，整表 `memcpy` 切换，不做动态分配；
- 内置两套：`THEME_MIUIX`（浅色，默认）与 `THEME_MATERIAL`（深色）；
- `theme_set_custom(dark, accent, radius, scale)` 以对应底色主题为底，
  再派生三个主色：
  - `accent` 原样；
  - `accent_hover` 每通道朝 255 提亮 8%；
  - `accent_soft` 把 `accent` 以 12% 不透明度混到 `bg` 上（结果不透明）。
  圆角按 `radius` 派生：win/card = 1.0，btn = 0.78，input = 0.66，chip = 999；
  `font_scale = scale`，`compact` 在 `scale < 1` 时置 1。

## 9. 编译

```
x86_64-w64-mingw32-g++ -std=c++17 -Wall -Wextra -O2 -c src/ui/gfx.cpp \
    -Isrc -Isrc/core -Isrc/ui -o /tmp/gfx.o
x86_64-w64-mingw32-gcc -std=c11 -Wall -Wextra -O2 -c src/ui/theme.c \
    -Isrc -Isrc/core -Isrc/ui -o /tmp/theme.o
```

链接需要 `-lgdiplus`（在 Makefile 里）。i686 同样参数编译。
