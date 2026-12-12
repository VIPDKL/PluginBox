/* 图形层：GDI+ 负责抗锯齿形状，GDI 负责文字与最终合成 */
#ifndef PB_GFX_H
#define PB_GFX_H

#include "common.h"
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x, y, w, h;
} Rect;

Rect rect(float x, float y, float w, float h);
Rect rect_inset(Rect r, float d);
Rect rect_inset4(Rect r, float l, float t, float rr, float b);
Rect rect_top(Rect r, float h);
Rect rect_shift(Rect r, float dx, float dy);
int  rect_hit(Rect r, float x, float y);

typedef struct Gfx Gfx;

Gfx* gfx_create(void* hwnd, int w, int h);
void gfx_destroy(Gfx* g);
void gfx_resize(Gfx* g, int w, int h);
int  gfx_width(Gfx* g);
int  gfx_height(Gfx* g);
void* gfx_hwnd(Gfx* g);

/* 开始一帧，返回离屏 HDC，随后可用 GDI 文字接口 */
HDC  gfx_begin(Gfx* g, uint32_t clear_color);
/* 结束一帧并提交到窗口 */
void gfx_end(Gfx* g);

void gfx_fill(Gfx* g, Rect r, uint32_t color, float radius);
/* 四角独立半径：tl tr br bl */
void gfx_fill4(Gfx* g, Rect r, uint32_t color, float tl, float tr, float br, float bl);
void gfx_stroke(Gfx* g, Rect r, uint32_t color, float radius, float width);
void gfx_circle(Gfx* g, float cx, float cy, float radius, uint32_t color);
void gfx_ring(Gfx* g, float cx, float cy, float radius, float width, uint32_t color);
void gfx_line(Gfx* g, float x1, float y1, float x2, float y2, uint32_t color, float width);
void gfx_arc(Gfx* g, Rect r, float start_deg, float sweep_deg, uint32_t color, float width);
void gfx_gradient_v(Gfx* g, Rect r, uint32_t top, uint32_t bottom, float radius);
void gfx_gradient_h(Gfx* g, Rect r, uint32_t left, uint32_t right, float radius);
/* 柔和阴影，blur 为扩散半径，color 建议带透明度 */
void gfx_shadow(Gfx* g, Rect r, float radius, float blur, uint32_t color);
/* 单角三角形，用于箭头 */
void gfx_triangle(Gfx* g, float cx, float cy, float size, int dir, uint32_t color);

/* 裁剪栈 */
void gfx_push_clip(Gfx* g, Rect r);
void gfx_pop_clip(Gfx* g);

/* 图标，icon 见 IconId */
enum {
    ICON_NONE = 0,
    ICON_SEARCH, ICON_CART, ICON_DOWNLOAD, ICON_CHECK, ICON_REFRESH,
    ICON_SETTINGS, ICON_FOLDER, ICON_STORE, ICON_BOX, ICON_SERVER,
    ICON_CLOSE, ICON_BACK, ICON_CHEVRON_DOWN, ICON_CHEVRON_RIGHT, ICON_PLUS,
    ICON_TRASH, ICON_STAR, ICON_GRID, ICON_LIST, ICON_MIN, ICON_MAX,
    ICON_RESTORE, ICON_ALERT, ICON_INFO, ICON_GLOBE, ICON_LANG, ICON_PALETTE,
    ICON_UPDATE, ICON_FILE, ICON_EXTERNAL, ICON_LOCK, ICON_SPARK, ICON_CLOUD,
    ICON_COUNT
};
void gfx_icon(Gfx* g, int icon, Rect box, uint32_t color);
/* 绘制图片文件，按 box 尺寸缩放，radius 为圆角。成功返回 1 */
int  gfx_image(Gfx* g, const char* path, Rect box, float radius);
/* 清空图片缓存，配合删除图标文件后重新加载 */
void gfx_clear_images(Gfx* g);

/* 文字。size 为逻辑像素，weight 用 400/600/700 */
enum { ALIGN_LEFT = 0, ALIGN_CENTER = 1, ALIGN_RIGHT = 2 };
enum { VALIGN_TOP = 0, VALIGN_MIDDLE = 1, VALIGN_BOTTOM = 2 };

void  gfx_text(Gfx* g, Rect box, const char* utf8, uint32_t color, float size, int weight, int halign, int valign);
void  gfx_text_ellipsis(Gfx* g, Rect box, const char* utf8, uint32_t color, float size, int weight, int halign);
/* 自动换行，返回占用高度 */
float gfx_text_wrap(Gfx* g, Rect box, const char* utf8, uint32_t color, float size, int weight);
float gfx_text_width(Gfx* g, const char* utf8, float size, int weight);
float gfx_text_height(Gfx* g, float size);
/* 刷新 GDI+ 队列，保证与 GDI 文字顺序正确；内部自动调用 */
void  gfx_sync(Gfx* g);

#ifdef __cplusplus
}
#endif

#endif
