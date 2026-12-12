/* 服务器管理页：添加本地服务器目录、设默认、打开插件目录、删除
 *
 * 页面拿到的是 Ui*，绘制上下文由 ui 层统一提供。
 * 内容区已扣除侧栏、标题栏与内边距，因此这里不再画页面标题。
 * 滚动采用"滚轮改偏移 + 右侧滚动条 + 裁剪区 + 逐行可见性判断"的方式。
 */
#include "common.h"
#include <windows.h>
#include "app.h"
#include "fs.h"

#define SRV_CARD_H    96.0f
#define SRV_CARD_GAP  12.0f
#define SRV_PAD       20.0f

/* 插件数量缓存：同一目录 2 秒内不重复读盘 */
typedef struct {
    char   path[PB_MAX_PATH];
    int    count;
    double stamp;
} CountCache;

static CountCache s_count[PB_MAX_SERVERS];

static float srv_clamp(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* 统计插件目录内 .jar 与 .phar 数量 */
static int server_plugin_count(const Server* s, int idx)
{
    CountCache* c;
    VecStr list;

    if (idx < 0 || idx >= PB_MAX_SERVERS) return 0;
    c = &s_count[idx];
    if (c->path[0] && strcmp(c->path, s->plugin_dir) == 0 && app.now - c->stamp < 2.0) {
        return c->count;
    }
    vecstr_init(&list);
    fs_list_dir(s->plugin_dir, "jar", &list);
    fs_list_dir(s->plugin_dir, "phar", &list);
    strncpy(c->path, s->plugin_dir, sizeof(c->path) - 1);
    c->path[sizeof(c->path) - 1] = 0;
    c->count = list.n;
    c->stamp = app.now;
    vecstr_free(&list);
    return c->count;
}

/* 胶囊标签 */
static void srv_chip(Gfx* g, Rect r, const char* text, uint32_t bg, uint32_t fg)
{
    gfx_fill(g, r, bg, th.radius_chip);
    gfx_text(g, r, text, fg, 12.0f * th.font_scale, 400, ALIGN_CENTER, VALIGN_MIDDLE);
}

/* 选择目录并添加 */
static void srv_pick(void)
{
    char path[PB_MAX_PATH];
    char msg[240];

    path[0] = 0;
    msg[0] = 0;
    if (!fs_pick_folder(NULL, path, (int)sizeof(path), tr("选择服务器目录"))) return;
    if (app_add_server(path, msg, (int)sizeof(msg))) {
        app_toast(msg[0] ? msg : tr("已添加服务器"), 1);
    } else {
        app_toast(msg[0] ? msg : tr("添加失败"), 3);
    }
}

/* 空状态 */
static void srv_empty(Ui* u, Gfx* g, Rect body)
{
    float cx = body.x + body.w * 0.5f;
    float cy = body.y + body.h * 0.5f - 40.0f;
    Rect icon_box = rect(cx - 36.0f, cy - 36.0f, 72.0f, 72.0f);
    Rect btn = rect(cx - 80.0f, cy + 92.0f, 160.0f, 40.0f);

    gfx_fill(g, icon_box, th.accent_soft, th.radius_card);
    gfx_icon(g, ICON_SERVER, rect_inset(icon_box, 20.0f), th.accent);
    gfx_text(g, rect(body.x, cy + 46.0f, body.w, 26.0f), tr("还没有添加服务器"),
             th.text, 16.0f * th.font_scale, 700, ALIGN_CENTER, VALIGN_MIDDLE);
    gfx_text(g, rect(body.x, cy + 72.0f, body.w, 20.0f), tr("请先添加服务器目录"),
             th.text_dim, 12.0f * th.font_scale, 400, ALIGN_CENTER, VALIGN_MIDDLE);
    if (ui_button(u, "srv_empty_add", btn, tr("添加服务器"), BTN_PRIMARY)) srv_pick();
}

void view_servers(Ui* u)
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

    if (body.w < 200.0f || body.h < 140.0f) return;

    /* 顶部说明与主按钮 */
    gfx_text(g, rect(body.x, body.y, body.w - 170.0f, 22.0f), tr("服务器目录"),
             th.text, 16.0f * th.font_scale, 700, ALIGN_LEFT, VALIGN_MIDDLE);
    {
        char sub[96];
        snprintf(sub, sizeof(sub), "%s %d %s", tr("共"), app.server_n, tr("个服务器"));
        gfx_text(g, rect(body.x, body.y + 22.0f, body.w - 170.0f, 18.0f), sub,
                 th.text_dim, 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    }
    if (ui_button(u, "srv_add", rect(body.x + body.w - 140.0f, body.y + 2.0f, 140.0f, 40.0f),
                  tr("添加服务器"), BTN_PRIMARY)) {
        srv_pick();
    }

    /* 列表区域与滚动 */
    view = rect(body.x, body.y + top_h + gap, body.w, body.h - top_h - gap - foot_h);
    view_h = view.h;
    content_h = app.server_n > 0
        ? (float)app.server_n * SRV_CARD_H + (float)(app.server_n - 1) * SRV_CARD_GAP
        : 0.0f;

    wheel = ui_wheel_delta(u, body);
    if (wheel != 0.0f) app.scroll_servers -= wheel * 48.0f;
    app.scroll_servers = srv_clamp(app.scroll_servers, 0.0f,
                                   content_h > view_h ? content_h - view_h : 0.0f);

    if (content_h > view_h) {
        Rect track = rect(body.x + body.w - 12.0f, view.y, 10.0f, view.h);
        app.scroll_servers = srv_clamp(
            ui_scrollbar(u, "scroll_servers", track, content_h, view_h, app.scroll_servers),
            0.0f, content_h - view_h);
    }

    if (app.server_n == 0) {
        srv_empty(u, g, body);
    } else {
        /* 列表裁剪在内容区内，滚动时不会画到区域外 */
        gfx_push_clip(g, view);
        list_right = view.x + view.w - (content_h > view_h ? 18.0f : 0.0f);
        for (i = 0; i < app.server_n; i++) {
            const Server* s = &app.servers[i];
            Rect card;
            Rect icon_box;
            Rect name_r;
            Rect path_r;
            Rect count_r;
            Rect r_del;
            Rect r_open;
            Rect r_def;
            char key[48];
            const char* kind;
            float x0;
            float right;
            float avail;
            float chip_w;
            float name_w;

            card = rect(view.x, view.y - app.scroll_servers + (float)i * (SRV_CARD_H + SRV_CARD_GAP),
                        list_right - view.x, SRV_CARD_H);
            /* 只绘制落在内容区内的行，避免多余绘制 */
            if (card.y + card.h < view.y || card.y > view.y + view.h) continue;

            /* ui_card 自带底、阴影与描边 */
            snprintf(key, sizeof(key), "srv_card_%d", i);
            ui_card(u, key, card);

            /* 左侧图标 */
            icon_box = rect(card.x + SRV_PAD, card.y + 24.0f, 48.0f, 48.0f);
            gfx_fill(g, icon_box, th.accent_soft, th.radius_btn);
            gfx_icon(g, ICON_SERVER, rect_inset(icon_box, 12.0f), th.accent);

            /* 右侧操作：删除、打开目录、设为默认 */
            right = card.x + card.w - SRV_PAD;
            r_del = rect(right - 32.0f, card.y + 32.0f, 32.0f, 32.0f);
            right -= 32.0f + 8.0f;
            r_open = rect(right - 32.0f, card.y + 32.0f, 32.0f, 32.0f);
            right -= 32.0f + 12.0f;
            r_def = rect(right - 84.0f, card.y + 33.0f, 84.0f, 30.0f);

            x0 = icon_box.x + icon_box.w + 16.0f;
            avail = r_def.x - 16.0f - x0;
            if (avail < 80.0f) avail = 80.0f;

            /* 第一行：名称 + 类型胶囊 */
            kind = (s->kind == SRV_BEDROCK) ? tr("基岩版") : tr("Java 版");
            chip_w = gfx_text_width(g, kind, 12.0f * th.font_scale, 500) + 20.0f;
            name_w = avail - chip_w - 10.0f;
            if (name_w < 40.0f) name_w = 40.0f;
            name_r = rect(x0, card.y + 18.0f, name_w, 22.0f);
            gfx_text_ellipsis(g, name_r, s->name, th.text, 16.0f * th.font_scale, 700, ALIGN_LEFT);
            srv_chip(g, rect(x0 + name_w + 8.0f, card.y + 20.0f, chip_w, 20.0f),
                     kind, th.accent_soft, th.accent);

            /* 第二行：插件目录 */
            path_r = rect(x0, card.y + 46.0f, avail, 18.0f);
            gfx_text_ellipsis(g, path_r, s->plugin_dir[0] ? s->plugin_dir : s->path,
                              th.text_dim, 12.0f * th.font_scale, 400, ALIGN_LEFT);

            /* 第三行：插件数量 */
            {
                char cnt[64];
                snprintf(cnt, sizeof(cnt), "%d %s", server_plugin_count(s, i), tr("个插件"));
                count_r = rect(x0, card.y + 68.0f, avail, 16.0f);
                gfx_text(g, count_r, cnt, th.text_faint, 12.0f * th.font_scale, 400,
                         ALIGN_LEFT, VALIGN_MIDDLE);
            }

            /* 右侧控件 */
            if (s->is_default) {
                srv_chip(g, r_def, tr("默认"), th.chip, th.text_dim);
            } else {
                snprintf(key, sizeof(key), "srv_def_%d", i);
                if (ui_button(u, key, r_def, tr("设为默认"), BTN_SOFT)) app_set_default(i);
            }

            snprintf(key, sizeof(key), "srv_open_%d", i);
            if (ui_icon_button(u, key, r_open, ICON_FOLDER, BTN_SOFT)) {
                fs_open_folder(s->plugin_dir[0] ? s->plugin_dir : s->path);
            }

            snprintf(key, sizeof(key), "srv_del_%d", i);
            if (ui_icon_button(u, key, r_del, ICON_TRASH, BTN_GHOST)) {
                app_remove_server(i);
                break;   /* 数组前移，本帧不再继续绘制 */
            }
        }
        gfx_pop_clip(g);
    }

    /* 底部提示 */
    gfx_text(g, rect(body.x, body.y + body.h - foot_h, body.w, foot_h),
             tr("支持把服务器文件夹直接拖进窗口"), th.text_faint,
             12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
}
