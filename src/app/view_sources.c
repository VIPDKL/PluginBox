/* 插件源管理页：内置源开关、自定义源增删、刷新抓取 */
#include "common.h"
#include <windows.h>
#include "app.h"
#include "fs.h"

#define SRC_CARD_H   88.0f
#define SRC_CARD_GAP 12.0f
#define SRC_PAD      20.0f

/* 添加源弹窗状态 */
static int  s_modal;
static char s_name[96];
static char s_url[512];

static float src_clamp(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void src_chip(Gfx* g, Rect r, const char* text, uint32_t bg, uint32_t fg)
{
    gfx_fill(g, r, bg, th.radius_chip);
    gfx_text(g, r, text, fg, 12.0f * th.font_scale, 400, ALIGN_CENTER, VALIGN_MIDDLE);
}

/* 源状态文案与配色 */
static void src_status(const Source* s, const char** text, uint32_t* bg, uint32_t* fg,
                       char* buf, int cap)
{
    if (s->status == ST_LOADING) {
        *text = tr("加载中");
        *bg = th.accent_soft;
        *fg = th.accent;
    } else if (s->status == ST_OK) {
        snprintf(buf, (size_t)cap, "%s %d %s", tr("成功"), s->count, tr("个"));
        *text = buf;
        *bg = th.accent_soft;
        *fg = th.ok;
    } else if (s->status == ST_FAIL) {
        *text = tr("失败");
        *bg = th.accent_soft;
        *fg = th.danger;
    } else {
        *text = tr("未加载");
        *bg = th.chip;
        *fg = th.text_dim;
    }
}

/* 提交新源 */
static void src_commit(void)
{
    Source* s;

    if (s_name[0] == 0 || s_url[0] == 0) {
        app_toast(tr("请填写源名称和源地址"), 2);
        return;
    }
    if (app.source_n >= PB_MAX_SOURCES) {
        app_toast(tr("源数量已达上限"), 2);
        return;
    }
    s = &app.sources[app.source_n];
    memset(s, 0, sizeof(*s));
    {
        size_t n = strlen(s_name);
        if (n > sizeof(s->name) - 1) n = sizeof(s->name) - 1;
        memcpy(s->name, s_name, n);
        s->name[n] = 0;
        n = strlen(s_url);
        if (n > sizeof(s->url) - 1) n = sizeof(s->url) - 1;
        memcpy(s->url, s_url, n);
        s->url[n] = 0;
    }
    s->enabled = 1;
    s->builtin = 0;
    s->status = ST_NONE;
    app.source_n++;
    cfg_save();
    app_fetch_source(app.source_n - 1);
    app_toast(tr("已添加插件源"), 1);
    s_modal = 0;
    s_name[0] = 0;
    s_url[0] = 0;
}

/* 添加源弹窗 */
static void src_draw_modal(Ui* u, Gfx* g)
{
    Rect win = app_win();
    Rect card = rect(win.x + (win.w - 520.0f) * 0.5f,
                     win.y + (win.h - 300.0f) * 0.5f, 520.0f, 300.0f);
    Rect r_name;
    Rect r_url;
    Rect r_cancel;
    Rect r_ok;

    ui_begin_modal(u, win);
    gfx_shadow(g, card, th.radius_card, th.shadow_blur, th.shadow);
    gfx_fill(g, card, th.card, th.radius_card);
    gfx_stroke(g, card, th.border, th.radius_card, 1.0f);

    gfx_text(g, rect(card.x + 24.0f, card.y + 22.0f, card.w - 48.0f, 26.0f),
             tr("添加插件源"), th.text, 18.0f * th.font_scale, 700, ALIGN_LEFT, VALIGN_MIDDLE);

    gfx_text(g, rect(card.x + 24.0f, card.y + 64.0f, card.w - 48.0f, 18.0f),
             tr("源名称"), th.text_dim, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    r_name = rect(card.x + 24.0f, card.y + 84.0f, card.w - 48.0f, 40.0f);
    ui_textfield(u, "src_add_name", r_name, tr("例如：我的插件源"), s_name, (int)sizeof(s_name));

    gfx_text(g, rect(card.x + 24.0f, card.y + 136.0f, card.w - 48.0f, 18.0f),
             tr("源地址"), th.text_dim, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    r_url = rect(card.x + 24.0f, card.y + 156.0f, card.w - 48.0f, 40.0f);
    ui_textfield(u, "src_add_url", r_url, tr("https://example.com/plugins.json"),
                 s_url, (int)sizeof(s_url));

    r_cancel = rect(card.x + card.w - 24.0f - 120.0f - 10.0f - 100.0f,
                    card.y + card.h - 24.0f - 38.0f, 100.0f, 38.0f);
    r_ok = rect(card.x + card.w - 24.0f - 120.0f, card.y + card.h - 24.0f - 38.0f,
                120.0f, 38.0f);

    if (ui_button(u, "src_add_cancel", r_cancel, tr("取消"), BTN_SOFT)) {
        s_modal = 0;
        s_name[0] = 0;
        s_url[0] = 0;
    }
    if (ui_button(u, "src_add_ok", r_ok, tr("添加"), BTN_PRIMARY)) src_commit();
    ui_end_modal(u);
}

/* 空状态 */
static void src_empty(Ui* u, Gfx* g, Rect body)
{
    float cx = body.x + body.w * 0.5f;
    float cy = body.y + body.h * 0.5f - 46.0f;
    Rect icon_box = rect(cx - 36.0f, cy - 36.0f, 72.0f, 72.0f);

    gfx_fill(g, icon_box, th.accent_soft, th.radius_card);
    gfx_icon(g, ICON_GLOBE, rect_inset(icon_box, 20.0f), th.accent);
    gfx_text(g, rect(body.x, cy + 46.0f, body.w, 26.0f), tr("还没有插件源"),
             th.text, 16.0f * th.font_scale, 700, ALIGN_CENTER, VALIGN_MIDDLE);
    gfx_text(g, rect(body.x, cy + 72.0f, body.w, 20.0f), tr("添加一个插件源后即可浏览市场"),
             th.text_dim, 12.0f * th.font_scale, 400, ALIGN_CENTER, VALIGN_MIDDLE);
    if (ui_button(u, "src_empty_add", rect(cx - 80.0f, cy + 100.0f, 160.0f, 40.0f),
                  tr("添加源"), BTN_PRIMARY)) {
        s_modal = 1;
    }
}

void view_sources(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect body = app_body();
    Rect view;
    float top_h = 44.0f;
    float foot_h = 20.0f;
    float gap = 14.0f;
    float content_h;
    float view_h;
    float wheel;
    float list_right;
    int i;
    int del = -1;
    int enabled = 0;

    if (body.w < 200.0f || body.h < 140.0f) return;

    for (i = 0; i < app.source_n; i++) {
        if (app.sources[i].enabled) enabled++;
    }

    /* 顶部说明与按钮 */
    gfx_text(g, rect(body.x, body.y, body.w - 270.0f, 22.0f), tr("插件源"),
             th.text, 16.0f * th.font_scale, 700, ALIGN_LEFT, VALIGN_MIDDLE);
    {
        char sub[128];
        snprintf(sub, sizeof(sub), "%s %d %s，%s %d %s", tr("共"), app.source_n, tr("个源"),
                 tr("启用"), enabled, tr("个"));
        gfx_text(g, rect(body.x, body.y + 22.0f, body.w - 270.0f, 18.0f), sub,
                 th.text_dim, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    }
    if (ui_button(u, "src_add", rect(body.x + body.w - 130.0f, body.y + 2.0f, 130.0f, 40.0f),
                  tr("添加源"), BTN_PRIMARY)) {
        s_modal = 1;
    }
    if (ui_button(u, "src_refresh", rect(body.x + body.w - 130.0f - 10.0f - 100.0f,
                                         body.y + 2.0f, 100.0f, 40.0f),
                  tr("刷新"), BTN_SOFT)) {
        app_fetch_all_sources();
    }

    /* 列表与滚动 */
    view = rect(body.x, body.y + top_h + gap, body.w, body.h - top_h - gap - foot_h);
    view_h = view.h;
    content_h = app.source_n > 0
        ? (float)app.source_n * SRC_CARD_H + (float)(app.source_n - 1) * SRC_CARD_GAP
        : 0.0f;

    wheel = ui_wheel_delta(u, body);
    if (wheel != 0.0f) app.scroll_sources -= wheel * 48.0f;
    app.scroll_sources = src_clamp(app.scroll_sources, 0.0f,
                                   content_h > view_h ? content_h - view_h : 0.0f);

    if (content_h > view_h) {
        Rect track = rect(body.x + body.w - 12.0f, view.y, 10.0f, view.h);
        app.scroll_sources = src_clamp(
            ui_scrollbar(u, "scroll_sources", track, content_h, view_h, app.scroll_sources),
            0.0f, content_h - view_h);
    }

    if (app.source_n == 0) {
        src_empty(u, g, body);
    } else {
        /* 列表裁剪在内容区内 */
        gfx_push_clip(g, view);
        list_right = view.x + view.w - (content_h > view_h ? 18.0f : 0.0f);
        for (i = 0; i < app.source_n; i++) {
            Source* s = &app.sources[i];
            Rect card;
            Rect icon_box;
            Rect name_r;
            Rect url_r;
            Rect r_tog;
            Rect r_del;
            char key[48];
            char stbuf[64];
            const char* st_text = "";
            uint32_t st_bg = th.chip;
            uint32_t st_fg = th.text_dim;
            float x0;
            float avail;
            float chip_w;
            float name_w;
            float right;

            card = rect(view.x, view.y - app.scroll_sources + (float)i * (SRC_CARD_H + SRC_CARD_GAP),
                        list_right - view.x, SRC_CARD_H);
            if (card.y + card.h < view.y || card.y > view.y + view.h) continue;

            /* ui_card 自带底、阴影与描边 */
            snprintf(key, sizeof(key), "src_card_%d", i);
            ui_card(u, key, card);

            icon_box = rect(card.x + SRC_PAD, card.y + 22.0f, 44.0f, 44.0f);
            gfx_fill(g, icon_box, th.accent_soft, th.radius_btn);
            gfx_icon(g, ICON_GLOBE, rect_inset(icon_box, 11.0f), th.accent);

            right = card.x + card.w - SRC_PAD;
            r_tog = rect(right - 46.0f, card.y + 31.0f, 46.0f, 26.0f);
            right -= 46.0f + 8.0f;
            r_del = rect(right - 32.0f, card.y + 28.0f, 32.0f, 32.0f);

            x0 = icon_box.x + icon_box.w + 16.0f;
            avail = (s->builtin ? r_tog.x : r_del.x) - 16.0f - x0;
            if (avail < 90.0f) avail = 90.0f;

            src_status(s, &st_text, &st_bg, &st_fg, stbuf, (int)sizeof(stbuf));
            chip_w = gfx_text_width(g, st_text, 12.0f * th.font_scale, 500) + 20.0f;
            name_w = avail - chip_w - 10.0f;
            if (name_w < 40.0f) name_w = 40.0f;
            name_r = rect(x0, card.y + 16.0f, name_w, 22.0f);
            gfx_text_ellipsis(g, name_r, s->name, th.text, 15.0f * th.font_scale, 700, ALIGN_LEFT);
            src_chip(g, rect(x0 + name_w + 8.0f, card.y + 17.0f, chip_w, 20.0f),
                     st_text, st_bg, st_fg);

            url_r = rect(x0, card.y + 48.0f, avail, 18.0f);
            gfx_text_ellipsis(g, url_r, s->url, th.text_dim,
                              12.0f * th.font_scale, 400, ALIGN_LEFT);

            if (s->builtin) {
                src_chip(g, rect(card.x + card.w - SRC_PAD - 40.0f - 46.0f - 8.0f,
                                 card.y + 6.0f, 40.0f, 18.0f),
                         tr("内置"), th.chip, th.text_faint);
            }

            snprintf(key, sizeof(key), "src_en_%d", i);
            if (ui_toggle(u, key, r_tog, &s->enabled)) {
                cfg_save();
                app_fetch_all_sources();
            }

            if (!s->builtin) {
                snprintf(key, sizeof(key), "src_del_%d", i);
                if (ui_icon_button(u, key, r_del, ICON_TRASH, BTN_GHOST)) {
                    del = i;
                    break;   /* 数组会前移，本帧不再绘制 */
                }
            }
        }
        gfx_pop_clip(g);
    }

    /* 失败提示 */
    {
        int failed = 0;
        for (i = 0; i < app.source_n; i++) {
            if (app.sources[i].status == ST_FAIL) failed++;
        }
        if (failed > 0) {
            char warn[128];
            snprintf(warn, sizeof(warn), "%s %d %s", tr("有"), failed,
                     tr("个源加载失败，可点刷新重试"));
            gfx_text(g, rect(body.x, body.y + body.h - foot_h - 18.0f, body.w, 18.0f), warn,
                     th.danger, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
        }
    }

    /* 底部提示 */
    gfx_text(g, rect(body.x, body.y + body.h - foot_h, body.w, foot_h),
             tr("可添加 Modrinth、Hangar、GitHub 或自定义 JSON 源，格式见文档"),
             th.text_faint, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);

    if (del >= 0) app_remove_source(del);
    if (s_modal) src_draw_modal(u, g);
}
