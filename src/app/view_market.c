/* 插件市场页面 */
#include <windows.h>
#include "app.h"
#include "i18n.h"

static int match_query(const Plugin* p, const char* q)
{
    char needle[128];
    int i;
    if (!q || !q[0]) return 1;
    for (i = 0; q[i] && i < (int)sizeof(needle) - 1; i++) {
        char c = q[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        needle[i] = c;
    }
    needle[i] = 0;
    {
        char hay[900];
        int n = 0;
        const char* parts[3];
        int k;
        parts[0] = p->name;
        parts[1] = p->author;
        parts[2] = p->desc;
        for (k = 0; k < 3; k++) {
            const char* s = parts[k];
            int j;
            for (j = 0; s[j] && n < (int)sizeof(hay) - 1; j++) {
                char c = s[j];
                if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                hay[n++] = c;
            }
            hay[n++] = ' ';
        }
        hay[n] = 0;
        return strstr(hay, needle) != NULL;
    }
}

static int cmp_plugin_name(const void* a, const void* b)
{
    int ia = *(const int*)a;
    int ib = *(const int*)b;
    return strcmp(app.plugins[ia].name, app.plugins[ib].name);
}

static int order_buf[4096];

static int build_order(void)
{
    int i, n = 0;
    for (i = 0; i < app.plugin_n && n < 4096; i++) {
        Plugin* p = &app.plugins[i];
        if (app.only_installed && p->state == 0) continue;
        if (app.category >= 0) {
            int cnt = 0;
            const char* const* cats = app_categories(&cnt);
            if (app.category < cnt) {
                if (strcmp(p->category, cats[app.category]) != 0) continue;
            }
        }
        if (!match_query(p, app.search)) continue;
        order_buf[n++] = i;
    }
    if (app.sort == 1 && n > 1) qsort(order_buf, (size_t)n, sizeof(int), cmp_plugin_name);
    if (app.sort == 2) {
        int w = 0;
        for (i = 0; i < n; i++) if (app.plugins[order_buf[i]].state > 0) order_buf[w++] = order_buf[i];
        for (i = 0; i < n; i++) if (app.plugins[order_buf[i]].state == 0) order_buf[w++] = order_buf[i];
    }
    return n;
}

void view_market(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect body = app_body();
    float tool_h = 44.0f;
    float grid_y = body.y + tool_h + 12.0f;
    float view_h = body.h - tool_h - 12.0f;
    float card_w = 288.0f;
    float card_h = 164.0f;
    float gap = 16.0f;
    int cols;
    int n;
    int i;
    float content_h;
    float max_scroll;
    char buf[128];
    static const char* sort_items[3];
    int sort_sel = app.sort;
    float x;
    int cat_count = 0;
    const char* const* cats = app_categories(&cat_count);

    /* 首次加载才占满整页；追加加载时保留列表，避免界面像卡死 */
    if (app.loading && app.plugin_n == 0) {
        Rect tip = rect(body.x, body.y + body.h * 0.38f, body.w, 100.0f);
        char buf[160];
        gfx_arc(g, rect(tip.x + tip.w / 2 - 20, tip.y - 34, 40, 40), 0, 300, th.accent, 3.0f);
        snprintf(buf, sizeof(buf), "%s %d %s", tr("正在加载插件源"), app.plugin_n, tr("个插件"));
        gfx_text(g, rect(tip.x, tip.y + 20, tip.w, 24), buf, th.text_dim, 13, 400, ALIGN_CENTER, VALIGN_TOP);
        gfx_text(g, rect(tip.x, tip.y + 46, tip.w, 20), tr("首次加载需要几秒"), th.text_faint, 11, 400, ALIGN_CENTER, VALIGN_TOP);
        return;
    }
    if (app.loading) app_plugin_lock();
    sort_items[0] = tr("默认排序");
    sort_items[1] = tr("按名称");
    sort_items[2] = tr("已安装优先");

    /* 工具条 */
    {
        Rect bar = rect(body.x, body.y, body.w, tool_h);
        float cx = bar.x;
        Rect chip_all = rect(cx, bar.y + 4, 64, 32);
        if (ui_button(u, "cat_all", chip_all, tr("全部"),
                      app.category < 0 ? BTN_SOFT : BTN_GHOST)) {
            app.category = -1;
            app.scroll_market = 0;
        }
        cx += 72;
        for (i = 0; i < cat_count && i < 12; i++) {
            float w = 24.0f + gfx_text_width(g, cats[i], 12, 400);
            Rect chip;
            char key[32];
            if (cx + w > bar.x + bar.w - 470) break;
            chip = rect(cx, bar.y + 4, w, 32);
            snprintf(key, sizeof(key), "cat%d", i);
            if (ui_button(u, key, chip, cats[i], app.category == i ? BTN_SOFT : BTN_GHOST)) {
                app.category = i;
                app.scroll_market = 0;
            }
            cx += w + 8;
        }
        /* 右侧控件 */
        {
            Rect cart = rect(bar.x + bar.w - 132, bar.y + 4, 128, 32);
            snprintf(buf, sizeof(buf), "%s %d", tr("购物车"), app.cart_n);
            if (ui_button(u, "cart_btn", cart, buf, app.cart_n > 0 ? BTN_SOFT : BTN_NORMAL)) {
                app.cart_open = 1;
            }
        }
        {
            Rect ref = rect(bar.x + bar.w - 176, bar.y + 4, 36, 32);
            if (ui_icon_button(u, "market_refresh", ref, ICON_REFRESH, BTN_NORMAL)) {
                app_fetch_all_sources();
            }
        }
        {
            Rect sorts = rect(bar.x + bar.w - 296, bar.y + 4, 112, 32);
            if (ui_dropdown(u, "market_sort", sorts, sort_items, 3, &sort_sel)) {
                app.sort = sort_sel;
            }
        }
        {
            Rect more = rect(bar.x + bar.w - 520, bar.y + 4, 92, 32);
            if (ui_button(u, "market_more", more,
                          app.loading ? tr("加载中") : tr("加载更多"),
                          app.loading ? BTN_DISABLED : BTN_SOFT)) {
                app_fetch_more();
            }
        }
        {
            Rect only = rect(bar.x + bar.w - 420, bar.y + 8, 116, 24);
            ui_checkbox(u, "market_only", only, tr("只看已安装"), &app.only_installed);
        }
    }

    cols = (int)((body.w + gap) / (card_w + gap));
    if (cols < 1) cols = 1;
    n = build_order();
    {
        int rows = (n + cols - 1) / cols;
        content_h = rows > 0 ? rows * (card_h + gap) : 0.0f;
    }
    max_scroll = content_h - view_h;
    if (max_scroll < 0) max_scroll = 0;
    if (app.scroll_market > max_scroll) app.scroll_market = max_scroll;
    if (app.scroll_market < 0) app.scroll_market = 0;
    {
        float w = ui_wheel_delta(u, rect(body.x, grid_y, body.w, view_h));
        if (w != 0) {
            app.scroll_market -= w * 56.0f;
            if (app.scroll_market < 0) app.scroll_market = 0;
            if (app.scroll_market > max_scroll) app.scroll_market = max_scroll;
        }
    }

    /* 滚到底部自动加载下一页 */
    if (!app.loading && n > 0 && content_h > view_h &&
        app.scroll_market + view_h >= content_h - 8.0f) {
        app_fetch_more();
    }
    gfx_push_clip(g, rect(body.x, grid_y, body.w - 14, view_h));
    for (i = 0; i < n; i++) {
        int idx = order_buf[i];
        Plugin* p = &app.plugins[idx];
        int col = i % cols;
        int row = i / cols;
        Rect c = rect(body.x + (float)col * (card_w + gap),
                      grid_y + (float)row * (card_h + gap) - app.scroll_market,
                      card_w, card_h);
        char key[32];
        int hover;
        if (c.y + c.h < grid_y || c.y > grid_y + view_h) continue;
        snprintf(key, sizeof(key), "pcard%d", idx);
        hover = ui_card(u, key, c);
        if (hover) gfx_shadow(g, rect(c.x + 4, c.y + 8, c.w - 8, c.h - 4), (float)th.radius_card, 14, th.shadow);
        gfx_fill(g, c, hover ? th.card_hover : th.card, (float)th.radius_card);
        gfx_stroke(g, c, hover ? th.accent : th.border, (float)th.radius_card, 1.0f);

        {
            Rect ir = rect(c.x + 16, c.y + 16, 38, 38);
            const char* ip = app.show_icons ? app_icon_path(p->icon) : NULL;
            gfx_fill(g, ir, th.accent_soft, 11);
            if (!ip || !gfx_image(g, ip, ir, 11)) {
                gfx_icon(g, ICON_BOX, rect(c.x + 25, c.y + 25, 20, 20), th.accent);
            }
        }

        gfx_text_ellipsis(g, rect(c.x + 64, c.y + 14, c.w - 80, 22), p->name, th.text, 15, 700, ALIGN_LEFT);
        {
            const char* cn = app_plugin_cn(p->name);
            char meta[200];
            if (cn) snprintf(meta, sizeof(meta), "%s · %s", p->author[0] ? p->author : tr("未知作者"), cn);
            else snprintf(meta, sizeof(meta), "%s", p->author[0] ? p->author : tr("未知作者"));
            gfx_text_ellipsis(g, rect(c.x + 64, c.y + 36, c.w - 80, 18), meta,
                              cn ? th.accent : th.text_dim, 11, 400, ALIGN_LEFT);
        }
        {
            char sz[24];
            app_fmt_size(p->size, sz, sizeof(sz));
            gfx_text(g, rect(c.x + 64, c.y + 52, 120, 16), p->version[0] ? p->version : sz,
                     th.text_faint, 10, 400, ALIGN_LEFT, VALIGN_TOP);
        }

        gfx_text_wrap(g, rect(c.x + 16, c.y + 68, c.w - 32, 40),
                      p->desc[0] ? p->desc : tr("暂无描述"), th.text_dim, 11, 400);
        gfx_fill(g, rect(c.x + 16, c.y + 116, c.w - 32, 1), th.divider, 0);
        {
            Rect chip = rect(c.x + 16, c.y + 128, 90, 24);
            if (p->category[0]) {
                gfx_fill(g, chip, th.chip, 8);
                gfx_text_ellipsis(g, rect(chip.x + 8, chip.y, chip.w - 12, chip.h), p->category,
                                  th.text_dim, 10, 400, ALIGN_LEFT);
            }
            if (p->state == 2) {
                gfx_text(g, rect(c.x + 112, c.y + 128, 90, 24), tr("已安装"), th.ok, 10, 600, ALIGN_LEFT, VALIGN_MIDDLE);
            } else if (p->state == 1) {
                gfx_text(g, rect(c.x + 112, c.y + 128, 90, 24), tr("可更新"), th.warn, 10, 600, ALIGN_LEFT, VALIGN_MIDDLE);
            }
        }
        {
            Rect dl = rect(c.x + c.w - 88, c.y + 124, 72, 30);
            Rect ct = rect(c.x + c.w - 124, c.y + 124, 30, 30);
            if (ui_button(u, "pdl", dl, tr("下载"), BTN_PRIMARY)) {
                app_pick_target_server(idx, 0);
            }
            {
                char ck[32];
                snprintf(ck, sizeof(ck), "cartadd%d", idx);
                if (ui_icon_button(u, ck, ct, ICON_CART, BTN_SOFT)) {
                    int j, dup = 0;
                    for (j = 0; j < app.cart_n; j++) if (app.cart[j] == idx) dup = 1;
                    if (!dup && app.cart_n < PB_MAX_CART) {
                        app.cart[app.cart_n++] = idx;
                        app_toast(tr("已加入购物车"), 1);
                    }
                }
            }
        }
        {
            char dk[32];
            snprintf(dk, sizeof(dk), "popen%d", idx);
            if (ui_invisible_button(u, dk, rect(c.x + 8, c.y + 8, c.w - 150, c.h - 16))) {
                app.detail = idx;
            }
        }
    }
    gfx_pop_clip(g);

    if (n == 0) {
        Rect nr = rect(body.x, grid_y + view_h / 2 - 40, body.w, 80);
        if (app.loading) {
            gfx_arc(g, rect(nr.x + nr.w / 2 - 18, nr.y - 10, 36, 36), 0, 280, th.accent, 3.0f);
            snprintf(buf, sizeof(buf), "%s %d", tr("加载中"), app.plugin_n);
            gfx_text(g, rect(nr.x, nr.y + 34, nr.w, 22), buf, th.text_dim, 13, 400, ALIGN_CENTER, VALIGN_TOP);
        } else if (app.plugin_n == 0) {
            gfx_icon(g, ICON_STORE, rect(nr.x + nr.w / 2 - 22, nr.y - 10, 44, 44), th.text_faint);
            gfx_text(g, rect(nr.x, nr.y + 40, nr.w, 22), tr("暂无插件"), th.text_faint, 13, 400, ALIGN_CENTER, VALIGN_TOP);
            gfx_text(g, rect(nr.x, nr.y + 64, nr.w, 22), tr("请检查插件源或点击刷新"), th.text_faint, 12, 400, ALIGN_CENTER, VALIGN_TOP);
        } else {
            gfx_text(g, rect(nr.x, nr.y + 20, nr.w, 24), tr("没有匹配的插件"), th.text_faint, 14, 400, ALIGN_CENTER, VALIGN_TOP);
        }
    }
    if (content_h > view_h) {
        app.scroll_market = ui_scrollbar(u, "market_scroll",
                                         rect(body.x + body.w - 10, grid_y, 10, view_h),
                                         content_h, view_h, app.scroll_market);
    }
    if (app.loading) app_plugin_unlock();
    (void)x;
}
