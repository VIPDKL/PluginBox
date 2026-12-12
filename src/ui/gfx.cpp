/* 图形层实现
 *
 * 结构：一个 Gfx 实例持有一块 32bpp top-down DIB Section + 内存 DC，
 *       GDI+ 只在离屏 DC 上画抗锯齿形状，文字走 GDI（ClearType），
 *       每帧 begin 清屏 -> 画 -> end 时 BitBlt 到窗口。
 *
 * 坐标约定：w/h 是物理像素；其余所有 Rect / size / 线宽 / 圆角都是逻辑像素，
 *           本层不做 DPI 缩放（主程序统一传逻辑像素，与 96dpi 一一对应）。
 *
 * GDI / GDI+ 混用：GDI 文字前必须 Flush(FlushIntentionSync)，否则 GDI+ 的
 * 延迟队列会把形状盖到文字上面。
 */
#include "common.h"

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include "gfx.h"
#include "theme.h"

#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace gp = Gdiplus;

namespace {

const int   kMaxClipDepth = 32;
const int   kMaxCache     = 128;
const int   kMaxFonts     = 64;
const float kPi           = 3.14159265f;

struct ClipEntry {
    int       saved;   /* SaveDC 句柄；<= 0 表示该层是 no-op */
    gp::RectF eff;     /* 与父级求交后的有效裁剪矩形 */
};

}  // namespace

struct Gfx {
    HWND    hwnd;
    int     w, h;          /* 物理像素 */
    HDC     dc;            /* 内存 DC */
    HBITMAP bmp;
    HBITMAP bmp_old;
    void*   bits;          /* DIB 像素，top-down */
    int     root_saved;    /* 帧基准 DC 状态，begin 时 RestoreDC 回这里 */
    gp::Graphics* gr;

    std::vector<ClipEntry> clip;

    std::unordered_map<std::string, HFONT>        fonts;
    std::unordered_map<uint64_t, gp::Pen*>        pens;
    std::unordered_map<uint32_t, gp::SolidBrush*> brushes;

    std::wstring wbuf;
};

/* ------------------------------------------------------------------ */
/* GDI+ 全局生命周期（引用计数）                                       */
/* ------------------------------------------------------------------ */

static int       g_refs  = 0;
static ULONG_PTR g_token = 0;

static bool gp_startup(void)
{
    if (g_refs > 0) {
        g_refs++;
        return true;
    }
    gp::GdiplusStartupInput in;
    ULONG_PTR tok = 0;
    if (gp::GdiplusStartup(&tok, &in, NULL) != gp::Ok) {
        return false;
    }
    g_token = tok;
    g_refs  = 1;
    return true;
}

static void gp_shutdown(void)
{
    if (g_refs <= 0) return;
    if (--g_refs == 0) {
        gp::GdiplusShutdown(g_token);
        g_token = 0;
    }
}

/* ------------------------------------------------------------------ */
/* 基础转换                                                            */
/* ------------------------------------------------------------------ */

static inline gp::Color gc(uint32_t c)
{
    return gp::Color((BYTE)((c >> 24) & 0xFFu), (BYTE)((c >> 16) & 0xFFu),
                     (BYTE)((c >> 8) & 0xFFu), (BYTE)(c & 0xFFu));
}

static inline gp::RectF rf(Rect r)
{
    return gp::RectF(r.x, r.y, r.w, r.h);
}

static void utf8_to_wide(const char* s, std::wstring& out)
{
    out.clear();
    if (!s || !*s) return;
    int len = (int)strlen(s);
    if (len <= 0) return;
    /* 容错模式：非法字节由系统替换为 U+FFFD，不抛错 */
    int n = MultiByteToWideChar(CP_UTF8, 0, s, len, NULL, 0);
    if (n <= 0) return;
    out.resize((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, s, len, &out[0], n);
}

/* ------------------------------------------------------------------ */
/* 圆角路径                                                            */
/* ------------------------------------------------------------------ */

static void path_round(gp::GraphicsPath& path, gp::RectF r, float rad)
{
    if (r.Width <= 0.0f || r.Height <= 0.0f) return;
    float lim = (r.Width < r.Height ? r.Width : r.Height) * 0.5f;
    if (rad > lim) rad = lim;
    if (rad <= 0.45f) {
        path.AddRectangle(r);
        return;
    }
    float d = rad * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void shrink_pair(float& a, float& b, float lim)
{
    float sum = a + b;
    if (sum > lim && sum > 0.0f) {
        float k = lim / sum;
        a *= k;
        b *= k;
    }
}

static void path_round4(gp::GraphicsPath& path, gp::RectF r,
                        float tl, float tr, float br, float bl)
{
    if (r.Width <= 0.0f || r.Height <= 0.0f) return;
    if (tl < 0.0f) tl = 0.0f;
    if (tr < 0.0f) tr = 0.0f;
    if (br < 0.0f) br = 0.0f;
    if (bl < 0.0f) bl = 0.0f;
    shrink_pair(tl, tr, r.Width);
    shrink_pair(bl, br, r.Width);
    shrink_pair(tl, bl, r.Height);
    shrink_pair(tr, br, r.Height);

    path.AddLine(r.X + tl, r.Y, r.X + r.Width - tr, r.Y);
    if (tr > 0.05f) {
        path.AddArc(r.X + r.Width - 2.0f * tr, r.Y, 2.0f * tr, 2.0f * tr, 270.0f, 90.0f);
    }
    path.AddLine(r.X + r.Width, r.Y + tr, r.X + r.Width, r.Y + r.Height - br);
    if (br > 0.05f) {
        path.AddArc(r.X + r.Width - 2.0f * br, r.Y + r.Height - 2.0f * br,
                    2.0f * br, 2.0f * br, 0.0f, 90.0f);
    }
    path.AddLine(r.X + r.Width - br, r.Y + r.Height, r.X + bl, r.Y + r.Height);
    if (bl > 0.05f) {
        path.AddArc(r.X, r.Y + r.Height - 2.0f * bl, 2.0f * bl, 2.0f * bl, 90.0f, 90.0f);
    }
    path.AddLine(r.X, r.Y + r.Height - bl, r.X, r.Y + tl);
    if (tl > 0.05f) {
        path.AddArc(r.X, r.Y, 2.0f * tl, 2.0f * tl, 180.0f, 90.0f);
    }
    path.CloseFigure();
}

/* ------------------------------------------------------------------ */
/* 缓存：Pen / Brush / Font                                            */
/* ------------------------------------------------------------------ */

static void pen_reset(Gfx* g);
static void brush_reset(Gfx* g);
static void font_reset(Gfx* g);

static gp::Pen* pen_of(Gfx* g, uint32_t color, float width)
{
    if (width < 0.5f) width = 0.5f;
    uint32_t wq = (uint32_t)(int)(width * 16.0f + 0.5f);
    uint64_t key = ((uint64_t)color << 32) | (uint64_t)wq;
    std::unordered_map<uint64_t, gp::Pen*>::iterator it = g->pens.find(key);
    if (it != g->pens.end()) return it->second;
    if ((int)g->pens.size() >= kMaxCache) pen_reset(g);

    gp::Pen* p = new gp::Pen(gc(color), width);
    p->SetStartCap(gp::LineCapRound);
    p->SetEndCap(gp::LineCapRound);
    p->SetLineJoin(gp::LineJoinRound);
    g->pens[key] = p;
    return p;
}

static gp::SolidBrush* brush_of(Gfx* g, uint32_t color)
{
    std::unordered_map<uint32_t, gp::SolidBrush*>::iterator it = g->brushes.find(color);
    if (it != g->brushes.end()) return it->second;
    if ((int)g->brushes.size() >= kMaxCache) brush_reset(g);

    gp::SolidBrush* b = new gp::SolidBrush(gc(color));
    g->brushes[color] = b;
    return b;
}

static HFONT font_of(Gfx* g, float size, int weight)
{
    /* 逻辑像素直接取整，不做 DPI 缩放 */
    int px = (int)(size + 0.5f);
    if (px < 1)   px = 1;
    if (px > 400) px = 400;
    if (weight < 100) weight = 400;
    if (weight > 900) weight = 700;

    char key[160];
    snprintf(key, sizeof key, "%s|%d|%d", th.font, px, weight);

    std::unordered_map<std::string, HFONT>::iterator it = g->fonts.find(key);
    if (it != g->fonts.end()) return it->second;
    if ((int)g->fonts.size() >= kMaxFonts) font_reset(g);

    std::wstring face;
    utf8_to_wide(th.font, face);
    if (face.empty()) face = L"Microsoft YaHei UI";

    HFONT hf = CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                           face.c_str());
    if (!hf) hf = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    g->fonts[key] = hf;
    return hf;
}

static void pen_reset(Gfx* g)
{
    /* GDI+ 的延迟队列可能还引用着这些对象，先同步掉再删 */
    if (g->gr) g->gr->Flush(gp::FlushIntentionSync);
    for (std::unordered_map<uint64_t, gp::Pen*>::iterator it = g->pens.begin();
         it != g->pens.end(); ++it) {
        delete it->second;
    }
    g->pens.clear();
}

static void brush_reset(Gfx* g)
{
    if (g->gr) g->gr->Flush(gp::FlushIntentionSync);
    for (std::unordered_map<uint32_t, gp::SolidBrush*>::iterator it = g->brushes.begin();
         it != g->brushes.end(); ++it) {
        delete it->second;
    }
    g->brushes.clear();
}

static void font_reset(Gfx* g)
{
    if (g->dc) SelectObject(g->dc, GetStockObject(DEFAULT_GUI_FONT));
    for (std::unordered_map<std::string, HFONT>::iterator it = g->fonts.begin();
         it != g->fonts.end(); ++it) {
        DeleteObject(it->second);
    }
    g->fonts.clear();
}

/* ------------------------------------------------------------------ */
/* 离屏表面                                                            */
/* ------------------------------------------------------------------ */

static void surface_free(Gfx* g)
{
    if (g->gr) {
        g->gr->Flush(gp::FlushIntentionSync);
        delete g->gr;
        g->gr = NULL;
    }
    if (g->dc) {
        if (g->bmp_old) {
            SelectObject(g->dc, g->bmp_old);
            g->bmp_old = NULL;
        }
        DeleteDC(g->dc);
        g->dc = NULL;
    }
    if (g->bmp) {
        DeleteObject(g->bmp);
        g->bmp = NULL;
    }
    g->bits       = NULL;
    g->root_saved = 0;
}

static bool surface_make(Gfx* g)
{
    surface_free(g);

    HDC  ref   = NULL;
    bool local = false;
    if (g->hwnd) {
        ref = GetDC(g->hwnd);
    } else {
        ref   = CreateDCW(L"DISPLAY", NULL, NULL, NULL);
        local = true;
    }
    if (!ref) return false;

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof bmi);
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = g->w;
    bmi.bmiHeader.biHeight      = -g->h;      /* 负高度 = top-down */
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void*   bits = NULL;
    HBITMAP bmp  = CreateDIBSection(ref, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (local) {
        DeleteDC(ref);
    } else if (g->hwnd) {
        ReleaseDC(g->hwnd, ref);
    }
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        return false;
    }

    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) {
        DeleteObject(bmp);
        return false;
    }

    g->bmp     = bmp;
    g->bits    = bits;
    g->dc      = dc;
    g->bmp_old = (HBITMAP)SelectObject(dc, bmp);
    g->root_saved = SaveDC(dc);

    g->gr = new gp::Graphics(dc);
    if (!g->gr) {
        surface_free(g);
        return false;
    }
    g->gr->SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g->gr->SetTextRenderingHint(gp::TextRenderingHintClearTypeGridFit);
    g->gr->SetPixelOffsetMode(gp::PixelOffsetModeHighQuality);
    g->gr->SetCompositingMode(gp::CompositingModeSourceOver);
    g->gr->SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
    return true;
}

/* ------------------------------------------------------------------ */
/* 内部绘制小工具                                                      */
/* ------------------------------------------------------------------ */

static void fill_round(Gfx* g, gp::RectF r, uint32_t color, float rad)
{
    if (!g->gr || r.Width <= 0.0f || r.Height <= 0.0f) return;
    if ((color >> 24) == 0) return;
    gp::SolidBrush* b = brush_of(g, color);
    if (rad <= 0.45f) {
        g->gr->FillRectangle(b, r);
        return;
    }
    gp::GraphicsPath path;
    path_round(path, r, rad);
    if (path.GetPointCount() > 0) g->gr->FillPath(b, &path);
}

static void stroke_round(Gfx* g, gp::RectF r, uint32_t color, float rad, float width)
{
    if (!g->gr || r.Width <= 0.0f || r.Height <= 0.0f) return;
    if ((color >> 24) == 0) return;
    gp::Pen* p = pen_of(g, color, width);
    gp::GraphicsPath path;
    path_round(path, r, rad);
    if (path.GetPointCount() > 0) g->gr->DrawPath(p, &path);
}

/* ------------------------------------------------------------------ */
/* 矩形工具（头文件）                                                  */
/* ------------------------------------------------------------------ */

extern "C" {

Rect rect(float x, float y, float w, float h)
{
    Rect r;
    r.x = x; r.y = y; r.w = w; r.h = h;
    return r;
}

Rect rect_inset(Rect r, float d)
{
    r.x += d; r.y += d; r.w -= d * 2.0f; r.h -= d * 2.0f;
    return r;
}

Rect rect_inset4(Rect r, float l, float t, float rr, float b)
{
    r.x += l; r.y += t; r.w -= l + rr; r.h -= t + b;
    return r;
}

Rect rect_top(Rect r, float h)
{
    Rect o;
    o.x = r.x; o.y = r.y; o.w = r.w; o.h = h;
    return o;
}

Rect rect_shift(Rect r, float dx, float dy)
{
    r.x += dx; r.y += dy;
    return r;
}

int rect_hit(Rect r, float x, float y)
{
    return (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* 生命周期                                                            */
/* ------------------------------------------------------------------ */

Gfx* gfx_create(void* hwnd, int w, int h)
{
    if (!gp_startup()) return NULL;

    Gfx* g = new Gfx();
    g->hwnd = (HWND)hwnd;
    g->w    = w > 0 ? w : 1;
    g->h    = h > 0 ? h : 1;

    if (!surface_make(g)) {
        delete g;
        gp_shutdown();
        return NULL;
    }
    return g;
}

void gfx_destroy(Gfx* g)
{
    if (!g) return;
    g->clip.clear();
    pen_reset(g);
    brush_reset(g);
    font_reset(g);
    surface_free(g);
    delete g;
    gp_shutdown();
}

void gfx_resize(Gfx* g, int w, int h)
{
    if (!g) return;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w == g->w && h == g->h && g->dc) return;
    g->w = w;
    g->h = h;
    g->clip.clear();
    surface_make(g);
}

int gfx_width(Gfx* g)  { return g ? g->w : 0; }
int gfx_height(Gfx* g) { return g ? g->h : 0; }
void* gfx_hwnd(Gfx* g) { return g ? (void*)g->hwnd : NULL; }

/* ------------------------------------------------------------------ */
/* 帧                                                                  */
/* ------------------------------------------------------------------ */

HDC gfx_begin(Gfx* g, uint32_t clear_color)
{
    if (!g || !g->dc) return NULL;

    /* 裁剪栈与 DC 状态都回到帧基准；恢复后立刻重存，保证下一帧仍有有效基准 */
    g->clip.clear();
    if (g->gr) g->gr->ResetClip();
    if (g->root_saved > 0) RestoreDC(g->dc, g->root_saved);
    g->root_saved = SaveDC(g->dc);

    g->wbuf.clear();

    /* GDI 填充整块 DIB（不透明），GDI+ 的 SourceOver 需要确定的不透明底 */
    HBRUSH hb = CreateSolidBrush(RGB((int)((clear_color >> 16) & 0xFFu),
                                     (int)((clear_color >> 8) & 0xFFu),
                                     (int)(clear_color & 0xFFu)));
    RECT full;
    full.left   = 0;
    full.top    = 0;
    full.right  = g->w;
    full.bottom = g->h;
    FillRect(g->dc, &full, hb);
    DeleteObject(hb);

    /* GDI 写像素不写 alpha，统一刷成 FF，避免后续 GDI+ 合成出现透明底 */
    if (g->bits) {
        uint32_t* px = (uint32_t*)g->bits;
        size_t    n  = (size_t)g->w * (size_t)g->h;
        for (size_t i = 0; i < n; ++i) px[i] |= 0xFF000000u;
    }
    return g->dc;
}

void gfx_end(Gfx* g)
{
    if (!g || !g->dc) return;
    gfx_sync(g);

    /* 清空裁剪并回到帧基准，残留下沉状态不会带到下一帧 */
    g->clip.clear();
    if (g->gr) g->gr->ResetClip();
    if (g->root_saved > 0) RestoreDC(g->dc, g->root_saved);
    g->root_saved = SaveDC(g->dc);

    if (!g->hwnd) return;

    HDC dc = GetDC(g->hwnd);
    if (!dc) return;
    BitBlt(dc, 0, 0, g->w, g->h, g->dc, 0, 0, SRCCOPY);
    ReleaseDC(g->hwnd, dc);
}

void gfx_sync(Gfx* g)
{
    if (g && g->gr) g->gr->Flush(gp::FlushIntentionSync);
}

/* ------------------------------------------------------------------ */
/* 形状                                                                */
/* ------------------------------------------------------------------ */

void gfx_fill(Gfx* g, Rect r, uint32_t color, float radius)
{
    if (!g || !g->gr) return;
    fill_round(g, rf(r), color, radius);
}

void gfx_fill4(Gfx* g, Rect r, uint32_t color, float tl, float tr, float br, float bl)
{
    if (!g || !g->gr) return;
    gp::RectF rr = rf(r);
    if (rr.Width <= 0.0f || rr.Height <= 0.0f) return;
    if ((color >> 24) == 0) return;
    gp::GraphicsPath path;
    path_round4(path, rr, tl, tr, br, bl);
    if (path.GetPointCount() > 0) g->gr->FillPath(brush_of(g, color), &path);
}

void gfx_stroke(Gfx* g, Rect r, uint32_t color, float radius, float width)
{
    stroke_round(g, rf(r), color, radius, width);
}

void gfx_circle(Gfx* g, float cx, float cy, float radius, uint32_t color)
{
    if (!g || !g->gr || radius <= 0.0f) return;
    if ((color >> 24) == 0) return;
    g->gr->FillEllipse(brush_of(g, color), cx - radius, cy - radius,
                       radius * 2.0f, radius * 2.0f);
}

void gfx_ring(Gfx* g, float cx, float cy, float radius, float width, uint32_t color)
{
    if (!g || !g->gr || radius <= 0.0f) return;
    if ((color >> 24) == 0) return;
    g->gr->DrawEllipse(pen_of(g, color, width), cx - radius, cy - radius,
                       radius * 2.0f, radius * 2.0f);
}

void gfx_line(Gfx* g, float x1, float y1, float x2, float y2, uint32_t color, float width)
{
    if (!g || !g->gr) return;
    if ((color >> 24) == 0) return;
    g->gr->DrawLine(pen_of(g, color, width), x1, y1, x2, y2);
}

void gfx_arc(Gfx* g, Rect r, float start_deg, float sweep_deg, uint32_t color, float width)
{
    if (!g || !g->gr) return;
    if ((color >> 24) == 0) return;
    g->gr->DrawArc(pen_of(g, color, width), rf(r), start_deg, sweep_deg);
}

void gfx_gradient_v(Gfx* g, Rect r, uint32_t top, uint32_t bottom, float radius)
{
    if (!g || !g->gr) return;
    gp::RectF rr = rf(r);
    if (rr.Width <= 1.0f || rr.Height <= 1.0f) return;
    gp::LinearGradientBrush lg(rr, gc(top), gc(bottom), gp::LinearGradientModeVertical);
    if (radius <= 0.45f) {
        g->gr->FillRectangle(&lg, rr);
        return;
    }
    gp::GraphicsPath path;
    path_round(path, rr, radius);
    if (path.GetPointCount() > 0) g->gr->FillPath(&lg, &path);
}

void gfx_gradient_h(Gfx* g, Rect r, uint32_t left, uint32_t right, float radius)
{
    if (!g || !g->gr) return;
    gp::RectF rr = rf(r);
    if (rr.Width <= 1.0f || rr.Height <= 1.0f) return;
    gp::LinearGradientBrush lg(rr, gc(left), gc(right), gp::LinearGradientModeHorizontal);
    if (radius <= 0.45f) {
        g->gr->FillRectangle(&lg, rr);
        return;
    }
    gp::GraphicsPath path;
    path_round(path, rr, radius);
    if (path.GetPointCount() > 0) g->gr->FillPath(&lg, &path);
}

void gfx_shadow(Gfx* g, Rect r, float radius, float blur, uint32_t color)
{
    if (!g || !g->gr) return;
    if (r.w <= 0.0f || r.h <= 0.0f || blur <= 0.0f) return;
    uint32_t a = (color >> 24) & 0xFFu;
    if (a == 0) return;

    /* 层数随 blur 走，固定 6..10 层；层内 alpha 取 (1-(1-a)^(1/L))，
       叠加 L 层后在中心处收敛到目标 alpha，边缘自然衰减 */
    int layers = (int)(blur * 0.45f);
    if (layers < 6)  layers = 6;
    if (layers > 10) layers = 10;

    float a0 = (float)a / 255.0f;
    float ai = 1.0f - powf(1.0f - a0, 1.0f / (float)layers);
    uint32_t la = (uint32_t)(int)(ai * 255.0f + 0.5f);
    if (la < 1) la = 1;
    uint32_t c = (la << 24) | (color & 0x00FFFFFFu);

    for (int i = 0; i < layers; ++i) {
        /* 由外向内：最外层扩 blur，最内层正好贴住原矩形（避免边缘留淡环） */
        float k    = (float)(layers - 1 - i) / (float)(layers - 1);
        float grow = blur * k;
        gp::RectF rr(r.x - grow, r.y - grow,
                     r.w + grow * 2.0f, r.h + grow * 2.0f);
        fill_round(g, rr, c, radius + grow);
    }
}

void gfx_triangle(Gfx* g, float cx, float cy, float size, int dir, uint32_t color)
{
    if (!g || !g->gr || size <= 0.0f) return;
    if ((color >> 24) == 0) return;
    float h = size * 0.5f;
    gp::PointF p[3];
    if (dir == 0) {          /* 上 */
        p[0] = gp::PointF(cx, cy - h);
        p[1] = gp::PointF(cx + h, cy + h * 0.8f);
        p[2] = gp::PointF(cx - h, cy + h * 0.8f);
    } else if (dir == 1) {   /* 右 */
        p[0] = gp::PointF(cx + h, cy);
        p[1] = gp::PointF(cx - h * 0.8f, cy + h);
        p[2] = gp::PointF(cx - h * 0.8f, cy - h);
    } else if (dir == 2) {   /* 下 */
        p[0] = gp::PointF(cx, cy + h);
        p[1] = gp::PointF(cx - h, cy - h * 0.8f);
        p[2] = gp::PointF(cx + h, cy - h * 0.8f);
    } else {                 /* 左 */
        p[0] = gp::PointF(cx - h, cy);
        p[1] = gp::PointF(cx + h * 0.8f, cy - h);
        p[2] = gp::PointF(cx + h * 0.8f, cy + h);
    }
    g->gr->FillPolygon(brush_of(g, color), p, 3);
}

/* ------------------------------------------------------------------ */
/* 裁剪                                                                */
/* ------------------------------------------------------------------ */

void gfx_push_clip(Gfx* g, Rect r)
{
    if (!g || !g->gr || !g->dc) return;

    gp::RectF eff = rf(r);
    if (!g->clip.empty()) {
        gp::RectF parent = g->clip.back().eff;
        float l = eff.X > parent.X ? eff.X : parent.X;
        float t = eff.Y > parent.Y ? eff.Y : parent.Y;
        float rr = (eff.X + eff.Width) < (parent.X + parent.Width)
                       ? (eff.X + eff.Width) : (parent.X + parent.Width);
        float bb = (eff.Y + eff.Height) < (parent.Y + parent.Height)
                       ? (eff.Y + eff.Height) : (parent.Y + parent.Height);
        eff = gp::RectF(l, t, rr - l, bb - t);
        if (eff.Width < 0.0f) eff.Width = 0.0f;
        if (eff.Height < 0.0f) eff.Height = 0.0f;
    }

    /* 超深：压入 no-op 层，保持 push/pop 配平 */
    if ((int)g->clip.size() >= kMaxClipDepth) {
        ClipEntry e;
        e.saved = -1;
        e.eff   = g->clip.empty() ? eff : g->clip.back().eff;
        g->clip.push_back(e);
        return;
    }

    ClipEntry e;
    e.saved = SaveDC(g->dc);
    if (e.saved > 0) {
        IntersectClipRect(g->dc,
                          (int)floorf(r.x), (int)floorf(r.y),
                          (int)ceilf(r.x + r.w), (int)ceilf(r.y + r.h));
    } else {
        e.saved = -1;
    }
    e.eff = eff;
    g->gr->SetClip(eff, gp::CombineModeReplace);
    g->clip.push_back(e);
}

void gfx_pop_clip(Gfx* g)
{
    if (!g || g->clip.empty()) return;
    ClipEntry e = g->clip.back();
    g->clip.pop_back();

    if (e.saved > 0 && g->dc) RestoreDC(g->dc, e.saved);

    if (!g->gr) return;
    if (g->clip.empty()) {
        g->gr->ResetClip();
    } else {
        g->gr->SetClip(g->clip.back().eff, gp::CombineModeReplace);
    }
}

/* ------------------------------------------------------------------ */
/* 图标：全部纯矢量，坐标以 box 中心为原点、边长 s 为单位               */
/* ------------------------------------------------------------------ */

void gfx_icon(Gfx* g, int icon, Rect box, uint32_t color)
{
    if (!g || !g->gr) return;
    if (icon <= ICON_NONE || icon >= ICON_COUNT) return;
    float s = box.w < box.h ? box.w : box.h;
    if (s < 3.0f) return;

    gp::Graphics* gr = g->gr;
    float lw = s * 0.09f;
    if (lw < 1.6f) lw = 1.6f;
    gp::Pen*        p = pen_of(g, color, lw);
    gp::SolidBrush* b = brush_of(g, color);

    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;

    /* 单位坐标（-0.5..0.5）-> 像素 */
    auto X  = [cx, s](float u) { return cx + u * s; };
    auto Y  = [cy, s](float v) { return cy + v * s; };
    auto line = [&](float x1, float y1, float x2, float y2) {
        gr->DrawLine(p, X(x1), Y(y1), X(x2), Y(y2));
    };
    auto ell = [&](float u, float v, float rx, float ry) {
        gr->DrawEllipse(p, X(u - rx), Y(v - ry), rx * 2.0f * s, ry * 2.0f * s);
    };
    auto dot = [&](float u, float v, float rr) {
        gr->FillEllipse(b, X(u - rr), Y(v - rr), rr * 2.0f * s, rr * 2.0f * s);
    };
    auto arc = [&](float u, float v, float rx, float ry, float a0, float sw) {
        gr->DrawArc(p, X(u - rx), Y(v - ry), rx * 2.0f * s, ry * 2.0f * s, a0, sw);
    };
    auto poly = [&](const gp::PointF* pts, int n) { gr->DrawPolygon(p, pts, n); };
    auto fillpoly = [&](const gp::PointF* pts, int n) { gr->FillPolygon(b, pts, n); };
    auto rrect = [&](float u, float v, float ww, float hh, float rad) {
        gp::GraphicsPath path;
        path_round(path, gp::RectF(X(u), Y(v), ww * s, hh * s), rad * s);
        if (path.GetPointCount() > 0) gr->DrawPath(p, &path);
    };
    auto frrect = [&](float u, float v, float ww, float hh, float rad) {
        gp::GraphicsPath path;
        path_round(path, gp::RectF(X(u), Y(v), ww * s, hh * s), rad * s);
        if (path.GetPointCount() > 0) gr->FillPath(b, &path);
    };
    /* 圆弧 + 端点箭头，用于刷新/更新 */
    auto arc_arrow = [&](float rad_u, float a0, float sw) {
        float rr = rad_u * s;
        gr->DrawArc(p, cx - rr, cy - rr, rr * 2.0f, rr * 2.0f, a0, sw);
        float ae = (a0 + sw) * kPi / 180.0f;
        float px = cosf(ae) * rad_u;
        float py = sinf(ae) * rad_u;
        float tx = -sinf(ae);
        float ty = cosf(ae);
        float nx = cosf(ae);
        float ny = sinf(ae);
        float kw = 0.15f;
        gp::PointF tri[3];
        tri[0] = gp::PointF(X(px + tx * 0.12f), Y(py + ty * 0.12f));
        tri[1] = gp::PointF(X(px - tx * 0.10f + nx * kw), Y(py - ty * 0.10f + ny * kw));
        tri[2] = gp::PointF(X(px - tx * 0.10f - nx * kw), Y(py - ty * 0.10f - ny * kw));
        gr->FillPolygon(b, tri, 3);
    };

    switch (icon) {
    case ICON_SEARCH:
        ell(-0.07f, -0.07f, 0.25f, 0.25f);
        line(0.11f, 0.11f, 0.36f, 0.36f);
        break;

    case ICON_CART: {
        line(-0.44f, -0.34f, -0.31f, -0.34f);
        line(-0.31f, -0.34f, -0.24f, -0.16f);
        gp::PointF t[4];
        t[0] = gp::PointF(X(-0.24f), Y(-0.16f));
        t[1] = gp::PointF(X(0.34f), Y(-0.16f));
        t[2] = gp::PointF(X(0.26f), Y(0.12f));
        t[3] = gp::PointF(X(-0.16f), Y(0.12f));
        poly(t, 4);
        dot(-0.10f, 0.30f, 0.065f);
        dot(0.20f, 0.30f, 0.065f);
        break;
    }

    case ICON_DOWNLOAD:
        line(0.0f, -0.40f, 0.0f, 0.12f);
        line(-0.19f, -0.07f, 0.0f, 0.14f);
        line(0.19f, -0.07f, 0.0f, 0.14f);
        line(-0.33f, 0.34f, 0.33f, 0.34f);
        break;

    case ICON_CHECK: {
        gp::PointF ck[3];
        ck[0] = gp::PointF(X(-0.34f), Y(0.02f));
        ck[1] = gp::PointF(X(-0.10f), Y(0.27f));
        ck[2] = gp::PointF(X(0.36f), Y(-0.28f));
        gr->DrawLines(p, ck, 3);
        break;
    }

    case ICON_REFRESH:
        arc_arrow(0.34f, 40.0f, 280.0f);
        break;

    case ICON_SETTINGS:
        ell(0.0f, 0.0f, 0.16f, 0.16f);
        for (int i = 0; i < 8; ++i) {
            float a = (float)i * (kPi / 4.0f);
            line(cosf(a) * 0.24f, sinf(a) * 0.24f, cosf(a) * 0.40f, sinf(a) * 0.40f);
        }
        break;

    case ICON_FOLDER: {
        gp::PointF fd[6];
        fd[0] = gp::PointF(X(-0.42f), Y(-0.26f));
        fd[1] = gp::PointF(X(-0.10f), Y(-0.26f));
        fd[2] = gp::PointF(X(-0.02f), Y(-0.12f));
        fd[3] = gp::PointF(X(0.42f), Y(-0.12f));
        fd[4] = gp::PointF(X(0.42f), Y(0.32f));
        fd[5] = gp::PointF(X(-0.42f), Y(0.32f));
        poly(fd, 6);
        break;
    }

    case ICON_STORE: {
        gp::PointF aw[4];
        aw[0] = gp::PointF(X(-0.44f), Y(-0.34f));
        aw[1] = gp::PointF(X(0.44f), Y(-0.34f));
        aw[2] = gp::PointF(X(0.36f), Y(-0.10f));
        aw[3] = gp::PointF(X(-0.36f), Y(-0.10f));
        fillpoly(aw, 4);
        rrect(-0.34f, -0.10f, 0.68f, 0.46f, 0.05f);
        rrect(-0.10f, 0.08f, 0.20f, 0.28f, 0.03f);
        break;
    }

    case ICON_BOX:
        rrect(-0.38f, -0.16f, 0.76f, 0.52f, 0.05f);
        line(-0.38f, -0.02f, 0.38f, -0.02f);
        line(0.0f, -0.16f, 0.0f, 0.36f);
        break;

    case ICON_SERVER:
        rrect(-0.38f, -0.36f, 0.76f, 0.30f, 0.06f);
        rrect(-0.38f, 0.06f, 0.76f, 0.30f, 0.06f);
        dot(0.22f, -0.21f, 0.05f);
        dot(0.22f, 0.21f, 0.05f);
        break;

    case ICON_CLOSE:
        line(-0.32f, -0.32f, 0.32f, 0.32f);
        line(0.32f, -0.32f, -0.32f, 0.32f);
        break;

    case ICON_BACK: {
        line(0.34f, 0.0f, -0.24f, 0.0f);
        gp::PointF bk[3];
        bk[0] = gp::PointF(X(-0.02f), Y(-0.26f));
        bk[1] = gp::PointF(X(-0.28f), Y(0.0f));
        bk[2] = gp::PointF(X(-0.02f), Y(0.26f));
        gr->DrawLines(p, bk, 3);
        break;
    }

    case ICON_CHEVRON_DOWN: {
        gp::PointF cd[3];
        cd[0] = gp::PointF(X(-0.26f), Y(-0.12f));
        cd[1] = gp::PointF(X(0.0f), Y(0.15f));
        cd[2] = gp::PointF(X(0.26f), Y(-0.12f));
        gr->DrawLines(p, cd, 3);
        break;
    }

    case ICON_CHEVRON_RIGHT: {
        gp::PointF cr[3];
        cr[0] = gp::PointF(X(-0.12f), Y(-0.26f));
        cr[1] = gp::PointF(X(0.15f), Y(0.0f));
        cr[2] = gp::PointF(X(-0.12f), Y(0.26f));
        gr->DrawLines(p, cr, 3);
        break;
    }

    case ICON_PLUS:
        line(-0.32f, 0.0f, 0.32f, 0.0f);
        line(0.0f, -0.32f, 0.0f, 0.32f);
        break;

    case ICON_TRASH: {
        line(-0.40f, -0.20f, 0.40f, -0.20f);
        line(-0.14f, -0.32f, 0.14f, -0.32f);
        line(-0.14f, -0.32f, -0.14f, -0.20f);
        line(0.14f, -0.32f, 0.14f, -0.20f);
        gp::PointF tb[4];
        tb[0] = gp::PointF(X(-0.28f), Y(-0.20f));
        tb[1] = gp::PointF(X(0.28f), Y(-0.20f));
        tb[2] = gp::PointF(X(0.24f), Y(0.38f));
        tb[3] = gp::PointF(X(-0.24f), Y(0.38f));
        poly(tb, 4);
        line(-0.08f, -0.04f, -0.07f, 0.26f);
        line(0.08f, -0.04f, 0.07f, 0.26f);
        break;
    }

    case ICON_STAR: {
        gp::PointF st[10];
        for (int i = 0; i < 10; ++i) {
            float a = -kPi * 0.5f + (float)i * (kPi / 5.0f);
            float rr = (i % 2 == 0) ? 0.42f : 0.18f;
            st[i] = gp::PointF(X(cosf(a) * rr), Y(sinf(a) * rr));
        }
        fillpoly(st, 10);
        break;
    }

    case ICON_GRID:
        frrect(-0.36f, -0.36f, 0.30f, 0.30f, 0.07f);
        frrect(0.06f, -0.36f, 0.30f, 0.30f, 0.07f);
        frrect(-0.36f, 0.06f, 0.30f, 0.30f, 0.07f);
        frrect(0.06f, 0.06f, 0.30f, 0.30f, 0.07f);
        break;

    case ICON_LIST:
        line(-0.34f, -0.24f, 0.34f, -0.24f);
        line(-0.34f, 0.0f, 0.34f, 0.0f);
        line(-0.34f, 0.24f, 0.34f, 0.24f);
        break;

    case ICON_MIN:
        line(-0.28f, 0.04f, 0.28f, 0.04f);
        break;

    case ICON_MAX:
        rrect(-0.30f, -0.30f, 0.60f, 0.60f, 0.06f);
        break;

    case ICON_RESTORE:
        rrect(-0.34f, -0.10f, 0.46f, 0.44f, 0.05f);
        line(-0.02f, -0.34f, 0.34f, -0.34f);
        line(0.34f, -0.34f, 0.34f, 0.02f);
        break;

    case ICON_ALERT: {
        gp::PointF al[3];
        al[0] = gp::PointF(X(0.0f), Y(-0.38f));
        al[1] = gp::PointF(X(0.40f), Y(0.36f));
        al[2] = gp::PointF(X(-0.40f), Y(0.36f));
        poly(al, 3);
        line(0.0f, -0.10f, 0.0f, 0.10f);
        dot(0.0f, 0.25f, 0.055f);
        break;
    }

    case ICON_INFO:
        ell(0.0f, 0.0f, 0.36f, 0.36f);
        line(0.0f, -0.06f, 0.0f, 0.22f);
        dot(0.0f, -0.22f, 0.06f);
        break;

    case ICON_GLOBE:
        ell(0.0f, 0.0f, 0.36f, 0.36f);
        ell(0.0f, 0.0f, 0.16f, 0.36f);
        line(-0.36f, 0.0f, 0.36f, 0.0f);
        break;

    case ICON_LANG:
        line(-0.38f, -0.20f, 0.06f, -0.20f);
        line(-0.38f, 0.02f, 0.14f, 0.02f);
        arc(0.20f, 0.0f, 0.16f, 0.26f, -90.0f, 180.0f);
        break;

    case ICON_PALETTE:
        ell(0.0f, 0.02f, 0.34f, 0.34f);
        dot(-0.10f, 0.14f, 0.09f);
        dot(-0.14f, -0.14f, 0.055f);
        dot(0.02f, -0.20f, 0.055f);
        dot(0.18f, -0.06f, 0.055f);
        break;

    case ICON_UPDATE:
        arc_arrow(0.32f, 210.0f, 270.0f);
        break;

    case ICON_FILE: {
        gp::PointF fp[5];
        fp[0] = gp::PointF(X(-0.26f), Y(-0.38f));
        fp[1] = gp::PointF(X(0.06f), Y(-0.38f));
        fp[2] = gp::PointF(X(0.30f), Y(-0.12f));
        fp[3] = gp::PointF(X(0.30f), Y(0.38f));
        fp[4] = gp::PointF(X(-0.26f), Y(0.38f));
        poly(fp, 5);
        line(0.06f, -0.38f, 0.06f, -0.12f);
        line(0.06f, -0.12f, 0.30f, -0.12f);
        break;
    }

    case ICON_EXTERNAL: {
        gp::PointF op[5];
        op[0] = gp::PointF(X(-0.12f), Y(-0.30f));
        op[1] = gp::PointF(X(-0.34f), Y(-0.30f));
        op[2] = gp::PointF(X(-0.34f), Y(0.34f));
        op[3] = gp::PointF(X(0.28f), Y(0.34f));
        op[4] = gp::PointF(X(0.28f), Y(0.10f));
        gr->DrawLines(p, op, 5);
        line(0.0f, 0.08f, 0.34f, -0.26f);
        line(0.34f, -0.26f, 0.14f, -0.26f);
        line(0.34f, -0.26f, 0.34f, -0.06f);
        break;
    }

    case ICON_LOCK:
        arc(0.0f, 0.0f, 0.20f, 0.26f, 180.0f, 180.0f);
        rrect(-0.28f, -0.04f, 0.56f, 0.40f, 0.08f);
        dot(0.0f, 0.12f, 0.055f);
        break;

    case ICON_SPARK: {
        gp::PointF sp[8];
        for (int i = 0; i < 8; ++i) {
            float a = -kPi * 0.5f + (float)i * (kPi / 4.0f);
            float rr = (i % 2 == 0) ? 0.44f : 0.12f;
            sp[i] = gp::PointF(X(cosf(a) * rr), Y(sinf(a) * rr));
        }
        fillpoly(sp, 8);
        break;
    }

    case ICON_CLOUD:
        dot(-0.16f, 0.02f, 0.20f);
        dot(0.06f, -0.08f, 0.24f);
        dot(0.26f, 0.06f, 0.16f);
        gr->FillRectangle(b, X(-0.16f), Y(0.04f), 0.42f * s, 0.18f * s);
        break;

    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* 文字（GDI）                                                         */
/* ------------------------------------------------------------------ */

static HFONT text_begin(Gfx* g, uint32_t color, float size, int weight)
{
    gfx_sync(g);
    HFONT   hf  = font_of(g, size, weight);
    HGDIOBJ old = SelectObject(g->dc, hf);
    SetBkMode(g->dc, TRANSPARENT);
    SetTextColor(g->dc, RGB((int)((color >> 16) & 0xFFu),
                            (int)((color >> 8) & 0xFFu),
                            (int)(color & 0xFFu)));
    return (HFONT)old;
}

void gfx_text(Gfx* g, Rect box, const char* utf8, uint32_t color,
              float size, int weight, int halign, int valign)
{
    if (!g || !g->dc || !g->gr || !utf8 || !*utf8) return;
    utf8_to_wide(utf8, g->wbuf);
    if (g->wbuf.empty()) return;

    HFONT old = text_begin(g, color, size, weight);

    TEXTMETRICW tm;
    memset(&tm, 0, sizeof tm);
    GetTextMetricsW(g->dc, &tm);
    int cell = (int)tm.tmAscent + (int)tm.tmDescent;

    SIZE sz;
    sz.cx = 0;
    sz.cy = 0;
    GetTextExtentPoint32W(g->dc, g->wbuf.c_str(), (int)g->wbuf.size(), &sz);

    float x = box.x;
    if (halign == ALIGN_CENTER) {
        x = box.x + (box.w - (float)sz.cx) * 0.5f;
    } else if (halign == ALIGN_RIGHT) {
        x = box.x + box.w - (float)sz.cx;
    }

    float y;
    if (valign == VALIGN_TOP) {
        y = box.y;
    } else if (valign == VALIGN_BOTTOM) {
        y = box.y + box.h - (float)cell;
    } else {
        y = box.y + (box.h - (float)cell) * 0.5f;
    }

    TextOutW(g->dc, (int)lroundf(x), (int)lroundf(y),
             g->wbuf.c_str(), (int)g->wbuf.size());
    SelectObject(g->dc, old);
}

void gfx_text_ellipsis(Gfx* g, Rect box, const char* utf8, uint32_t color,
                       float size, int weight, int halign)
{
    if (!g || !g->dc || !g->gr || !utf8 || !*utf8) return;
    utf8_to_wide(utf8, g->wbuf);
    if (g->wbuf.empty()) return;

    HFONT old = text_begin(g, color, size, weight);

    RECT rc;
    rc.left   = (LONG)lroundf(box.x);
    rc.top    = (LONG)lroundf(box.y);
    rc.right  = (LONG)lroundf(box.x + box.w);
    rc.bottom = (LONG)lroundf(box.y + box.h);

    UINT fmt = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX;
    if (halign == ALIGN_CENTER)      fmt |= DT_CENTER;
    else if (halign == ALIGN_RIGHT)  fmt |= DT_RIGHT;
    else                             fmt |= DT_LEFT;

    DrawTextW(g->dc, g->wbuf.c_str(), (int)g->wbuf.size(), &rc, fmt);
    SelectObject(g->dc, old);
}

float gfx_text_wrap(Gfx* g, Rect box, const char* utf8, uint32_t color,
                    float size, int weight)
{
    if (!g || !g->dc || !g->gr || !utf8 || !*utf8) return 0.0f;
    if (box.w <= 0.0f) return 0.0f;
    utf8_to_wide(utf8, g->wbuf);
    if (g->wbuf.empty()) return 0.0f;

    HFONT old = text_begin(g, color, size, weight);

    RECT rc;
    rc.left   = (LONG)lroundf(box.x);
    rc.top    = (LONG)lroundf(box.y);
    rc.right  = (LONG)lroundf(box.x + box.w);
    rc.bottom = (LONG)(rc.top + 100000);   /* 先测高，bottom 只是占位上限 */

    DrawTextW(g->dc, g->wbuf.c_str(), (int)g->wbuf.size(), &rc,
              DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_LEFT);
    float h = (float)(rc.bottom - rc.top);

    DrawTextW(g->dc, g->wbuf.c_str(), (int)g->wbuf.size(), &rc,
              DT_WORDBREAK | DT_NOPREFIX | DT_LEFT);
    SelectObject(g->dc, old);
    return h;
}

float gfx_text_width(Gfx* g, const char* utf8, float size, int weight)
{
    if (!g || !g->dc || !utf8 || !*utf8) return 0.0f;
    utf8_to_wide(utf8, g->wbuf);
    if (g->wbuf.empty()) return 0.0f;

    HFONT   hf  = font_of(g, size, weight);
    HGDIOBJ old = SelectObject(g->dc, hf);
    SIZE sz;
    sz.cx = 0;
    sz.cy = 0;
    GetTextExtentPoint32W(g->dc, g->wbuf.c_str(), (int)g->wbuf.size(), &sz);
    SelectObject(g->dc, old);
    return (float)sz.cx;
}

float gfx_text_height(Gfx* g, float size)
{
    (void)g;
    if (size < 0.0f) size = 0.0f;
    return (float)(int)(size * 1.35f);
}

}  /* extern "C" */
