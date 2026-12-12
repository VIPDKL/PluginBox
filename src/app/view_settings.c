/* 设置页：外观、自定义主题、语言、数据与关于
 *
 * App 结构体没有 scroll_settings 字段，本页滚动值保存在文件内静态变量。
 * 每个分区是一张卡片，整页竖直滚动；行绘制前判断是否落在内容区内。
 */
#include "common.h"
#include <windows.h>
#include <shellapi.h>
#include "app.h"
#include "fs.h"

#define SEC_PAD     20.0f
#define SEC_TITLE_H 22.0f
#define SEC_HEAD_H  52.0f      /* 上内边距 + 标题 + 间距 */
#define SEC_ROW_H   44.0f
#define SEC_GAP     14.0f

#define H_LOOK   236.0f
#define H_CUSTOM 248.0f
#define H_LANG   116.0f
#define H_DATA   204.0f
#define H_ABOUT  316.0f

/* 自定义主色候选 */
static const uint32_t k_accents[6] = {
    0xFF2F7BFFu, 0xFF7C5CFFu, 0xFF20B2AAu,
    0xFFE5484Du, 0xFFF2994Au, 0xFF39A0EDu
};

static float s_scroll;
static int   s_pending;          /* 0 无 1 清缓存 2 重置 */
static double s_pending_at;

static float set_clamp(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int set_vis(Rect body, float y, float h)
{
    return !(y + h < body.y || y > body.y + body.h);
}

/* 二次确认：第一次点击登记，6 秒内再点执行 */
static int set_confirm(int id)
{
    if (s_pending == id && app.now - s_pending_at < 6.0) {
        s_pending = 0;
        return 1;
    }
    s_pending = id;
    s_pending_at = app.now;
    return 0;
}

/* 清空缓存目录内的文件 */
static void set_clear_cache(void)
{
    VecStr v;
    char p[PB_MAX_PATH];
    int i;

    vecstr_init(&v);
    fs_list_dir(fs_cache_dir(), NULL, &v);
    for (i = 0; i < v.n; i++) {
        path_join(p, (int)sizeof(p), fs_cache_dir(), v.v[i]);
        fs_remove_file(p);
    }
    vecstr_free(&v);
    app_toast(tr("缓存已清空"), 1);
}

static void set_open_repo(void)
{
    wchar_t* url = u2w(PB_REPO_URL);
    if (url) {
        ShellExecuteW(NULL, L"open", url, NULL, NULL, SW_SHOWNORMAL);
        wfree(url);
    }
}

static const char* set_theme_name(int id)
{
    if (id == THEME_MATERIAL) return "Material";
    if (id == THEME_CUSTOM) return tr("自定义");
    if (id == THEME_AUTO) return theme_system_dark() ? tr("跟随系统（深色）") : tr("跟随系统（浅色）");
    return "Miuix";
}

/* 卡片底板 */
static void set_card(Gfx* g, Rect body, float y, float h)
{
    Rect r = rect(body.x, y, body.w, h);
    if (!set_vis(body, y, h)) return;
    gfx_fill(g, r, th.card, th.radius_card);
    gfx_stroke(g, r, th.border, th.radius_card, 1.0f);
}

static void set_title(Gfx* g, Rect body, float y, const char* text)
{
    if (!set_vis(body, y, SEC_TITLE_H)) return;
    gfx_text(g, rect(body.x + SEC_PAD, y, body.w - SEC_PAD * 2.0f, SEC_TITLE_H),
             text, th.text, 15.0f * th.font_scale, 700, ALIGN_LEFT, VALIGN_MIDDLE);
}

/* 行标签：左侧说明文字 */
static void set_row_label(Gfx* g, Rect body, float y, const char* text)
{
    if (!set_vis(body, y, SEC_ROW_H)) return;
    gfx_text(g, rect(body.x + SEC_PAD, y, body.w * 0.45f, SEC_ROW_H),
             text, th.text_dim, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
}

static float set_total_h(void)
{
    float h = H_LOOK;
    if (app.theme == THEME_CUSTOM) h += SEC_GAP + H_CUSTOM;
    h += SEC_GAP + H_LANG;
    h += SEC_GAP + H_DATA;
    h += SEC_GAP + H_ABOUT;
    return h;
}

/* 外观分区 */
static float set_draw_look(Ui* u, Gfx* g, Rect body, float y)
{
    const char* items[4];
    int sel;
    int cur;
    float cy = y + SEC_HEAD_H;
    char hint[128];
    static const int theme_of_index[4] = { THEME_AUTO, THEME_MATERIAL, THEME_MIUIX, THEME_CUSTOM };

    set_card(g, body, y, H_LOOK);
    set_title(g, body, y + SEC_PAD, tr("外观"));

    items[0] = tr("跟随系统");
    items[1] = "Material";
    items[2] = "Miuix";
    items[3] = tr("自定义");
    cur = 2;
    if (app.theme == THEME_AUTO) cur = 0;
    else if (app.theme == THEME_MATERIAL) cur = 1;
    else if (app.theme == THEME_CUSTOM) cur = 3;
    sel = cur;
    if (set_vis(body, cy, SEC_ROW_H)) {
        Rect r = rect(body.x + SEC_PAD, cy + 4.0f, 380.0f, 36.0f);
        ui_segment(u, "set_theme", r, items, 4, &sel);
        if (sel != cur) {
            app_set_theme(theme_of_index[sel & 3]);   /* 内部已保存配置 */
        }
    }

    snprintf(hint, sizeof(hint), "%s：%s", tr("当前主题"), set_theme_name(app.theme));
    if (set_vis(body, cy + SEC_ROW_H, 22.0f)) {
        gfx_text(g, rect(body.x + SEC_PAD, cy + SEC_ROW_H, body.w - SEC_PAD * 2.0f, 22.0f),
                 hint, th.text_faint, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    }

    /* 两个显示开关 */
    {
        float ry = cy + SEC_ROW_H + 26.0f;
        Rect tr_ = rect(body.x + body.w - SEC_PAD - 48.0f, ry, 48.0f, 26.0f);
        if (set_vis(body, ry, 34.0f)) {
            gfx_text(g, rect(body.x + SEC_PAD, ry, body.w - SEC_PAD * 2.0f - 60.0f, 26.0f),
                     tr("显示插件图标"), th.text, 13.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
            if (ui_toggle(u, "set_icons", tr_, &app.show_icons)) cfg_save();
        }
        ry += 40.0f;
        tr_ = rect(body.x + body.w - SEC_PAD - 48.0f, ry, 48.0f, 26.0f);
        if (set_vis(body, ry, 34.0f)) {
            gfx_text(g, rect(body.x + SEC_PAD, ry, body.w - SEC_PAD * 2.0f - 60.0f, 26.0f),
                     tr("自动翻译描述"), th.text, 13.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
            if (ui_toggle(u, "set_translate", tr_, &app.auto_translate)) cfg_save();
        }
        ry += 46.0f;
        if (set_vis(body, ry, 34.0f)) {
            if (ui_button(u, "set_clear_icons", rect(body.x + SEC_PAD, ry, 150.0f, 32.0f),
                          tr("清理图标缓存"), BTN_SOFT)) {
                char dir[PB_MAX_PATH];
                VecStr files;
                int k;
                snprintf(dir, sizeof(dir), "%s\\icons", fs_cache_dir());
                vecstr_init(&files);
                fs_list_dir(dir, NULL, &files);
                for (k = 0; k < files.n; k++) {
                    char fp[PB_MAX_PATH];
                    path_join(fp, sizeof(fp), dir, files.v[k]);
                    fs_remove_file(fp);
                }
                vecstr_free(&files);
                gfx_clear_images(ui_gfx(u));
                app_toast(tr("图标缓存已清空"), 1);
            }
        }
    }
    return y + H_LOOK;
}

/* 自定义主题分区 */
static float set_draw_custom(Ui* u, Gfx* g, Rect body, float y)
{
    float cy = y + SEC_HEAD_H;
    float ctrl_x = body.x + body.w - SEC_PAD;

    set_card(g, body, y, H_CUSTOM);
    set_title(g, body, y + SEC_PAD, tr("自定义"));

    /* 深色 / 浅色 */
    set_row_label(g, body, cy, tr("深色模式"));
    if (set_vis(body, cy, SEC_ROW_H)) {
        const char* items[2];
        int d = app.custom_dark;
        items[0] = tr("浅色");
        items[1] = tr("深色");
        ui_segment(u, "set_dark", rect(ctrl_x - 200.0f, cy + 4.0f, 200.0f, 36.0f),
                   items, 2, &d);
        if (d != app.custom_dark) {
            app.custom_dark = d;
            theme_set_custom(app.custom_dark, app.custom_accent,
                             app.custom_radius, app.custom_scale);
            cfg_save();
        }
    }
    cy += SEC_ROW_H;

    /* 主色 */
    set_row_label(g, body, cy, tr("主色"));
    if (set_vis(body, cy, SEC_ROW_H)) {
        int k;
        for (k = 0; k < 6; k++) {
            Rect box = rect(ctrl_x - 228.0f + (float)k * 40.0f, cy + 6.0f, 32.0f, 32.0f);
            char key[40];
            float cx = box.x + box.w * 0.5f;
            float cyy = box.y + box.h * 0.5f;
            snprintf(key, sizeof(key), "set_accent_%d", k);
            if (ui_invisible_button(u, key, box)) {
                app.custom_accent = k_accents[k];
                theme_set_custom(app.custom_dark, app.custom_accent,
                                 app.custom_radius, app.custom_scale);
                cfg_save();
            }
            if (app.custom_accent == k_accents[k]) {
                gfx_ring(g, cx, cyy, 14.0f, 2.0f, th.text);
            }
            gfx_circle(g, cx, cyy, 11.0f, k_accents[k]);
        }
    }
    cy += SEC_ROW_H;

    /* 圆角 */
    set_row_label(g, body, cy, tr("圆角"));
    if (set_vis(body, cy, SEC_ROW_H)) {
        float rv = app.custom_radius;
        float d;
        ui_slider(u, "set_radius", rect(ctrl_x - 240.0f, cy + 8.0f, 240.0f, 28.0f),
                  &rv, 8.0f, 26.0f);
        d = rv - app.custom_radius;
        if (d < 0.0f) d = -d;
        if (d > 0.01f) {
            app.custom_radius = rv;
            theme_set_custom(app.custom_dark, app.custom_accent,
                             app.custom_radius, app.custom_scale);
            cfg_save();
        }
    }
    cy += SEC_ROW_H;

    /* 字体缩放 */
    set_row_label(g, body, cy, tr("字体缩放"));
    if (set_vis(body, cy, SEC_ROW_H)) {
        float sv = app.custom_scale;
        float d;
        ui_slider(u, "set_scale", rect(ctrl_x - 240.0f, cy + 8.0f, 240.0f, 28.0f),
                  &sv, 0.85f, 1.25f);
        d = sv - app.custom_scale;
        if (d < 0.0f) d = -d;
        if (d > 0.005f) {
            app.custom_scale = sv;
            theme_set_custom(app.custom_dark, app.custom_accent,
                             app.custom_radius, app.custom_scale);
            cfg_save();
        }
    }

    return y + H_CUSTOM;
}

/* 语言分区 */
static float set_draw_lang(Ui* u, Gfx* g, Rect body, float y)
{
    float cy = y + SEC_HEAD_H;

    set_card(g, body, y, H_LANG);
    set_title(g, body, y + SEC_PAD, tr("语言"));
    set_row_label(g, body, cy, tr("界面语言"));
    if (set_vis(body, cy, SEC_ROW_H)) {
        const char* items[2];
        int lang = app.lang;
        items[0] = i18n_label(0);
        items[1] = i18n_label(1);
        ui_segment(u, "set_lang", rect(body.x + body.w - SEC_PAD - 240.0f, cy + 4.0f,
                                       240.0f, 36.0f), items, 2, &lang);
        if (lang != app.lang) {
            app_set_lang(lang);      /* 内部已保存配置 */
        }
    }
    return y + H_LANG;
}

/* 数据分区 */
static float set_draw_data(Ui* u, Gfx* g, Rect body, float y)
{
    float cy = y + SEC_HEAD_H;
    const char* appdir = fs_app_dir();

    set_card(g, body, y, H_DATA);
    set_title(g, body, y + SEC_PAD, tr("数据"));
    set_row_label(g, body, cy, tr("配置目录"));
    if (set_vis(body, cy, SEC_ROW_H)) {
        float btn_w = 150.0f;
        Rect pr = rect(body.x + SEC_PAD + 90.0f, cy,
                       body.w - SEC_PAD * 2.0f - 90.0f - btn_w - 12.0f, SEC_ROW_H);
        if (pr.w < 60.0f) pr.w = 60.0f;
        gfx_text_ellipsis(g, pr, appdir, th.text, 12.0f * th.font_scale, 400, ALIGN_LEFT);
        if (ui_button(u, "set_open_cfg", rect(body.x + body.w - SEC_PAD - btn_w, cy + 6.0f,
                                              btn_w, 32.0f),
                      tr("打开配置目录"), BTN_SOFT)) {
            fs_open_folder(appdir);
        }
    }
    cy += SEC_ROW_H;

    /* 清空缓存 */
    set_row_label(g, body, cy, tr("清空缓存（下载缓存与临时文件）"));
    if (set_vis(body, cy, SEC_ROW_H)) {
        const char* label = (s_pending == 1) ? tr("确认清空") : tr("清空缓存");
        if (ui_button(u, "set_clear_cache", rect(body.x + body.w - SEC_PAD - 130.0f,
                                                 cy + 6.0f, 130.0f, 32.0f),
                      label, BTN_SOFT)) {
            if (set_confirm(1)) set_clear_cache();
            else app_toast(tr("再次点击确认清空缓存"), 2);
        }
    }
    cy += SEC_ROW_H;

    /* 重置全部数据 */
    set_row_label(g, body, cy, tr("重置全部数据（服务器、源与配置）"));
    if (set_vis(body, cy, SEC_ROW_H)) {
        const char* label = (s_pending == 2) ? tr("确认重置") : tr("重置全部数据");
        if (ui_button(u, "set_reset", rect(body.x + body.w - SEC_PAD - 130.0f,
                                           cy + 6.0f, 130.0f, 32.0f),
                      label, BTN_DANGER)) {
            if (set_confirm(2)) {
                app_reset_all();
                app_toast(tr("已重置全部数据"), 1);
            } else {
                app_toast(tr("再次点击确认重置全部数据"), 2);
            }
        }
    }

    return y + H_DATA;
}

/* 关于分区 */
static float set_draw_about(Ui* u, Gfx* g, Rect body, float y)
{
    static const struct {
        const char* label;
        const char* value;
    } info[4] = {
        { "软件名", PB_APP_NAME },
        { "版本",   PB_VERSION },
        { "作者",   PB_AUTHOR },
        { "仓库",   PB_REPO_URL }
    };
    float cy = y + SEC_HEAD_H;
    int i;

    set_card(g, body, y, H_ABOUT);
    set_title(g, body, y + SEC_PAD, tr("关于"));

    for (i = 0; i < 4; i++) {
        if (set_vis(body, cy, SEC_ROW_H)) {
            gfx_text(g, rect(body.x + SEC_PAD, cy, 70.0f, SEC_ROW_H),
                     tr(info[i].label), th.text_dim, 12.0f * th.font_scale, 400,
                     ALIGN_LEFT, VALIGN_MIDDLE);
            gfx_text_ellipsis(g, rect(body.x + SEC_PAD + 80.0f, cy,
                                      body.w - SEC_PAD * 2.0f - 80.0f, SEC_ROW_H),
                              info[i].value, th.text, 13.0f * th.font_scale, 500, ALIGN_LEFT);
        }
        cy += SEC_ROW_H;
    }

    if (set_vis(body, cy, 24.0f)) {
        gfx_text(g, rect(body.x + SEC_PAD, cy, body.w - SEC_PAD * 2.0f, 24.0f),
                 tr("MIT 协议，保留作者署名，可商用、可修改、可自用"),
                 th.text_faint, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    }
    cy += 24.0f;

    if (set_vis(body, cy, SEC_ROW_H)) {
        if (ui_button(u, "set_repo", rect(body.x + SEC_PAD, cy + 4.0f, 150.0f, 36.0f),
                      tr("打开项目主页"), BTN_SOFT)) {
            set_open_repo();
        }
    }
    return y + H_ABOUT;
}

void view_settings(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect body = app_body();
    Rect clip;
    Rect track;
    float content_h = set_total_h();
    float view_h;
    float wheel;
    float y;

    if (body.w < 240.0f || body.h < 160.0f) return;

    clip = body;
    view_h = body.h;

    wheel = ui_wheel_delta(u, body);
    if (wheel != 0.0f) s_scroll -= wheel * 48.0f;
    s_scroll = set_clamp(s_scroll, 0.0f, content_h > view_h ? content_h - view_h : 0.0f);

    if (content_h > view_h) {
        track = rect(body.x + body.w - 12.0f, body.y, 10.0f, body.h);
        /* 滚动条占右侧 18，卡片宽度随之收窄 */
        body.w -= 18.0f;
        s_scroll = set_clamp(
            ui_scrollbar(u, "scroll_settings", track, content_h, view_h, s_scroll),
            0.0f, content_h - view_h);
    }

    /* 整页内容裁剪在内容区内，滚动时不会画到顶栏或底栏 */
    gfx_push_clip(g, clip);
    y = body.y - s_scroll;
    y = set_draw_look(u, g, body, y);
    if (app.theme == THEME_CUSTOM) {
        y += SEC_GAP;
        y = set_draw_custom(u, g, body, y);
    }
    y += SEC_GAP;
    y = set_draw_lang(u, g, body, y);
    y += SEC_GAP;
    y = set_draw_data(u, g, body, y);
    y += SEC_GAP;
    y = set_draw_about(u, g, body, y);
    gfx_pop_clip(g);
}
