/* 即时模式控件层 */
#ifndef PB_WIDGET_H
#define PB_WIDGET_H

#include "common.h"
#include "gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Ui Ui;

typedef struct UiInput {
    float mouse_x, mouse_y;
    int   mouse_down;
    int   mouse_pressed;
    int   mouse_released;
    int   mouse_double;
    float wheel;
    int   key_enter, key_esc, key_tab, key_backspace, key_delete;
    int   key_left, key_right, key_up, key_down, key_home, key_end;
    int   key_char_n;
    wchar_t key_char[32];
    int   ctrl, shift;
    char  text_clip[PB_MAX_PATH];   /* 粘贴内容，UTF-8 */
    int   has_text_clip;
} UiInput;

enum {
    BTN_NORMAL = 0,
    BTN_PRIMARY = 1,
    BTN_GHOST = 2,
    BTN_DANGER = 3,
    BTN_SOFT = 4,
    BTN_DISABLED = 8
};

Ui*  ui_create(Gfx* g);
void ui_destroy(Ui* u);

void ui_frame_begin(Ui* u, const UiInput* in, double now);
void ui_frame_end(Ui* u);

/* 控件返回值：按钮返回是否点击，卡片返回 hover 状态 */
int  ui_button(Ui* u, const char* key, Rect r, const char* text, int style);
int  ui_icon_button(Ui* u, const char* key, Rect r, int icon, int style);
int  ui_card(Ui* u, const char* key, Rect r);
int  ui_checkbox(Ui* u, const char* key, Rect r, const char* text, int* value);
int  ui_toggle(Ui* u, const char* key, Rect r, int* value);
/* 输入框返回是否编辑中 */
int  ui_textfield(Ui* u, const char* key, Rect r, const char* placeholder, char* buf, int cap);
int  ui_dropdown(Ui* u, const char* key, Rect r, const char* const* items, int count, int* sel);
int  ui_slider(Ui* u, const char* key, Rect r, float* value, float minv, float maxv);
int  ui_segment(Ui* u, const char* key, Rect r, const char* const* items, int count, int* sel);
void ui_progress(Ui* u, Rect r, float progress, uint32_t color);
float ui_scrollbar(Ui* u, const char* key, Rect track, float content_h, float view_h, float scroll);
void ui_tooltip(Ui* u, const char* text);
void ui_begin_modal(Ui* u, Rect full);
void ui_end_modal(Ui* u);
int  ui_hovered(Ui* u, const char* key);
void ui_set_cursor(Ui* u, int cursor);   /* 0 箭头 1 手型 2 输入 3 调整 */
/* 鼠标在 area 内时返回本帧滚轮增量并消费 */
float ui_wheel_delta(Ui* u, Rect area);
int   ui_mouse_inside(Ui* u, Rect area);
/* 取底层 Gfx，页面可直接用 gfx_text/gfx_icon 等绘制静态内容 */
Gfx*  ui_gfx(Ui* u);
/* 不绘制任何背景的点击区，用于关闭遮罩等场景 */
int   ui_invisible_button(Ui* u, const char* key, Rect r);
/* 本帧按下且位置在 area 之外时返回 1，不占用控件状态，不会干扰其它按钮 */
int   ui_click_outside(Ui* u, Rect area);
double ui_time(Ui* u);
/* 动画插值：返回当前值，向目标平滑逼近 */
float ui_anim(Ui* u, const char* key, float target, float speed);
Rect  ui_last_rect(Ui* u);

#ifdef __cplusplus
}
#endif

#endif
