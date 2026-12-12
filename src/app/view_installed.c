/* 已安装插件页：按服务器分组列出已装插件，检查更新与一键更新 */
#include "common.h"
#include <windows.h>
#include "app.h"
#include "fs.h"

#define INST_ROW_H     72.0f
#define INST_ROW_GAP   10.0f
#define INST_HEAD_H    28.0f
#define INST_GROUP_GAP 18.0f
#define INST_PAD       16.0f

static float inst_clamp(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void inst_chip(Gfx* g, Rect r, const char* text, uint32_t bg, uint32_t fg)
{
    gfx_fill(g, r, bg, th.radius_chip);
    gfx_text_ellipsis(g, rect_inset4(r, 10.0f, 0.0f, 10.0f, 0.0f), text, fg,
                      12.0f * th.font_scale, 400, ALIGN_CENTER);
}

/* 分组编号，-1 表示找不到对应服务器的本地插件 */
static int inst_group(const InstalledItem* it)
{
    if (it->server >= 0 && it->server < app.server_n) return it->server;
    return -1;
}

static const char* inst_group_name(int gid)
{
    if (gid < 0) return tr("本地文件");
    return app_server_label(gid);
}

/* 打开文件所在目录 */
static void inst_open_dir(const InstalledItem* it)
{
    char dir[PB_MAX_PATH];
    const char* p;

    if (it->server >= 0 && it->server < app.server_n) {
        const Server* s = &app.servers[it->server];
        fs_open_folder(s->plugin_dir[0] ? s->plugin_dir : s->path);
        return;
    }
    strncpy(dir, it->file, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = 0;
    p = strrchr(dir, '\\');
    if (!p) p = strrchr(dir, '/');
    if (p) dir[p - dir] = 0;
    fs_open_folder(dir);
}

static void inst_empty(Ui* u, Gfx* g, Rect body)
{
    float cx = body.x + body.w * 0.5f;
    float cy = body.y + body.h * 0.5f - 46.0f;
    Rect icon_box = rect(cx - 36.0f, cy - 36.0f, 72.0f, 72.0f);

    gfx_fill(g, icon_box, th.accent_soft, th.radius_card);
    gfx_icon(g, ICON_BOX, rect_inset(icon_box, 20.0f), th.accent);
    gfx_text(g, rect(body.x, cy + 46.0f, body.w, 26.0f), tr("还没有安装插件"),
             th.text, 16.0f * th.font_scale, 700, ALIGN_CENTER, VALIGN_MIDDLE);
    gfx_text(g, rect(body.x, cy + 72.0f, body.w, 20.0f), tr("去市场挑选插件并安装到服务器"),
             th.text_dim, 12.0f * th.font_scale, 400, ALIGN_CENTER, VALIGN_MIDDLE);
    if (ui_button(u, "inst_empty_market", rect(cx - 80.0f, cy + 100.0f, 160.0f, 40.0f),
                  tr("去市场"), BTN_PRIMARY)) {
        app.page = PAGE_MARKET;
    }
}

void view_installed(Ui* u)
{
    Gfx* g = ui_gfx(u);
    Rect body = app_body();
    Rect view;
    float top_h = 44.0f;
    float foot_h = 20.0f;
    float gap = 14.0f;
    float content_h = 0.0f;
    float view_h;
    float wheel;
    float list_right;
    float cursor = 0.0f;
    int updates = 0;
    int i;
    int gi;

    if (body.w < 200.0f || body.h < 140.0f) return;

    for (i = 0; i < app.installed_n; i++) {
        if (app.installed[i].update) updates++;
    }

    /* 页面标题已由顶栏绘制，这里只放操作按钮 */
    if (ui_button(u, "inst_check", rect(body.x + body.w - 130.0f, body.y + 2.0f, 130.0f, 40.0f),
                  tr("一键更新"), updates > 0 ? BTN_PRIMARY : BTN_DISABLED)) {
        if (updates > 0) app_update_all();
    }
    if (ui_button(u, "inst_refresh", rect(body.x + body.w - 130.0f - 10.0f - 110.0f,
                                          body.y + 2.0f, 110.0f, 40.0f),
                  tr("检查更新"), BTN_SOFT)) {
        app_check_updates();
    }
    if (ui_button(u, "inst_repair", rect(body.x + body.w - 130.0f - 10.0f - 110.0f - 10.0f - 120.0f,
                                         body.y + 2.0f, 120.0f, 40.0f),
                  tr("一键修复"), updates > 0 ? BTN_PRIMARY : BTN_SOFT)) {
        app_repair_installed();
    }

    /* 内容高度：按服务器分组计算 */
    for (gi = 0; gi <= app.server_n; gi++) {
        int gid = (gi < app.server_n) ? gi : -1;
        int cnt = 0;
        for (i = 0; i < app.installed_n; i++) {
            if (inst_group(&app.installed[i]) == gid) cnt++;
        }
        if (cnt == 0) continue;
        if (content_h > 0.0f) content_h += INST_GROUP_GAP;
        content_h += INST_HEAD_H;
        content_h += (float)cnt * INST_ROW_H + (float)(cnt - 1) * INST_ROW_GAP;
    }

    view = rect(body.x, body.y + top_h + gap, body.w, body.h - top_h - gap - foot_h);
    view_h = view.h;

    wheel = ui_wheel_delta(u, body);
    if (wheel != 0.0f) app.scroll_installed -= wheel * 48.0f;
    app.scroll_installed = inst_clamp(app.scroll_installed, 0.0f,
                                      content_h > view_h ? content_h - view_h : 0.0f);

    if (content_h > view_h) {
        Rect track = rect(body.x + body.w - 12.0f, view.y, 10.0f, view.h);
        app.scroll_installed = inst_clamp(
            ui_scrollbar(u, "scroll_installed", track, content_h, view_h, app.scroll_installed),
            0.0f, content_h - view_h);
    }

    if (app.installed_n == 0) {
        inst_empty(u, g, body);
    } else {
        /* 列表裁剪在内容区内 */
        gfx_push_clip(g, view);
        list_right = view.x + view.w - (content_h > view_h ? 18.0f : 0.0f);
        for (gi = 0; gi <= app.server_n; gi++) {
            int gid = (gi < app.server_n) ? gi : -1;
            int cnt = 0;

            for (i = 0; i < app.installed_n; i++) {
                if (inst_group(&app.installed[i]) == gid) cnt++;
            }
            if (cnt == 0) continue;

            if (cursor > 0.0f) cursor += INST_GROUP_GAP;

            /* 分组标题 */
            {
                float hy = view.y - app.scroll_installed + cursor;
                if (!(hy + INST_HEAD_H < view.y || hy > view.y + view.h)) {
                    char gtitle[128];
                    snprintf(gtitle, sizeof(gtitle), "%s · %d %s", inst_group_name(gid), cnt, tr("个"));
                    gfx_text(g, rect(view.x, hy, list_right - view.x, INST_HEAD_H), gtitle,
                             th.text_dim, 13.0f * th.font_scale, 700, ALIGN_LEFT, VALIGN_MIDDLE);
                    gfx_line(g, view.x, hy + INST_HEAD_H - 1.0f,
                             list_right - 8.0f, hy + INST_HEAD_H - 1.0f, th.divider, 1.0f);
                }
            }
            cursor += INST_HEAD_H;

            for (i = 0; i < app.installed_n; i++) {
                const InstalledItem* it = &app.installed[i];
                Rect row;
                Rect icon_box;
                Rect name_r;
                Rect ver_r;
                Rect r_open;
    Rect r_lock;
                Rect r_upd;
                Rect chip;
                char key[48];
                const char* sn;
                float chip_w;
                float x0;
                float right;
                float avail;
                float ry;

                if (inst_group(it) != gid) continue;

                ry = view.y - app.scroll_installed + cursor;
                row = rect(view.x, ry, list_right - view.x, INST_ROW_H);
                cursor += INST_ROW_H + INST_ROW_GAP;

                /* 只绘制落在内容区内的行 */
                if (row.y + row.h < view.y || row.y > view.y + view.h) continue;

                /* ui_card 自带底、阴影与描边 */
                snprintf(key, sizeof(key), "inst_card_%d", i);
                ui_card(u, key, row);

                icon_box = rect(row.x + INST_PAD, row.y + 16.0f, 40.0f, 40.0f);
                gfx_fill(g, icon_box, th.accent_soft, th.radius_btn);
                gfx_icon(g, ICON_BOX, rect_inset(icon_box, 10.0f), th.accent);

                /* 右侧：服务器标签、更新按钮、打开目录 */
                sn = (gid < 0) ? tr("本地文件") : app_server_label(gid);
                chip_w = gfx_text_width(g, sn, 12.0f * th.font_scale, 400) + 24.0f;
                if (chip_w > 150.0f) chip_w = 150.0f;

                right = row.x + row.w - INST_PAD;
                r_open = rect(right - 32.0f, row.y + 20.0f, 32.0f, 32.0f);
                right -= 32.0f + 8.0f;
                r_lock = rect(right - 32.0f, row.y + 20.0f, 32.0f, 32.0f);
                right -= 32.0f + 8.0f;
                r_upd = rect(right - 84.0f, row.y + 21.0f, 84.0f, 30.0f);
                if (it->update) {
                    right -= 84.0f + 8.0f;
                }
                chip = rect(right - chip_w, row.y + 26.0f, chip_w, 20.0f);

                x0 = icon_box.x + icon_box.w + 14.0f;
                avail = chip.x - 12.0f - x0;
                if (avail < 80.0f) avail = 80.0f;

                name_r = rect(x0, row.y + 15.0f, avail, 20.0f);
                gfx_text_ellipsis(g, name_r, it->name, th.text,
                                  15.0f * th.font_scale, 600, ALIGN_LEFT);
                ver_r = rect(x0, row.y + 39.0f, avail, 16.0f);
                if (it->update && it->plugin >= 0 && it->plugin < app.plugin_n) {
                    char vbuf[120];
                    snprintf(vbuf, sizeof(vbuf), "%s → %s",
                             it->version[0] ? it->version : tr("未知版本"),
                             app.plugins[it->plugin].version);
                    gfx_text_ellipsis(g, ver_r, vbuf, th.warn,
                                      12.0f * th.font_scale, 600, ALIGN_LEFT);
                } else {
                    gfx_text_ellipsis(g, ver_r, it->version[0] ? it->version : tr("未知版本"),
                                      th.text_dim, 12.0f * th.font_scale, 400, ALIGN_LEFT);
                }

                inst_chip(g, chip, sn, th.chip, th.text_dim);

                if (it->update) {
                    snprintf(key, sizeof(key), "inst_upd_%d", i);
                    if (ui_button(u, key, r_upd, tr("更新"), BTN_PRIMARY)) {
                        if (it->plugin >= 0 && it->plugin < app.plugin_n) {
                            app_update_plugin(it->plugin);
                        } else {
                            app_toast(tr("本地插件没有可更新的来源"), 2);
                        }
                    }
                }

                snprintf(key, sizeof(key), "inst_lock_%d", i);
                if (ui_icon_button(u, key, r_lock, ICON_LOCK,
                                   app_is_locked(it->file) ? BTN_SOFT : BTN_GHOST)) {
                    app_toggle_lock(it->file);
                }

                snprintf(key, sizeof(key), "inst_open_%d", i);
                if (ui_icon_button(u, key, r_open, ICON_FOLDER, BTN_SOFT)) inst_open_dir(it);
            }
        }
        gfx_pop_clip(g);
    }

    /* 底部状态提示 */
    {
        char foot[128];
        if (updates > 0) {
            snprintf(foot, sizeof(foot), "%s %d %s", tr("有"), updates, tr("个插件可更新"));
        } else {
            snprintf(foot, sizeof(foot), "%s", tr("插件安装在对应服务器的插件目录中"));
        }
        gfx_text(g, rect(body.x, body.y + body.h - foot_h, body.w, foot_h), foot,
                 updates > 0 ? th.ok : th.text_faint,
                 12.0f * th.font_scale, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    }
}
