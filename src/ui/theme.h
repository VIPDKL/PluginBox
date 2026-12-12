/* 主题与配色 */
#ifndef PB_THEME_H
#define PB_THEME_H

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    THEME_MATERIAL = 0,
    THEME_MIUIX    = 1,
    THEME_CUSTOM   = 2,
    THEME_AUTO     = 3
};

typedef struct Theme {
    int      id;
    int      dark;
    uint32_t bg;
    uint32_t bg_alt;
    uint32_t side;
    uint32_t top;
    uint32_t card;
    uint32_t card_hover;
    uint32_t card_sel;
    uint32_t border;
    uint32_t divider;
    uint32_t text;
    uint32_t text_dim;
    uint32_t text_faint;
    uint32_t accent;
    uint32_t accent_hover;
    uint32_t accent_text;
    uint32_t accent_soft;
    uint32_t danger;
    uint32_t ok;
    uint32_t warn;
    uint32_t input_bg;
    uint32_t input_border;
    uint32_t shadow;
    uint32_t scrim;
    uint32_t chip;
    uint32_t tab_off;
    float radius_win;
    float radius_card;
    float radius_btn;
    float radius_input;
    float radius_chip;
    float pad;
    float font_scale;
    float shadow_blur;
    int   compact;
    char  font[64];
} Theme;

extern Theme th;

/* 应用内置主题 */
void theme_set(int id);
int  theme_id(void);
/* 自定义主题：dark 0/1，accent 主色，radius 基础圆角，scale 字体缩放 */
void theme_set_custom(int dark, uint32_t accent, float radius, float scale);
/* 读取系统应用主题，返回 1 表示系统处于深色模式 */
int  theme_system_dark(void);

#ifdef __cplusplus
}
#endif

#endif
