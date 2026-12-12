/* 窗口外壳：标题栏、侧栏、顶栏、提示、弹层与声明页 */
#include <windows.h>
#include <shellapi.h>
#include "app.h"
#include "fs.h"
#include "i18n.h"

extern HWND g_hwnd;

Rect app_win(void)
{
    float w = 1180.0f, h = 780.0f;
    pb_view_size(&w, &h);
    return rect(0, 0, w, h);
}

Rect app_body(void)
{
    Rect win = app_win();
    float x = PB_SIDEBAR_W + 24.0f;
    float y = PB_TITLEBAR_H + PB_TOPBAR_H + 6.0f;
    return rect(x, y, win.w - x - 24.0f, win.h - y - 18.0f);
}

static uint32_t with_alpha(uint32_t c, float a)
{
    uint32_t al = (c >> 24) & 0xFFu;
    uint32_t na = (uint32_t)((float)al * a);
    if (na > 255u) na = 255u;
    return (na << 24) | (c & 0x00FFFFFFu);
}

static const char* page_title(int p)
{
    switch (p) {
    case PAGE_MARKET:    return tr("市场");
    case PAGE_INSTALLED: return tr("已安装");
    case PAGE_SERVERS:   return tr("服务器");
    case PAGE_SOURCES:   return tr("源");
    case PAGE_SETTINGS:  return tr("设置");
    default: return PB_APP_NAME;
    }
}

static void page_subtitle(int p, char* out, int cap)
{
    switch (p) {
    case PAGE_MARKET:
        snprintf(out, (size_t)cap, "%d %s", app.plugin_n, tr("个插件"));
        break;
    case PAGE_INSTALLED:
        snprintf(out, (size_t)cap, "%d %s · %d %s", app.installed_n, tr("个插件"),
                 app.update_count, tr("可更新"));
        break;
    case PAGE_SERVERS:
        snprintf(out, (size_t)cap, "%d %s", app.server_n, tr("个服务器"));
        break;
    case PAGE_SOURCES:
        snprintf(out, (size_t)cap, "%d %s · %d %s", app.source_n, tr("个源"),
                 app_trusted_source_count(), tr("启用"));
        break;
    case PAGE_SETTINGS:
        snprintf(out, (size_t)cap, "%s", PB_VERSION);
        break;
    default:
        out[0] = 0;
        break;
    }
}

void ui_page_title(Ui* u, const char* title, const char* sub, int icon)
{
    Gfx* g = ui_gfx(u);
    Rect body = app_body();
    Rect r = rect(body.x, body.y, body.w, 40);
    if (icon) gfx_icon(g, icon, rect(r.x, r.y + 10, 20, 20), th.accent);
    gfx_text(g, rect(r.x + (icon ? 30 : 0), r.y, r.w - 30, 24), title, th.text, 17, 700, ALIGN_LEFT, VALIGN_TOP);
    if (sub) gfx_text(g, rect(r.x + (icon ? 30 : 0), r.y + 22, r.w - 30, 18), sub, th.text_dim, 12, 400, ALIGN_LEFT, VALIGN_TOP);
}

void app_draw_titlebar(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect win = app_win();
    Rect bar = rect(0, 0, win.w, (float)PB_TITLEBAR_H);
    float bw = 46.0f;
    float bx = win.w - bw * 3.0f;
    int i;
    gfx_fill(g, bar, th.bg, 0);
    gfx_fill(g, rect(0, (float)PB_TITLEBAR_H - 1, win.w, 1), th.divider, 0);

    gfx_gradient_v(g, rect(20, 12, 22, 22), 0xFF6AA8FF, 0xFF2F7BFF, 7);
    gfx_icon(g, ICON_BOX, rect(24, 16, 14, 14), 0xFFFFFFFFu);
    gfx_text(g, rect(50, 0, 260, (float)PB_TITLEBAR_H), "PluginBox", th.text, 14, 700, ALIGN_LEFT, VALIGN_MIDDLE);
    gfx_text(g, rect(126, 0, 160, (float)PB_TITLEBAR_H), PB_APP_CN, th.text_faint, 12, 400, ALIGN_LEFT, VALIGN_MIDDLE);

    for (i = 0; i < 3; i++) {
        char key[24];
        Rect r = rect(bx + bw * i, 6, bw, 34);
        int clicked;
        int hover;
        snprintf(key, sizeof(key), "wbtn%d", i);
        clicked = ui_invisible_button(u, key, r);
        hover = ui_hovered(u, key);
        if (i == 2) {
            if (hover) gfx_fill(g, r, 0xFFE5484Du, 8);
            gfx_icon(g, ICON_CLOSE, rect(r.x + 15, r.y + 11, 14, 14), hover ? 0xFFFFFFFFu : th.text_dim);
            if (clicked) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
        } else if (i == 1) {
            if (hover) gfx_fill(g, r, th.chip, 8);
            gfx_icon(g, IsZoomed(g_hwnd) ? ICON_RESTORE : ICON_MAX,
                     rect(r.x + 15, r.y + 11, 13, 13), th.text_dim);
            if (clicked) ShowWindow(g_hwnd, IsZoomed(g_hwnd) ? SW_RESTORE : SW_MAXIMIZE);
        } else {
            if (hover) gfx_fill(g, r, th.chip, 8);
            gfx_icon(g, ICON_MIN, rect(r.x + 15, r.y + 12, 13, 13), th.text_dim);
            if (clicked) ShowWindow(g_hwnd, SW_MINIMIZE);
        }
    }
}

void app_draw_sidebar(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect win = app_win();
    Rect side = rect(0, (float)PB_TITLEBAR_H, PB_SIDEBAR_W, win.h - PB_TITLEBAR_H);
    int i;
    static const char* names[5];
    static const int icons[5] = { ICON_STORE, ICON_BOX, ICON_SERVER, ICON_GLOBE, ICON_SETTINGS };
    static const int pages[5] = { PAGE_MARKET, PAGE_INSTALLED, PAGE_SERVERS, PAGE_SOURCES, PAGE_SETTINGS };
    float y = side.y + 18.0f;
    float item_h = 44.0f;

    names[0] = tr("市场");
    names[1] = tr("已安装");
    names[2] = tr("服务器");
    names[3] = tr("源");
    names[4] = tr("设置");

    gfx_fill(g, side, th.side, 0);
    gfx_fill(g, rect(PB_SIDEBAR_W - 1, side.y, 1, side.h), th.divider, 0);

    for (i = 0; i < 5; i++) {
        Rect r = rect(12, y, PB_SIDEBAR_W - 24, item_h);
        Rect ind = rect(r.x, r.y + 13, 3, 18);
        int selected = (app.page == pages[i]);
        int hover;
        char key[32];
        int clicked;
        snprintf(key, sizeof(key), "nav%d", i);
        clicked = ui_invisible_button(u, key, r);
        hover = ui_hovered(u, key);
        if (selected) gfx_fill(g, r, th.accent_soft, 12);
        else if (hover) gfx_fill(g, r, th.chip, 12);
        if (selected) gfx_fill(g, ind, th.accent, 2);
        gfx_icon(g, icons[i], rect(r.x + 14, r.y + 13, 18, 18), selected ? th.accent : th.text_dim);
        gfx_text(g, rect(r.x + 42, r.y, r.w - 50, item_h), names[i],
                 selected ? th.accent : th.text, 14, selected ? 600 : 400, ALIGN_LEFT, VALIGN_MIDDLE);
        if (clicked) {
            if (!selected) {
                app.page = pages[i];
                app.cart_open = 0;
                app.detail = -1;
                app.pick_plugin = -1;
            }
        }
        y += item_h + 4.0f;
    }

    /* 底部信息 */
    y = win.h - 96.0f;
    gfx_text(g, rect(20, y, PB_SIDEBAR_W - 40, 18), PB_VERSION, th.text_faint, 11, 400, ALIGN_LEFT, VALIGN_TOP);
    gfx_text(g, rect(20, y + 18, PB_SIDEBAR_W - 40, 18), PB_AUTHOR, th.text_faint, 11, 400, ALIGN_LEFT, VALIGN_TOP);
    {
        Rect link = rect(20, y + 40, PB_SIDEBAR_W - 40, 18);
        int hover;
        int clicked = ui_invisible_button(u, "repo_link", link);
        hover = ui_hovered(u, "repo_link");
        gfx_text(g, link, "GitHub", hover ? th.accent : th.text_faint, 11, 400, ALIGN_LEFT, VALIGN_TOP);
        if (clicked) {
            ShellExecuteW(NULL, L"open", L"https://github.com/VIPDKL/PluginBox", NULL, NULL, SW_SHOWNORMAL);
        }
    }
}

void app_draw_topbar(Ui* u, const char* title, const char* sub)
{
    Gfx* g = ui_gfx(u);
    Rect win = app_win();
    Rect bar = rect(PB_SIDEBAR_W, (float)PB_TITLEBAR_H, win.w - PB_SIDEBAR_W, (float)PB_TOPBAR_H);
    char subbuf[160];
    (void)title;
    (void)sub;
    gfx_fill(g, bar, th.bg, 0);
    gfx_fill(g, rect(bar.x, bar.y + bar.h - 1, bar.w, 1), th.divider, 0);
    gfx_text(g, rect(bar.x + 24, bar.y + 12, 420, 26), page_title(app.page), th.text, 18, 700, ALIGN_LEFT, VALIGN_TOP);
    page_subtitle(app.page, subbuf, sizeof(subbuf));
    gfx_text(g, rect(bar.x + 24, bar.y + 38, 420, 18), subbuf, th.text_dim, 12, 400, ALIGN_LEFT, VALIGN_TOP);

    if (app.page == PAGE_MARKET) {
        Rect sr = rect(bar.x + bar.w - 24 - 320, bar.y + 14, 320, 36);
        ui_textfield(u, "market_search", sr, tr("搜索插件"), app.search, (int)sizeof(app.search));
        gfx_icon(g, ICON_SEARCH, rect(sr.x + 12, sr.y + 11, 15, 15), th.text_faint);
    } else if (app.page == PAGE_INSTALLED) {
        Rect br = rect(bar.x + bar.w - 24 - 130, bar.y + 16, 130, 34);
        if (ui_button(u, "top_update_all", br, tr("一键更新"),
                      app.update_count > 0 ? BTN_PRIMARY : BTN_DISABLED)) {
            app_update_all();
        }
    } else if (app.page == PAGE_SOURCES) {
        Rect br = rect(bar.x + bar.w - 24 - 110, bar.y + 16, 110, 34);
        if (ui_button(u, "top_refresh", br, tr("刷新"), BTN_SOFT)) app_fetch_all_sources();
    }
}

void app_draw_toasts(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect win = app_win();
    int i;
    float w = 340.0f, h = 56.0f;
    for (i = 0; i < app.toast_n; i++) {
        Toast* t = &app.toasts[i];
        uint32_t accent = th.accent;
        float a = 1.0f;
        Rect r = rect(win.w - 24 - w, win.h - 24 - (h + 10) * (i + 1), w, h);
        if (t->t < 0.18f) a = t->t / 0.18f;
        if (t->life - t->t < 0.35f) a = (t->life - t->t) / 0.35f;
        if (a < 0) a = 0;
        if (t->kind == 1) accent = th.ok;
        else if (t->kind == 2) accent = th.warn;
        else if (t->kind == 3) accent = th.danger;
        gfx_shadow(g, r, 14, 16, with_alpha(th.shadow, a));
        gfx_fill(g, r, with_alpha(th.card, a), 14);
        gfx_stroke(g, r, with_alpha(th.border, a), 14, 1.0f);
        gfx_fill(g, rect(r.x + 1, r.y + 14, 3, h - 28), with_alpha(accent, a), 2);
        gfx_icon(g, t->kind == 3 ? ICON_ALERT : (t->kind == 1 ? ICON_CHECK : ICON_INFO),
                 rect(r.x + 18, r.y + 19, 18, 18), with_alpha(accent, a));
        gfx_text_ellipsis(g, rect(r.x + 46, r.y + 10, w - 66, 18), t->text,
                          with_alpha(th.text, a), 13, 600, ALIGN_LEFT);
        gfx_text_ellipsis(g, rect(r.x + 46, r.y + 30, w - 66, 16), t->text,
                          with_alpha(th.text_dim, a), 11, 400, ALIGN_LEFT);
    }
}

/* 详情弹窗 */
static void draw_detail(Ui* u, Gfx* g, Rect win)
{
    Rect card = rect((win.w - 640) / 2, (win.h - 520) / 2, 640, 520);
    Plugin* p;
    int id = app.detail;
    if (id < 0 || id >= app.plugin_n) { app.detail = -1; return; }
    p = &app.plugins[id];
    gfx_fill(g, win, th.scrim, 0);
    if (ui_click_outside(u, card)) {
        app.detail = -1;
        return;
    }
    gfx_shadow(g, card, (float)th.radius_win, 30, th.shadow);
    gfx_fill(g, card, th.card, (float)th.radius_win);
    gfx_stroke(g, card, th.border, (float)th.radius_win, 1.0f);
    gfx_text(g, rect(card.x + 28, card.y + 24, card.w - 100, 30), p->name, th.text, 20, 700, ALIGN_LEFT, VALIGN_TOP);
    {
        const char* cn = app_plugin_cn(p->name);
        if (cn) {
            gfx_text_ellipsis(g, rect(card.x + 28 + gfx_text_width(g, p->name, 20, 700) + 12,
                                      card.y + 26, 160, 26), cn, th.accent, 13, 600, ALIGN_LEFT);
        }
    }
    {
        char meta[400];
        char sz[32];
        app_fmt_size(p->size, sz, sizeof(sz));
        snprintf(meta, sizeof(meta), "%s %s   %s %s   %s %s   %s", tr("版本"), p->version[0] ? p->version : "-",
                 tr("作者"), p->author[0] ? p->author : "-", tr("大小"), sz, p->category);
        gfx_text_ellipsis(g, rect(card.x + 28, card.y + 60, card.w - 60, 18), meta, th.text_dim, 12, 400, ALIGN_LEFT);
    }
    if (ui_icon_button(u, "detail_close", rect(card.x + card.w - 52, card.y + 18, 34, 34), ICON_CLOSE, BTN_GHOST)) {
        app.detail = -1;
        return;
    }
    gfx_fill(g, rect(card.x + 28, card.y + 88, card.w - 56, 1), th.divider, 0);
    gfx_push_clip(g, rect(card.x + 28, card.y + 100, card.w - 56, 226));
    {
        const char* zh = app.auto_translate ? app_translate_text(p->desc) : NULL;
        if (zh && zh[0]) {
            gfx_text_wrap(g, rect(card.x + 28, card.y + 106, card.w - 56, 108), zh, th.text, 13, 400);
            gfx_text_wrap(g, rect(card.x + 28, card.y + 214, card.w - 56, 108),
                          p->desc[0] ? p->desc : tr("暂无描述"), th.text_faint, 11, 400);
        } else {
            gfx_text_wrap(g, rect(card.x + 28, card.y + 106, card.w - 56, 220),
                          p->desc[0] ? p->desc : tr("暂无描述"), th.text_dim, 13, 400);
            if (app_translate_pending(p->desc)) {
                gfx_text(g, rect(card.x + 28, card.y + 330, card.w - 56, 16),
                         tr("正在翻译描述"), th.accent, 11, 400, ALIGN_LEFT, VALIGN_TOP);
            }
        }
    }
    gfx_pop_clip(g);
    {
        char state[80];
        if (p->state == 2) snprintf(state, sizeof(state), "%s %s", tr("已安装"), p->version);
        else if (p->state == 1) snprintf(state, sizeof(state), "%s", tr("可更新"));
        else snprintf(state, sizeof(state), "%s", "");
        if (p->versions[0]) {
            char vb[380];
            snprintf(vb, sizeof(vb), "%s %s", tr("支持版本"), p->versions);
            gfx_text_ellipsis(g, rect(card.x + 28, card.y + 350, card.w - 56, 16),
                              vb, th.text_dim, 11, 400, ALIGN_LEFT);
        }
        if (state[0]) gfx_text(g, rect(card.x + 28, card.y + 372, card.w - 56, 18), state, th.ok, 12, 600, ALIGN_LEFT, VALIGN_TOP);
    }
    {
        float by = card.y + card.h - 64;
        if (ui_button(u, "detail_install", rect(card.x + 28, by, 140, 40), tr("下载"), BTN_PRIMARY)) {
            app.detail = -1;
            app_pick_target_server(id, 0);
        }
        if (ui_button(u, "detail_cart", rect(card.x + 180, by, 140, 40), tr("加入购物车"), BTN_SOFT)) {
            if (app.cart_n < PB_MAX_CART) {
                app.cart[app.cart_n++] = id;
                app_toast(tr("已加入购物车"), 1);
            }
        }
        if (ui_button(u, "detail_page", rect(card.x + card.w - 168, by, 140, 40), tr("打开项目主页"), BTN_NORMAL)) {
            if (p->page[0]) ShellExecuteW(NULL, L"open", u2w(p->page), NULL, NULL, SW_SHOWNORMAL);
        }
    }
}

/* 选择服务器 */
static void draw_pick_server(Ui* u, Gfx* g, Rect win)
{
    Rect card;
    int i;
    int shown;
    if (app.pick_plugin < 0) return;
    shown = app.server_n > 6 ? 6 : app.server_n;
    card = rect((win.w - 520) / 2, (win.h - (180 + shown * 62)) / 2, 520, 180 + shown * 62);
    gfx_fill(g, win, th.scrim, 0);
    if (ui_click_outside(u, card)) {
        app.pick_plugin = -1;
        return;
    }
    gfx_shadow(g, card, (float)th.radius_win, 30, th.shadow);
    gfx_fill(g, card, th.card, (float)th.radius_win);
    gfx_stroke(g, card, th.border, (float)th.radius_win, 1.0f);
    gfx_text(g, rect(card.x + 26, card.y + 22, card.w - 80, 26), tr("选择服务器"), th.text, 17, 700, ALIGN_LEFT, VALIGN_TOP);
    gfx_text(g, rect(card.x + 26, card.y + 52, card.w - 52, 18), tr("请选择要安装到的服务器"), th.text_dim, 12, 400, ALIGN_LEFT, VALIGN_TOP);
    if (ui_icon_button(u, "pick_close", rect(card.x + card.w - 50, card.y + 16, 32, 32), ICON_CLOSE, BTN_GHOST)) {
        app.pick_plugin = -1;
        return;
    }
    if (app.server_n == 0) {
        gfx_text(g, rect(card.x + 26, card.y + 120, card.w - 52, 24), tr("没有可用服务器"), th.text_faint, 13, 400, ALIGN_CENTER, VALIGN_TOP);
        gfx_text(g, rect(card.x + 26, card.y + 148, card.w - 52, 24), tr("请先添加服务器目录"), th.text_faint, 12, 400, ALIGN_CENTER, VALIGN_TOP);
    }
    for (i = 0; i < shown; i++) {
        Rect r = rect(card.x + 22, card.y + 76 + i * 62, card.w - 44, 54);
        char key[32];
        int clicked;
        snprintf(key, sizeof(key), "picksrv%d", i);
        clicked = ui_invisible_button(u, key, r);
        if (ui_hovered(u, key)) gfx_fill(g, r, th.card_hover, 12);
        else gfx_fill(g, r, th.input_bg, 12);
        gfx_stroke(g, r, th.border, 12, 1.0f);
        gfx_fill(g, rect(r.x + 10, r.y + 11, 32, 32), th.accent_soft, 9);
        gfx_icon(g, ICON_SERVER, rect(r.x + 18, r.y + 19, 16, 16), th.accent);
        gfx_text(g, rect(r.x + 54, r.y + 8, r.w - 70, 20), app.servers[i].name, th.text, 13, 600, ALIGN_LEFT, VALIGN_TOP);
        gfx_text_ellipsis(g, rect(r.x + 54, r.y + 28, r.w - 70, 16),
                          app.servers[i].plugin_dir, th.text_faint, 11, 400, ALIGN_LEFT);
        gfx_text(g, rect(r.x + r.w - 62, r.y + 18, 50, 18),
                 app.servers[i].kind == SRV_BEDROCK ? tr("基岩版") : tr("Java 版"),
                 th.text_dim, 11, 400, ALIGN_RIGHT, VALIGN_TOP);
        if (clicked) {
            int pid = app.pick_plugin;
            app.pick_plugin = -1;
            app_install(pid, i);
        }
    }
}

/* 购物车 */
static void draw_cart(Ui* u, Gfx* g, Rect win)
{
    float pw = 420.0f;
    Rect panel = rect(win.w - pw, (float)PB_TITLEBAR_H, pw, win.h - PB_TITLEBAR_H);
    int i;
    float y;
    if (!app.cart_open) return;
    gfx_fill(g, rect(PB_SIDEBAR_W, PB_TITLEBAR_H, win.w - PB_SIDEBAR_W - pw, win.h - PB_TITLEBAR_H), 0x33000000u, 0);
    if (ui_click_outside(u, panel)) {
        app.cart_open = 0;
        return;
    }
    gfx_shadow(g, panel, 18, 26, th.shadow);
    gfx_fill(g, panel, th.card, 0);
    gfx_fill(g, rect(panel.x, panel.y, 1, panel.h), th.divider, 0);
    {
        char t[80];
        snprintf(t, sizeof(t), "%s (%d)", tr("购物车"), app.cart_n);
        gfx_text(g, rect(panel.x + 24, panel.y + 20, panel.w - 80, 26), t, th.text, 17, 700, ALIGN_LEFT, VALIGN_TOP);
    }
    if (ui_icon_button(u, "cart_close", rect(panel.x + panel.w - 50, panel.y + 14, 32, 32), ICON_CLOSE, BTN_GHOST)) {
        app.cart_open = 0;
        return;
    }
    if (ui_button(u, "cart_clear", rect(panel.x + 24, panel.y + 56, 80, 30), tr("清空"), BTN_GHOST)) {
        app.cart_n = 0;
    }
    y = panel.y + 100;
    if (app.cart_n == 0) {
        gfx_text(g, rect(panel.x, y + 40, panel.w, 24), tr("购物车为空"), th.text_faint, 13, 400, ALIGN_CENTER, VALIGN_TOP);
    }
    for (i = 0; i < app.cart_n; i++) {
        int pid = app.cart[i];
        Rect r = rect(panel.x + 20, y, panel.w - 40, 56);
        char key[32];
        if (pid < 0 || pid >= app.plugin_n) continue;
        snprintf(key, sizeof(key), "cartitem%d", i);
        if (ui_hovered(u, key)) gfx_fill(g, r, th.card_hover, 12);
        else gfx_fill(g, r, th.input_bg, 12);
        gfx_icon(g, ICON_BOX, rect(r.x + 12, r.y + 18, 18, 18), th.accent);
        gfx_text_ellipsis(g, rect(r.x + 42, r.y + 8, r.w - 90, 20), app.plugins[pid].name, th.text, 13, 600, ALIGN_LEFT);
        gfx_text_ellipsis(g, rect(r.x + 42, r.y + 28, r.w - 90, 16), app.plugins[pid].version, th.text_dim, 11, 400, ALIGN_LEFT);
        {
            char delkey[32];
            snprintf(delkey, sizeof(delkey), "cartdel%d", i);
            if (ui_icon_button(u, delkey, rect(r.x + r.w - 40, r.y + 14, 28, 28), ICON_TRASH, BTN_GHOST)) {
                memmove(&app.cart[i], &app.cart[i + 1], sizeof(int) * (size_t)(app.cart_n - i - 1));
                app.cart_n--;
                break;
            }
        }
        y += 62;
    }
    {
        float by = panel.y + panel.h - 130;
        static const char* names[PB_MAX_SERVERS];
        Rect dr = rect(panel.x + 20, by, panel.w - 40, 36);
        int sel = app.cart_server;
        for (i = 0; i < app.server_n; i++) names[i] = app.servers[i].name;
        gfx_text(g, rect(panel.x + 22, by - 22, panel.w - 40, 18), tr("选择服务器"), th.text_dim, 12, 400, ALIGN_LEFT, VALIGN_TOP);
        if (app.server_n > 0) {
            if (sel < 0 || sel >= app.server_n) sel = app.default_server >= 0 ? app.default_server : 0;
            if (ui_dropdown(u, "cart_server", dr, names, app.server_n, &sel)) {
                app.cart_server = sel;
            }
        } else {
            gfx_fill(g, dr, th.input_bg, th.radius_input);
            gfx_stroke(g, dr, th.border, th.radius_input, 1.0f);
            gfx_text(g, rect(dr.x + 12, dr.y, dr.w - 24, dr.h), tr("没有可用服务器"), th.text_faint, 12, 400, ALIGN_LEFT, VALIGN_MIDDLE);
        }
        if (ui_button(u, "cart_install", rect(panel.x + 20, by + 50, panel.w - 40, 42), tr("安装"), BTN_PRIMARY)) {
            if (app.server_n == 0) app_toast(tr("请先添加服务器目录"), 3);
            else app_install_cart();
        }
    }
}

void app_draw_overlays(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect win = app_win();
    char buf[240];
    if (app.cart_open) {
        draw_cart(u, g, win);
        return;
    }
    if (app.pick_plugin >= 0) {
        draw_pick_server(u, g, win);
        return;
    }
    if (app.detail >= 0) draw_detail(u, g, win);
    /* 底部状态 */
    if (app.busy) {
        int i, active = 0;
        float p = 0;
        Rect bar = rect(PB_SIDEBAR_W + 24, win.h - 34, win.w - PB_SIDEBAR_W - 48, 20);
        for (i = 0; i < PB_MAX_JOBS; i++) {
            if (app.jobs[i].active) { active++; p = app.jobs[i].progress; }
        }
        if (active > 0) {
            snprintf(buf, sizeof(buf), "%s %d%%", tr("下载中"), (int)(p * 100));
            gfx_text(g, rect(bar.x, bar.y - 4, 200, 18), buf, th.text_dim, 11, 400, ALIGN_LEFT, VALIGN_TOP);
            ui_progress(u, rect(bar.x, bar.y + 14, bar.w, 4), p, th.accent);
        } else if (app.loading) {
            gfx_text(g, rect(bar.x, bar.y - 4, 300, 18), tr("加载中"), th.text_dim, 11, 400, ALIGN_LEFT, VALIGN_TOP);
            ui_progress(u, rect(bar.x, bar.y + 14, bar.w, 4), 0.35f, th.accent);
        }
    }
}

/* 用户声明 */
void view_decl(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect win = app_win();
    static int agree;
    static float scroll;
    Rect card = rect((win.w - 760) / 2, (win.h - 580) / 2, 760, 580);
    const char* body =
        "PluginBox 是一个开源的 Minecraft 服务器插件下载与管理工具，用于从公开插件源检索插件并安装到你自己的服务器插件目录。\n\n"
        "所有插件均由第三方插件源提供，插件版权归其原作者所有。本工具只负责下载、解包与放置文件，不对插件的内容、安全性、稳定性与兼容性作任何保证。\n\n"
        "请在安装前确认来源可信，并在服务器上做好备份。因使用本工具造成的服务器数据损坏、插件冲突或其他损失，由使用者自行承担。\n\n"
        "本程序以 MIT 协议开源：允许商用、自用与修改，但必须保留原作者署名与协议声明。\n\n"
        "继续使用即表示你已阅读并同意上述内容。";
    gfx_fill(g, win, th.bg, 0);
    gfx_shadow(g, card, (float)th.radius_win, 30, th.shadow);
    gfx_fill(g, card, th.card, (float)th.radius_win);
    gfx_stroke(g, card, th.border, (float)th.radius_win, 1.0f);
    gfx_gradient_v(g, rect(card.x + 32, card.y + 30, 44, 44), 0xFF6AA8FF, 0xFF2F7BFF, 12);
    gfx_icon(g, ICON_BOX, rect(card.x + 43, card.y + 41, 22, 22), 0xFFFFFFFFu);
    gfx_text(g, rect(card.x + 90, card.y + 30, 400, 28), PB_APP_CN, th.text, 21, 700, ALIGN_LEFT, VALIGN_TOP);
    gfx_text(g, rect(card.x + 90, card.y + 58, 400, 18), "PluginBox 1.0.6", th.text_dim, 12, 400, ALIGN_LEFT, VALIGN_TOP);
    gfx_fill(g, rect(card.x + 32, card.y + 96, card.w - 64, 1), th.divider, 0);
    {
        Rect vr = rect(card.x + 32, card.y + 112, card.w - 64, 300);
        float text_h;
        float maxs;
        float w;
        float saved = scroll;
        /* 先在裁剪区内测一次高度，避免把正文画到卡片外面 */
        gfx_push_clip(g, vr);
        scroll = 0;
        text_h = gfx_text_wrap(g, rect(vr.x, vr.y, vr.w - 12, 2000), body, th.text_dim, 13, 400);
        scroll = saved;
        gfx_pop_clip(g);
        maxs = text_h - vr.h;
        gfx_push_clip(g, vr);
        gfx_text_wrap(g, rect(vr.x, vr.y - scroll, vr.w - 12, 2000), body, th.text_dim, 13, 400);
        gfx_pop_clip(g);
        if (maxs < 0) maxs = 0;
        scroll = ui_scrollbar(u, "decl_scroll", rect(vr.x + vr.w - 10, vr.y, 10, vr.h), vr.h + maxs, vr.h, scroll);
        w = ui_wheel_delta(u, vr);
        if (w != 0) scroll -= w * 48.0f;
        if (scroll < 0) scroll = 0;
        if (scroll > maxs) scroll = maxs;
    }
    ui_checkbox(u, "decl_agree", rect(card.x + 32, card.y + 430, 300, 24), tr("我已阅读并同意上述声明"), &agree);
    if (ui_button(u, "decl_ok", rect(card.x + card.w - 32 - 160, card.y + 420, 160, 44), tr("同意并继续"),
                  agree ? BTN_PRIMARY : BTN_DISABLED)) {
        app.declared = 1;
        app.page = PAGE_MARKET;
        cfg_save();
        if (app.plugin_n == 0 && app_trusted_source_count() > 0) app_fetch_all_sources();
    }
    if (ui_button(u, "decl_no", rect(card.x + card.w - 32 - 160 - 112, card.y + 420, 100, 44), tr("不同意"), BTN_GHOST)) {
        app.request_exit = 1;
    }
    gfx_text(g, rect(card.x + 32, card.y + card.h - 30, card.w - 64, 18),
             "MIT License · Copyright (c) 2026 VIPDKL", th.text_faint, 11, 400, ALIGN_LEFT, VALIGN_TOP);
}
