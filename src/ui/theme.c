/* 主题与配色实现
 *
 * 设计约束：
 *   - 全部使用 static 常量表 + memcpy，不做任何动态分配；
 *   - 颜色统一 0xAARRGGBB，与 gfx 层 gfx_fill/gfx_text 等接口一致；
 *   - th 是全局唯一实例，主程序直接读 th.xxx 取色。
 */
#include "theme.h"
#include <windows.h>

/* 内置主题：MIUIX（浅色 HyperOS 风，默认）                            */
static const Theme k_miuix = {
    /* id / dark */
    THEME_MIUIX, 0,
    /* bg bg_alt side top card card_hover card_sel */
    0xFFF2F3F7u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
    0xFFFFFFFFu, 0xFFFAFBFFu, 0xFFEEF4FFu,
    /* border divider */
    0xFFE9EBF2u, 0xFFEFF1F6u,
    /* text text_dim text_faint */
    0xFF17181Cu, 0xFF7C8191u, 0xFFA8ADBBu,
    /* accent accent_hover accent_text accent_soft */
    0xFF2F7BFFu, 0xFF1E6BEFu, 0xFFFFFFFFu, 0xFFE8F0FFu,
    /* danger ok warn */
    0xFFE5484Du, 0xFF2BA471u, 0xFFE5A000u,
    /* input_bg input_border shadow scrim chip tab_off */
    0xFFF5F6FAu, 0xFFE3E6EEu, 0x1A000000u, 0x66000000u,
    0xFFF2F4F9u, 0xFFF2F3F7u,
    /* radius_win radius_card radius_btn radius_input radius_chip */
    18.0f, 18.0f, 14.0f, 12.0f, 999.0f,
    /* pad font_scale shadow_blur compact font */
    20.0f, 1.0f, 18.0f, 0, "Microsoft YaHei UI"
};

/* 内置主题：MATERIAL 3（深色）                                        */
static const Theme k_material = {
    THEME_MATERIAL, 1,
    0xFF111114u, 0xFF17171Cu, 0xFF16161Bu, 0xFF17171Cu,
    0xFF1C1C22u, 0xFF23232Bu, 0xFF2A2A38u,
    0xFF2A2B33u, 0xFF24252Cu,
    0xFFE9E7EFu, 0xFF9A9AA8u, 0xFF6E6E7Cu,
    0xFFB9A7FFu, 0xFFC9BBFFu, 0xFF1B1030u, 0xFF2A2438u,
    0xFFFF8A8Au, 0xFF7BD8A9u, 0xFFF5C45Cu,
    0xFF1A1A20u, 0xFF2E2F38u, 0x66000000u, 0x99000000u,
    0xFF22222Au, 0xFF1A1A20u,
    16.0f, 16.0f, 12.0f, 10.0f, 999.0f,
    20.0f, 1.0f, 16.0f, 0, "Microsoft YaHei UI"
};

/* 当前生效主题（默认 MIUIX）。静态初始化，保证任何代码在 theme_set 之前
 * 读 th 也能拿到一整套完整取值。 */
Theme th = {
    THEME_MIUIX, 0,
    0xFFF2F3F7u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
    0xFFFFFFFFu, 0xFFFAFBFFu, 0xFFEEF4FFu,
    0xFFE9EBF2u, 0xFFEFF1F6u,
    0xFF17181Cu, 0xFF7C8191u, 0xFFA8ADBBu,
    0xFF2F7BFFu, 0xFF1E6BEFu, 0xFFFFFFFFu, 0xFFE8F0FFu,
    0xFFE5484Du, 0xFF2BA471u, 0xFFE5A000u,
    0xFFF5F6FAu, 0xFFE3E6EEu, 0x1A000000u, 0x66000000u,
    0xFFF2F4F9u, 0xFFF2F3F7u,
    18.0f, 18.0f, 14.0f, 12.0f, 999.0f,
    20.0f, 1.0f, 18.0f, 0, "Microsoft YaHei UI"
};

static int g_theme_id = THEME_MIUIX;

/* 颜色工具                                                            */

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int r8(uint32_t c) { return (int)((c >> 16) & 0xFFu); }
static int g8(uint32_t c) { return (int)((c >> 8) & 0xFFu); }
static int b8(uint32_t c) { return (int)(c & 0xFFu); }
static int a8(uint32_t c) { return (int)((c >> 24) & 0xFFu); }

static uint32_t pack(int a, int r, int g, int b)
{
    return ((uint32_t)clampi(a, 0, 255) << 24) |
           ((uint32_t)clampi(r, 0, 255) << 16) |
           ((uint32_t)clampi(g, 0, 255) << 8) |
           (uint32_t)clampi(b, 0, 255);
}

/* 提亮 k：每个通道朝 255 靠拢 k 比例 */
static uint32_t lighten(uint32_t c, float k)
{
    int r = r8(c), g = g8(c), b = b8(c);
    r = r + (int)((255 - r) * k + 0.5f);
    g = g + (int)((255 - g) * k + 0.5f);
    b = b + (int)((255 - b) * k + 0.5f);
    return pack(a8(c), r, g, b);
}

/* 把 fg 以 t 的不透明度叠到 bg 上，结果不透明 */
static uint32_t blend(uint32_t bg, uint32_t fg, float t)
{
    int r = (int)(r8(bg) + (r8(fg) - r8(bg)) * t + 0.5f);
    int g = (int)(g8(bg) + (g8(fg) - g8(bg)) * t + 0.5f);
    int b = (int)(b8(bg) + (b8(fg) - b8(bg)) * t + 0.5f);
    return pack(255, r, g, b);
}

/* 对外接口                                                            */

int theme_system_dark(void)
{
    HKEY key;
    DWORD value = 1;
    DWORD size = sizeof(value);
    LONG rc;
    rc = RegOpenKeyExW(HKEY_CURRENT_USER,
                       L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                       0, KEY_READ, &key);
    if (rc != ERROR_SUCCESS) return 0;
    rc = RegQueryValueExW(key, L"AppsUseLightTheme", NULL, NULL, (LPBYTE)&value, &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) return 0;
    return value == 0;
}

void theme_set(int id)
{
    if (id == THEME_AUTO) {
        int dark = theme_system_dark();
        memcpy(&th, dark ? &k_material : &k_miuix, sizeof(Theme));
        g_theme_id = THEME_AUTO;
        return;
    }
    if (id == THEME_MATERIAL) {
        memcpy(&th, &k_material, sizeof(Theme));
        g_theme_id = THEME_MATERIAL;
    } else {
        /* 未知 id 一律回落到浅色默认主题 */
        memcpy(&th, &k_miuix, sizeof(Theme));
        g_theme_id = THEME_MIUIX;
    }
}

int theme_id(void)
{
    return g_theme_id;
}

void theme_set_custom(int dark, uint32_t accent, float radius, float scale)
{
    const Theme* base = dark ? &k_material : &k_miuix;

    memcpy(&th, base, sizeof(Theme));
    th.id   = THEME_CUSTOM;
    th.dark = dark ? 1 : 0;

    /* 主色三件套：accent 原样，hover 提亮 8%，soft 取 12% 叠到背景上 */
    th.accent       = accent;
    th.accent_hover = lighten(accent, 0.08f);
    th.accent_soft  = blend(th.bg, accent, 0.12f);

    /* 圆角：以传入 radius 为基准按系数派生 */
    if (!(radius >= 0.0f) || radius > 999.0f) {
        radius = th.radius_card;
    }
    th.radius_win   = radius;
    th.radius_card  = radius;
    th.radius_btn   = radius * 0.78f;
    th.radius_input = radius * 0.66f;
    th.radius_chip  = 999.0f;

    /* 字号缩放：主程序按 th.font_scale 放大逻辑字号；紧凑模式跟缩放联动 */
    if (!(scale > 0.0f) || scale > 4.0f) {
        scale = 1.0f;
    }
    th.font_scale = scale;
    th.compact    = (scale < 1.0f) ? 1 : 0;

    /* 内边距随缩放微调，保持视觉密度一致（1.0 时仍是 pad） */
    th.pad = 20.0f * (scale < 1.0f ? 0.9f : (scale > 1.0f ? 1.05f : 1.0f));

    memcpy(th.font, base->font, sizeof(th.font));
    g_theme_id = THEME_CUSTOM;
}
