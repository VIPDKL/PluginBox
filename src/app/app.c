/* 应用状态、配置与业务逻辑 */
#include <windows.h>
#include <shellapi.h>
#include <ctype.h>
#include "app.h"
#include "fs.h"
#include "i18n.h"
#include "http.h"
#include "zip.h"

App app;

static CRITICAL_SECTION g_lock;
static int   g_lock_ready;
static int name_like(const char* a, const char* b);
static volatile LONG g_fetch_left;
static volatile LONG g_install_left;
static int   g_initialized;

/* 内置源表 */
static const BuiltinSource k_builtin[] = {
    { "Modrinth Paper",   "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%2C%5B%22categories%3Apaper%22%5D%5D", "modrinth" },
    { "Modrinth Spigot",  "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%2C%5B%22categories%3Aspigot%22%5D%5D", "modrinth" },
    { "Modrinth Purpur",  "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%2C%5B%22categories%3Apurpur%22%5D%5D", "modrinth" },
    { "Modrinth Folia",   "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%2C%5B%22categories%3Afolia%22%5D%5D", "modrinth" },
    { "Modrinth Bukkit",  "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%2C%5B%22categories%3Abukkit%22%5D%5D", "modrinth" },
    { "Modrinth 热门",    "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%5D", "modrinth" },
    { "Modrinth 经济",    "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%2C%5B%22categories%3Aeconomy%22%5D%5D", "modrinth" },
    { "Modrinth 冒险",    "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%2C%5B%22categories%3Aadventure%22%5D%5D", "modrinth" },
    { "Modrinth 管理",    "https://api.modrinth.com/v2/search?limit=20&index=downloads&facets=%5B%5B%22project_type%3Aplugin%22%5D%2C%5B%22categories%3Amanagement%22%5D%5D", "modrinth" },
    { "Hangar Paper",     "https://hangar.papermc.io/api/v1/projects?limit=20&offset=0&platform=PAPER", "hangar" },
    { "Hangar Velocity",  "https://hangar.papermc.io/api/v1/projects?limit=20&offset=0&platform=VELOCITY", "hangar" },
    { "Hangar Waterfall", "https://hangar.papermc.io/api/v1/projects?limit=20&offset=0&platform=WATERFALL", "hangar" },
    { "PluginBox 精选",    "https://raw.githubusercontent.com/VIPDKL/PluginBox/main/registry/index.json", "pb" },
    { "GitHub 基岩版",     "https://api.github.com/search/repositories?q=topic%3Apocketmine-plugin&sort=stars&per_page=20", "github" }
};

int app_builtin_source_count(void)
{
    return (int)(sizeof(k_builtin) / sizeof(k_builtin[0]));
}

const BuiltinSource* app_builtin_source(int idx)
{
    if (idx < 0 || idx >= app_builtin_source_count()) return NULL;
    return &k_builtin[idx];
}

int app_source_kind_of(const Source* s)
{
    if (!s) return 0;
    if (str_icontains(s->url, "modrinth.com")) return 1;
    if (str_icontains(s->url, "hangar.papermc.io")) return 2;
    if (str_icontains(s->url, "api.github.com")) return 3;
    return 0;
}

int app_source_kind(const Source* s)
{
    return app_source_kind_of(s);
}

/* 插件列表操作 */
void app_plugin_lock(void)
{
    if (g_lock_ready) EnterCriticalSection(&g_lock);
}

void app_plugin_unlock(void)
{
    if (g_lock_ready) LeaveCriticalSection(&g_lock);
}

void app_plugin_reset(void)
{
    app_plugin_lock();
    app.plugin_n = 0;
    app_plugin_unlock();
}

Plugin* app_plugin_push(void)
{
    Plugin* p;
    if (app.plugin_n >= app.plugin_cap) {
        int cap = app.plugin_cap ? app.plugin_cap * 2 : 128;
        Plugin* np = (Plugin*)xrealloc(app.plugins, (size_t)cap * sizeof(Plugin));
        app.plugins = np;
        app.plugin_cap = cap;
    }
    p = &app.plugins[app.plugin_n++];
    memset(p, 0, sizeof(*p));
    return p;
}

void app_plugin_add(const Plugin* src)
{
    Plugin* p;
    int i;
    if (!src) return;
    app_plugin_lock();
    /* 跨源去重：同一个插件在多个分类源里会重复出现 */
    for (i = 0; i < app.plugin_n; i++) {
        const Plugin* e = &app.plugins[i];
        if (e->id[0] && str_ieq(e->id, src->id)) {
            app_plugin_unlock();
            return;
        }
        if (e->name[0] && src->name[0] && name_like(e->name, src->name)) {
            app_plugin_unlock();
            return;
        }
    }
    p = app_plugin_push();
    *p = *src;
    app_plugin_unlock();
}

int app_fetch_generation(void)
{
    return app.fetch_gen;
}

void app_source_finish(int idx, int ok, const char* msg)
{
    Source* s;
    if (idx < 0 || idx >= app.source_n) return;
    s = &app.sources[idx];
    s->status = ok ? ST_OK : ST_FAIL;
    if (msg && msg[0]) {
        strncpy(s->msg, msg, sizeof(s->msg) - 1);
    } else {
        s->msg[0] = 0;
    }
    if (ok) pb_log("source %d ok: %s", idx, s->name);
    else pb_log("source %d failed: %s %s", idx, s->name, msg ? msg : "");
}


/* 图标缓存与后台下载 */
#define PB_ICON_MAX_PENDING 192
static CRITICAL_SECTION g_icon_lock;
static int g_icon_lock_ready;
static char g_icon_pending[PB_ICON_MAX_PENDING][600];
static int g_icon_pending_n;
static volatile LONG g_icon_active;

typedef struct IconJob {
    char url[600];
    char path[PB_MAX_PATH];
} IconJob;

static void icon_name(const char* url, char* out, int cap)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; url && url[i]; i++) {
        h ^= (unsigned char)url[i];
        h *= 16777619u;
    }
    snprintf(out, (size_t)cap, "%08x.img", h);
}

static int icon_pending_add(const char* url)
{
    int i;
    int added = 0;
    if (!g_icon_lock_ready) return 0;
    EnterCriticalSection(&g_icon_lock);
    for (i = 0; i < g_icon_pending_n; i++) {
        if (strcmp(g_icon_pending[i], url) == 0) break;
    }
    if (i == g_icon_pending_n && g_icon_pending_n < PB_ICON_MAX_PENDING) {
        snprintf(g_icon_pending[g_icon_pending_n], sizeof(g_icon_pending[0]), "%s", url);
        g_icon_pending_n++;
        added = 1;
    }
    LeaveCriticalSection(&g_icon_lock);
    return added;
}

static void icon_pending_remove(const char* url)
{
    int i;
    if (!g_icon_lock_ready) return;
    EnterCriticalSection(&g_icon_lock);
    for (i = 0; i < g_icon_pending_n; i++) {
        if (strcmp(g_icon_pending[i], url) == 0) {
            if (i + 1 < g_icon_pending_n) {
                memmove(g_icon_pending[i], g_icon_pending[i + 1],
                        sizeof(g_icon_pending[0]) * (size_t)(g_icon_pending_n - i - 1));
            }
            g_icon_pending_n--;
            break;
        }
    }
    LeaveCriticalSection(&g_icon_lock);
}

static DWORD WINAPI icon_thread(LPVOID param)
{
    IconJob* job = (IconJob*)param;
    char err[200];
    http_download(job->url, job->path, NULL, NULL, NULL, err, sizeof(err));
    icon_pending_remove(job->url);
    InterlockedDecrement(&g_icon_active);
    free(job);
    return 0;
}

const char* app_icon_path(const char* url)
{
    static char path[PB_MAX_PATH];
    char name[32];
    char dir[PB_MAX_PATH];
    IconJob* job;
    HANDLE th;

    if (!url || !url[0]) return NULL;
    if (!(url[0] == 'h' && url[1] == 't' && url[2] == 't' && url[3] == 'p')) return NULL;
    icon_name(url, name, sizeof(name));
    snprintf(dir, sizeof(dir), "%s\\icons", fs_cache_dir());
    snprintf(path, sizeof(path), "%s\\%s", dir, name);
    if (fs_exists(path)) return path;
    if (g_icon_active >= 4) return NULL;
    if (!icon_pending_add(url)) return NULL;
    fs_mkdirs(dir);
    job = (IconJob*)xcalloc(1, sizeof(IconJob));
    snprintf(job->url, sizeof(job->url), "%s", url);
    snprintf(job->path, sizeof(job->path), "%s", path);
    InterlockedIncrement(&g_icon_active);
    th = CreateThread(NULL, 0, icon_thread, job, 0, NULL);
    if (th) {
        CloseHandle(th);
    } else {
        InterlockedDecrement(&g_icon_active);
        icon_pending_remove(url);
        free(job);
    }
    return NULL;
}

/* 小型工具 */
void app_fmt_size(long long n, char* out, int cap)
{
    if (!out || cap <= 0) return;
    if (n < 0) { snprintf(out, (size_t)cap, "-"); return; }
    if (n < 1024) snprintf(out, (size_t)cap, "%lld B", n);
    else if (n < 1024LL * 1024) snprintf(out, (size_t)cap, "%.1f KB", (double)n / 1024.0);
    else snprintf(out, (size_t)cap, "%.1f MB", (double)n / (1024.0 * 1024.0));
}

void app_toast(const char* text, int kind)
{
    Toast* t;
    if (!text || !text[0]) return;
    if (app.toast_n >= PB_MAX_TOASTS) {
        memmove(&app.toasts[0], &app.toasts[1], sizeof(Toast) * (PB_MAX_TOASTS - 1));
        app.toast_n = PB_MAX_TOASTS - 1;
    }
    t = &app.toasts[app.toast_n++];
    memset(t, 0, sizeof(*t));
    strncpy(t->text, text, sizeof(t->text) - 1);
    t->kind = kind;
    t->life = 3.2f;
    pb_log("toast: %s", text);
}

void app_status(const char* text)
{
    strncpy(app.status, text ? text : "", sizeof(app.status) - 1);
}

/* 插件与服务器的路径与名称匹配 */
static void normalize_name(const char* in, char* out, int cap)
{
    int n = 0;
    int i;
    for (i = 0; in[i] && n < cap - 1; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == ' ' || c == '-' || c == '_' || c == '.') continue;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        out[n++] = (char)c;
    }
    out[n] = 0;
}

static int name_like(const char* a, const char* b)
{
    char na[256], nb[256];
    normalize_name(a, na, sizeof(na));
    normalize_name(b, nb, sizeof(nb));
    if (!na[0] || !nb[0]) return 0;
    if (strcmp(na, nb) == 0) return 1;
    if (strlen(na) >= 5 && strstr(nb, na)) return 1;
    if (strlen(nb) >= 5 && strstr(na, nb)) return 1;
    return 0;
}

static int is_plugin_file(const char* name)
{
    const char* e = str_ext(name);
    return (str_ieq(e, "jar") || str_ieq(e, "phar") || str_ieq(e, "zip") ||
            str_ieq(e, "mcpack") || str_ieq(e, "mcaddon"));
}

/* 服务器识别 */
int app_detect_plugin_dir(const char* root, char* out, int cap, int* kind)
{
    char probe[PB_MAX_PATH];
    char props[PB_MAX_PATH];
    int k = SRV_JAVA;
    VecStr files;
    int i;

    if (!root || !root[0] || !out) return -1;
    out[0] = 0;
    if (kind) *kind = SRV_JAVA;

    /* 情况一：用户直接选了插件目录 */
    if (str_icontains(root, "plugins")) {
        if (fs_is_dir(root)) {
            vecstr_init(&files);
            fs_list_dir(root, "jar", &files);
            if (files.n > 0) k = SRV_JAVA;
            fs_list_dir(root, "phar", &files);
            if (files.n > 0) k = SRV_BEDROCK;
            vecstr_free(&files);
            strncpy(out, root, (size_t)cap - 1);
            out[cap - 1] = 0;
            if (kind) *kind = k;
            return 0;
        }
    }

    /* 情况二：根目录下有 plugins */
    path_join(probe, sizeof(probe), root, "plugins");
    if (fs_is_dir(probe)) {
        vecstr_init(&files);
        fs_list_dir(probe, "phar", &files);
        if (files.n > 0) k = SRV_BEDROCK;
        fs_list_dir(probe, "jar", &files);
        if (files.n > 0) k = SRV_JAVA;
        vecstr_free(&files);
        if (k == SRV_JAVA) {
            path_join(props, sizeof(props), root, "pocketmine.yml");
            if (fs_exists(props)) k = SRV_BEDROCK;
            path_join(props, sizeof(props), root, "bedrock_server.exe");
            if (fs_exists(props)) k = SRV_BEDROCK;
        }
        strncpy(out, probe, (size_t)cap - 1);
        out[cap - 1] = 0;
        if (kind) *kind = k;
        return 0;
    }

    /* 情况三：基岩版行为包目录 */
    path_join(probe, sizeof(probe), root, "behavior_packs");
    if (fs_is_dir(probe)) {
        path_join(out, cap, root, "plugins");
        if (kind) *kind = SRV_BEDROCK;
        return 0;
    }

    /* 情况四：子目录里找 plugins，最多两层 */
    {
        char sub[PB_MAX_PATH];
        WIN32_FIND_DATAW fd;
        HANDLE h;
        wchar_t* w = u2w(root);
        wchar_t pat[PB_MAX_PATH];
        if (w) {
            _snwprintf(pat, PB_MAX_PATH, L"%s\\*", w);
            pat[PB_MAX_PATH - 1] = 0;
            h = FindFirstFileW(pat, &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    char* u;
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                    if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                    u = w2u(fd.cFileName);
                    if (!u) continue;
                    path_join(sub, sizeof(sub), root, u);
                    {
                        int bedrock_name = (str_icontains(u, "bedrock") || str_icontains(u, "pocketmine"));
                        free(u);
                        u = NULL;
                        if (bedrock_name) k = SRV_BEDROCK;
                    }
                    path_join(probe, sizeof(probe), sub, "plugins");
                    if (fs_is_dir(probe)) {
                        VecStr f2;
                        vecstr_init(&f2);
                        fs_list_dir(probe, "phar", &f2);
                        if (f2.n > 0) k = SRV_BEDROCK;
                        vecstr_free(&f2);
                        vecstr_init(&f2);
                        fs_list_dir(probe, "jar", &f2);
                        if (f2.n > 0) k = SRV_JAVA;
                        vecstr_free(&f2);
                        strncpy(out, probe, (size_t)cap - 1);
                        out[cap - 1] = 0;
                        if (kind) *kind = k;
                        wfree(w);
                        FindClose(h);
                        return 0;
                    }
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            wfree(w);
        }
    }

    /* 情况五：直接把它当插件目录 */
    if (fs_is_dir(root)) {
        vecstr_init(&files);
        fs_list_dir(root, "phar", &files);
        if (files.n > 0) k = SRV_BEDROCK;
        fs_list_dir(root, "jar", &files);
        if (files.n > 0) k = SRV_JAVA;
        i = files.n;
        vecstr_free(&files);
        if (i > 0) {
            strncpy(out, root, (size_t)cap - 1);
            out[cap - 1] = 0;
            if (kind) *kind = k;
            return 0;
        }
    }
    (void)i;
    return -1;
}

int app_add_server(const char* root, char* msg, int cap)
{
    char dir[PB_MAX_PATH];
    int kind = SRV_JAVA;
    int i;
    char base[80];
    const char* bname;
    if (msg && cap > 0) msg[0] = 0;
    if (!root || !root[0]) return 0;
    if (app.server_n >= PB_MAX_SERVERS) {
        if (msg) snprintf(msg, (size_t)cap, "%s", tr("服务器数量已达上限"));
        return 0;
    }
    for (i = 0; i < app.server_n; i++) {
        if (str_ieq(app.servers[i].path, root)) {
            if (msg) snprintf(msg, (size_t)cap, "%s", tr("该目录已添加"));
            return 0;
        }
    }
    if (app_detect_plugin_dir(root, dir, sizeof(dir), &kind) != 0) {
        if (msg) snprintf(msg, (size_t)cap, "%s", tr("没有找到 plugins 目录，请选择服务器根目录或插件目录"));
        return 0;
    }
    if (!fs_is_dir(dir)) fs_mkdirs(dir);
    bname = str_basename(root);
    strncpy(base, bname, sizeof(base) - 1);
    base[sizeof(base) - 1] = 0;
    if (!base[0] || strcmp(base, ".") == 0 || strcmp(base, "\\") == 0) strcpy(base, "Server");
    i = app.server_n++;
    memset(&app.servers[i], 0, sizeof(app.servers[i]));
    snprintf(app.servers[i].path, sizeof(app.servers[i].path), "%s", root);
    snprintf(app.servers[i].plugin_dir, sizeof(app.servers[i].plugin_dir), "%s", dir);
    snprintf(app.servers[i].name, sizeof(app.servers[i].name), "%s", base);
    app.servers[i].kind = kind;
    if (app.server_n == 1) {
        app.servers[0].is_default = 1;
        app.default_server = 0;
    }
    app_scan_installed();
    cfg_save();
    if (msg) snprintf(msg, (size_t)cap, "%s: %s", tr("已添加服务器"), base);
    return 1;
}

void app_remove_server(int idx)
{
    if (idx < 0 || idx >= app.server_n) return;
    memmove(&app.servers[idx], &app.servers[idx + 1],
            sizeof(Server) * (size_t)(app.server_n - idx - 1));
    app.server_n--;
    if (app.default_server >= app.server_n) app.default_server = app.server_n - 1;
    if (app.default_server < 0) app.default_server = -1;
    {
        int i;
        for (i = 0; i < app.server_n; i++) app.servers[i].is_default = (i == app.default_server);
    }
    cfg_save();
    app_scan_installed();
}

void app_set_default(int idx)
{
    int i;
    if (idx < 0 || idx >= app.server_n) return;
    app.default_server = idx;
    for (i = 0; i < app.server_n; i++) app.servers[i].is_default = (i == idx);
    cfg_save();
    app_toast(tr("已设为默认目录"), 1);
}

const char* app_server_label(int idx)
{
    if (idx < 0 || idx >= app.server_n) return "";
    return app.servers[idx].name;
}

int app_trusted_source_count(void)
{
    int i, n = 0;
    for (i = 0; i < app.source_n; i++) if (app.sources[i].enabled) n++;
    return n;
}

/* 分类聚合 */
static char g_cat_store[32][48];
static const char* g_cats[32];
static int g_cat_n;

void app_rebuild_categories(void)
{
    int i;
    g_cat_n = 0;
    for (i = 0; i < app.plugin_n && g_cat_n < 31; i++) {
        const char* c = app.plugins[i].category;
        int j, dup = 0;
        if (!c[0]) continue;
        for (j = 0; j < g_cat_n; j++) if (strcmp(g_cats[j], c) == 0) { dup = 1; break; }
        if (!dup) {
            snprintf(g_cat_store[g_cat_n], sizeof(g_cat_store[0]), "%s", c);
            g_cats[g_cat_n] = g_cat_store[g_cat_n];
            g_cat_n++;
        }
    }
}

const char* const* app_categories(int* count)
{
    if (count) *count = g_cat_n;
    return g_cats;
}

/* 源拉取 */
static DWORD WINAPI fetch_thread(LPVOID param)
{
    int idx = (int)(INT_PTR)param;
    int gen = app_fetch_generation();
    int r = -1;
    if (idx >= 0 && idx < app.source_n) {
        r = source_fetch(idx);
        if (gen != app_fetch_generation()) {
            if (app.sources[idx].status == ST_LOADING) app.sources[idx].status = ST_NONE;
            InterlockedDecrement(&g_fetch_left);
            return 0;
        }
        if (r != 0 && app.sources[idx].status == ST_LOADING) {
            app_source_finish(idx, 0, tr("拉取失败"));
        }
        if (r == 0) app.sources[idx].status = ST_OK;
    }
    InterlockedDecrement(&g_fetch_left);
    return 0;
}

void app_fetch_source(int idx)
{
    HANDLE th;
    if (idx < 0 || idx >= app.source_n) return;
    app.sources[idx].status = ST_LOADING;
    app.sources[idx].count = 0;
    app.sources[idx].msg[0] = 0;
    InterlockedIncrement(&g_fetch_left);
    app.loading = 1;
    app.busy = 1;
    th = CreateThread(NULL, 0, fetch_thread, (LPVOID)(INT_PTR)idx, 0, NULL);
    if (th) CloseHandle(th);
}

void app_fetch_all_sources(void)
{
    int i, started = 0;
    if (app.source_n <= 0) return;
    app.fetch_gen++;
    app_plugin_reset();
    app.plugin_n = 0;
    app.loaded_once = 0;
    /* 刷新会让插件下标失效，先关掉依赖下标的界面状态 */
    app.detail = -1;
    app.pick_plugin = -1;
    app.cart_n = 0;
    app.cart_open = 0;
    {
        int k;
        for (k = 0; k < app.source_n; k++) app.sources[k].offset = 0;
    }
    app.loading = 1;
    app.busy = 1;
    app.fetch_started = (double)GetTickCount64() / 1000.0;
    {
        int pass;
        /* 两轮：先拉带图标的源（Modrinth、Hangar、GitHub），再拉自定义源 */
        for (pass = 0; pass < 2; pass++) {
            for (i = 0; i < app.source_n; i++) {
                int kind;
                if (!app.sources[i].enabled) {
                    app.sources[i].status = ST_NONE;
                    continue;
                }
                if (app.sources[i].status == ST_LOADING) continue;
                kind = app_source_kind(&app.sources[i]);
                if (pass == 0 && kind == 0) continue;
                if (pass == 1 && kind != 0) continue;
                app.sources[i].status = ST_LOADING;
                app.sources[i].count = 0;
                app.sources[i].msg[0] = 0;
                InterlockedIncrement(&g_fetch_left);
                {
                    HANDLE th = CreateThread(NULL, 0, fetch_thread, (LPVOID)(INT_PTR)i, 0, NULL);
                    if (th) {
                        CloseHandle(th);
                        started++;
                    } else {
                        InterlockedDecrement(&g_fetch_left);
                        app.sources[i].status = ST_FAIL;
                    }
                }
            }
        }
    }
    if (started == 0) {
        app.loading = 0;
        app.busy = 0;
    }
}

/* 追加下一页，不清空已有插件 */
void app_fetch_more(void)
{
    int i, started = 0;
    if (app.loading) return;
    if (app.plugin_n == 0) {
        app_fetch_all_sources();
        return;
    }
    for (i = 0; i < app.source_n; i++) {
        HANDLE th;
        if (!app.sources[i].enabled) continue;
        app.sources[i].offset += 20;
        app.sources[i].status = ST_LOADING;
        InterlockedIncrement(&g_fetch_left);
        th = CreateThread(NULL, 0, fetch_thread, (LPVOID)(INT_PTR)i, 0, NULL);
        if (th) {
            CloseHandle(th);
            started++;
        } else {
            InterlockedDecrement(&g_fetch_left);
            app.sources[i].status = ST_FAIL;
            snprintf(app.sources[i].msg, sizeof(app.sources[i].msg), "%s", tr("无法启动拉取线程"));
        }
    }
    if (started > 0) {
        app.loading = 1;
        app.busy = 1;
        app.fetch_started = (double)GetTickCount64() / 1000.0;
        app_status(tr("正在加载更多插件"));
    }
}

/* 安装 */
typedef struct InstallArg {
    int    job;
    int    plugin_idx;
    Plugin plugin;
    Server server;
} InstallArg;

static void sanitize_filename(const char* in, char* out, int cap)
{
    int i, n = 0;
    for (i = 0; in[i] && n < cap - 1; i++) {
        char c = in[i];
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') continue;
        out[n++] = c;
    }
    out[n] = 0;
    if (!out[0]) snprintf(out, (size_t)cap, "plugin.jar");
}

static void job_progress(void* ud, long long got, long long total)
{
    DlJob* j = (DlJob*)ud;
    j->got = got;
    j->total = total;
    if (total > 0) {
        float p = (float)((double)got / (double)total);
        if (p > 0.999f) p = 0.999f;
        j->progress = p;
    }
}

static int install_sync(InstallArg* a, DlJob* job)
{
    char tmp[PB_MAX_PATH];
    char dest[PB_MAX_PATH];
    char name[200];
    char err[300];
    char url[900];
    int rc;

    if (!a->plugin.dl[0]) {
        snprintf(job->msg, sizeof(job->msg), "%s", tr("正在解析下载地址"));
        if (source_resolve(&a->plugin) != 0 || !a->plugin.dl[0]) {
            snprintf(job->msg, sizeof(job->msg), "%s", tr("无法获取下载地址"));
            return 0;
        }
    }
    if (a->plugin.file_name[0]) snprintf(name, sizeof(name), "%s", a->plugin.file_name);
    else {
        char urlname[200];
        const char* b = str_basename(a->plugin.dl);
        const char* q = strchr(b, '?');
        int n = q ? (int)(q - b) : (int)strlen(b);
        if (n > 0 && n < (int)sizeof(urlname)) {
            memcpy(urlname, b, (size_t)n);
            urlname[n] = 0;
        } else {
            snprintf(urlname, sizeof(urlname), "%s.jar", a->plugin.id);
        }
        {
            char clean[200];
            sanitize_filename(urlname, clean, sizeof(clean));
            snprintf(name, sizeof(name), "%s", clean);
        }
    }
    {
        char clean[200];
        sanitize_filename(name, clean, sizeof(clean));
        snprintf(name, sizeof(name), "%s", clean);
    }
    if (!str_ext(name)[0]) {
        size_t l = strlen(name);
        snprintf(name + l, sizeof(name) - l, ".jar");
    }
    snprintf(tmp, sizeof(tmp), "%s\\dl_%d.tmp", fs_cache_dir(), a->job);
    snprintf(url, sizeof(url), "%s", a->plugin.dl);
    snprintf(job->msg, sizeof(job->msg), "%s", tr("下载中"));
    rc = http_download(url, tmp, &job->cancel, job_progress, job, err, sizeof(err));
    if (rc == -2) {
        snprintf(job->msg, sizeof(job->msg), "%s", tr("已取消"));
        fs_remove_file(tmp);
        return 0;
    }
    if (rc != 0) {
        snprintf(job->msg, sizeof(job->msg), "%s: %.120s", tr("下载失败"), err[0] ? err : "");
        fs_remove_file(tmp);
        return 0;
    }
    snprintf(job->msg, sizeof(job->msg), "%s", tr("正在安装"));
    if (!fs_is_dir(a->server.plugin_dir)) fs_mkdirs(a->server.plugin_dir);
    path_join(dest, sizeof(dest), a->server.plugin_dir, name);
    {
        /* zip 类包装解压到同名目录 */
        const char* e = str_ext(name);
        int is_pack = (str_ieq(e, "zip") || str_ieq(e, "mcpack") || str_ieq(e, "mcaddon"));
        if (is_pack) {
            char outdir[PB_MAX_PATH];
            char base[200];
            snprintf(base, sizeof(base), "%s", name);
            {
                char* dot = strrchr(base, '.');
                if (dot) *dot = 0;
            }
            path_join(outdir, sizeof(outdir), a->server.plugin_dir, base);
            fs_mkdirs(outdir);
            if (zip_extract(tmp, outdir, err, sizeof(err)) != 0) {
                snprintf(job->msg, sizeof(job->msg), "%s: %.100s", tr("解压失败"), err);
                fs_remove_file(tmp);
                return 0;
            }
            fs_remove_file(tmp);
        } else {
            if (fs_exists(dest)) fs_remove_file(dest);
            if (!fs_move_file(tmp, dest)) {
                if (!fs_copy_file(tmp, dest)) {
                    snprintf(job->msg, sizeof(job->msg), "%s", tr("写入插件目录失败"));
                    fs_remove_file(tmp);
                    return 0;
                }
                fs_remove_file(tmp);
            }
        }
    }
    snprintf(job->final_path, sizeof(job->final_path), "%s", dest);
    if (a->plugin.inst_file[0]) {
        char oldpath[PB_MAX_PATH];
        path_join(oldpath, sizeof(oldpath), a->server.plugin_dir, a->plugin.inst_file);
        if (!str_ieq(oldpath, dest) && fs_exists(oldpath)) {
            fs_remove_file(oldpath);
            pb_log("repair: removed old %s", a->plugin.inst_file);
        }
    }
    snprintf(job->msg, sizeof(job->msg), "%s", tr("安装完成"));
    job->progress = 1.0f;
    return 1;
}

static DWORD WINAPI install_thread(LPVOID param)
{
    InstallArg* a = (InstallArg*)param;
    DlJob* job;
    int ok;
    job = &app.jobs[a->job];
    job->plugin = a->plugin_idx;
    job->server = a->plugin_idx >= 0 ? 0 : 0;
    ok = install_sync(a, job);
    job->ok = ok;
    job->done = 1;
    InterlockedDecrement(&g_install_left);
    free(a);
    return 0;
}

void app_install(int plugin_idx, int server_idx)
{
    InstallArg* a;
    int slot = -1;
    int i;
    HANDLE th;
    if (plugin_idx < 0 || plugin_idx >= app.plugin_n) return;
    if (app.loading) {
        app_toast(tr("正在加载插件源，请稍后"), 2);
        return;
    }
    if (app.server_n <= 0) {
        app_toast(tr("请先添加服务器目录"), 3);
        return;
    }
    if (server_idx < 0 || server_idx >= app.server_n) server_idx = app.default_server >= 0 ? app.default_server : 0;
    if (server_idx < 0 || server_idx >= app.server_n) return;
    for (i = 0; i < PB_MAX_JOBS; i++) {
        if (!app.jobs[i].active) { slot = i; break; }
    }
    if (slot < 0) {
        app_toast(tr("安装队列已满，请稍后"), 2);
        return;
    }
    a = (InstallArg*)xcalloc(1, sizeof(InstallArg));
    a->job = slot;
    a->plugin_idx = plugin_idx;
    a->plugin = app.plugins[plugin_idx];
    a->server = app.servers[server_idx];
    memset(&app.jobs[slot], 0, sizeof(DlJob));
    app.jobs[slot].active = 1;
    app.jobs[slot].plugin = plugin_idx;
    app.jobs[slot].server = server_idx;
    snprintf(app.jobs[slot].msg, sizeof(app.jobs[slot].msg), "%s", tr("准备中"));
    InterlockedIncrement(&g_install_left);
    app.busy = 1;
    th = CreateThread(NULL, 0, install_thread, a, 0, NULL);
    if (th) CloseHandle(th);
    else {
        InterlockedDecrement(&g_install_left);
        app.jobs[slot].active = 0;
        free(a);
        app_toast(tr("无法启动安装线程"), 3);
    }
}

void app_install_cart(void)
{
    int i;
    if (app.cart_n <= 0) {
        app_toast(tr("购物车为空"), 2);
        return;
    }
    if (app.server_n <= 0) {
        app_toast(tr("请先添加服务器目录"), 3);
        return;
    }
    for (i = 0; i < app.cart_n; i++) {
        int pid = app.cart[i];
        if (pid < 0 || pid >= app.plugin_n) continue;
        app_install(pid, app.cart_server);
    }
    app_toast(tr("已开始批量安装"), 1);
    app.cart_n = 0;
    app.cart_open = 0;
}

int app_pick_target_server(int plugin_idx, int silent)
{
    (void)silent;
    if (app.loading) {
        app_toast(tr("正在加载插件源，请稍后"), 2);
        return -1;
    }
    if (plugin_idx < 0 || plugin_idx >= app.plugin_n) return -1;
    if (app.server_n == 0) {
        app_toast(tr("请先添加服务器目录"), 3);
        return -1;
    }
    if (app.server_n == 1) {
        int s = 0;
        app_install(plugin_idx, s);
        return s;
    }
    app.pick_plugin = plugin_idx;
    app.pick_from_cart = 0;
    return -2;
}

void app_update_plugin(int plugin_idx)
{
    if (plugin_idx < 0 || plugin_idx >= app.plugin_n) return;
    app_install(plugin_idx, app.default_server);
}

void app_update_all(void)
{
    int i, n = 0;
    for (i = 0; i < app.plugin_n; i++) {
        if (app.plugins[i].state == 1 && !app_is_locked(app.plugins[i].inst_file)) {
            app_install(i, app.default_server);
            n++;
        }
    }
    if (n == 0) app_toast(tr("没有可更新的插件"), 0);
    else app_toast(tr("正在更新插件"), 1);
}

/* 扫描已安装 */
static void installed_push(InstalledItem** arr, int* n, int* cap)
{
    if (*n >= *cap) {
        int c = *cap ? *cap * 2 : 64;
        *arr = (InstalledItem*)xrealloc(*arr, (size_t)c * sizeof(InstalledItem));
        *cap = c;
    }
}


/* 从插件文件名里提取版本号，例如 EssentialsX-2.22.0.jar 取 2.22.0 */
static void extract_version(const char* file, char* out, int cap)
{
    int i;
    out[0] = 0;
    if (!file) return;
    for (i = 0; file[i]; i++) {
        if (file[i] >= '0' && file[i] <= '9') {
            int j = i;
            int dots = 0;
            while (file[j] && (file[j] == '.' || file[j] == '_' ||
                               (file[j] >= '0' && file[j] <= '9') ||
                               (file[j] >= 'a' && file[j] <= 'z') ||
                               (file[j] >= 'A' && file[j] <= 'Z'))) {
                if (file[j] == '.') dots++;
                j++;
            }
            if (dots >= 1 && j - i >= 3 && j - i < cap) {
                int k;
                for (k = 0; k < j - i; k++) out[k] = file[i + k];
                out[j - i] = 0;
                return;
            }
            i = j - 1;
        }
    }
}

void app_scan_installed(void)
{
    int si, pi;
    app_plugin_lock();
    for (pi = 0; pi < app.plugin_n; pi++) {
        app.plugins[pi].state = 0;
        app.plugins[pi].inst_ver[0] = 0;
        app.plugins[pi].inst_file[0] = 0;
    }
    app.installed_n = 0;
    app.update_count = 0;
    for (si = 0; si < app.server_n; si++) {
        VecStr files;
        int fi;
        vecstr_init(&files);
        fs_list_dir(app.servers[si].plugin_dir, NULL, &files);
        for (fi = 0; fi < files.n; fi++) {
            const char* fn = files.v[fi];
            char base[256];
            InstalledItem* it;
            int found = -1;
            const char* dot;
            if (!is_plugin_file(fn)) continue;
            snprintf(base, sizeof(base), "%s", fn);
            dot = strrchr(base, '.');
            if (dot && dot != base) ((char*)dot)[0] = 0;
            for (pi = 0; pi < app.plugin_n; pi++) {
                Plugin* p = &app.plugins[pi];
                if (name_like(p->name, base) || (p->file_name[0] && str_ieq(p->file_name, fn))) {
                    found = pi;
                    break;
                }
            }
            installed_push(&app.installed, &app.installed_n, &app.installed_cap);
            it = &app.installed[app.installed_n++];
            memset(it, 0, sizeof(*it));
            snprintf(it->name, sizeof(it->name), "%s", base);
            snprintf(it->file, sizeof(it->file), "%s", fn);
            it->server = si;
            it->plugin = found;
            if (found >= 0) {
                Plugin* p = &app.plugins[found];
                extract_version(fn, it->version, (int)sizeof(it->version));
                if (!it->version[0]) snprintf(it->version, sizeof(it->version), "%s", p->version);
                if (p->version[0] && (strcmp(it->version, p->version) == 0 || strstr(fn, p->version))) {
                    p->state = 2;
                    it->update = 0;
                } else {
                    p->state = 1;
                    it->update = app_plugin_needs_update(p) ? 1 : 0;
                    if (it->update) app.update_count++;
                }
                snprintf(p->inst_ver, sizeof(p->inst_ver), "%s", p->version);
                snprintf(p->inst_file, sizeof(p->inst_file), "%s", fn);
            }
        }
        vecstr_free(&files);
    }
    if (app.installed_n > 0) {
        app.updates_checked = 1;
    }
    app_plugin_unlock();
}

int app_plugin_needs_update(const Plugin* p)
{
    if (!p) return 0;
    return p->state == 1;
}

int app_is_locked(const char* file)
{
    int i;
    if (!file || !file[0]) return 0;
    for (i = 0; i < app.locked_n; i++) {
        if (str_ieq(app.locked[i], file)) return 1;
    }
    return 0;
}

void app_toggle_lock(const char* file)
{
    int i;
    if (!file || !file[0]) return;
    for (i = 0; i < app.locked_n; i++) {
        if (str_ieq(app.locked[i], file)) {
            if (i + 1 < app.locked_n) {
                memmove(app.locked[i], app.locked[i + 1],
                        sizeof(app.locked[0]) * (size_t)(app.locked_n - i - 1));
            }
            app.locked_n--;
            cfg_save();
            app_toast(tr("已取消锁定"), 0);
            return;
        }
    }
    if (app.locked_n < 32) {
        snprintf(app.locked[app.locked_n], sizeof(app.locked[0]), "%s", file);
        app.locked_n++;
        cfg_save();
        app_toast(tr("已锁定，批量更新会跳过"), 1);
    }
}

void app_repair_installed(void)
{
    int i, n = 0;
    if (app.installed_n <= 0) {
        app_toast(tr("还没有扫描到已安装插件"), 0);
        return;
    }
    for (i = 0; i < app.installed_n; i++) {
        InstalledItem* it = &app.installed[i];
        if (it->plugin >= 0 && it->plugin < app.plugin_n && it->update &&
            !app_is_locked(it->file)) {
            app_install(it->plugin, it->server);
            n++;
        }
    }
    if (n == 0) {
        app_toast(tr("没有需要修复的插件"), 0);
    } else {
        char buf[160];
        snprintf(buf, sizeof(buf), "%s %d %s", tr("正在修复"), n, tr("个插件"));
        app_toast(buf, 1);
    }
}

void app_check_updates(void)
{
    app_scan_installed();
    if (app.update_count > 0) {
        char buf[160];
        snprintf(buf, sizeof(buf), "%s %d %s", tr("发现可更新插件"), app.update_count, tr("个"));
        app_toast(buf, 2);
    } else {
        app_toast(tr("已是最新版本"), 1);
    }
}

void app_open_plugin_page(int idx)
{
    if (idx < 0 || idx >= app.plugin_n) return;
    if (app.plugins[idx].page[0]) fs_open_folder(app.plugins[idx].page);
}

/* 源增删 */
void app_remove_source(int idx)
{
    if (idx < 0 || idx >= app.source_n) return;
    if (app.sources[idx].builtin) return;
    memmove(&app.sources[idx], &app.sources[idx + 1],
            sizeof(Source) * (size_t)(app.source_n - idx - 1));
    app.source_n--;
    cfg_save();
    app_fetch_all_sources();
}

/* 语言与主题 */
void app_set_lang(int lang)
{
    app.lang = (lang == 1) ? 1 : 0;
    i18n_set(app.lang);
    cfg_save();
}

void app_set_theme(int id)
{
    app.theme = id;
    if (id == THEME_CUSTOM) {
        theme_set_custom(app.custom_dark, app.custom_accent, app.custom_radius, app.custom_scale);
    } else {
        theme_set(id);
    }
    cfg_save();
}

/* 配置 */
static void cfg_path(char* out, int cap)
{
    snprintf(out, (size_t)cap, "%s\\config.json", fs_app_dir());
}

static unsigned int parse_hex_color(const char* s, unsigned int def)
{
    unsigned int v;
    if (!s) return def;
    while (*s == ' ') s++;
    if (*s == '#') s++;
    v = (unsigned int)strtoul(s, NULL, 16);
    if (v == 0) return def;
    return 0xFF000000u | (v & 0x00FFFFFFu);
}

void cfg_save(void)
{
    Buf b;
    char path[PB_MAX_PATH];
    int i;
    char hex[16];
    if (!g_initialized) return;
    cfg_path(path, sizeof(path));
    buf_init(&b);
    buf_adds(&b, "{\n");
    buf_printf(&b, "  \"v\": 1,\n  \"declared\": %d,\n  \"lang\": %d,\n  \"theme\": %d,\n",
               app.declared, app.lang, app.theme);
    buf_printf(&b, "  \"custom_dark\": %d,\n", app.custom_dark);
    snprintf(hex, sizeof(hex), "%06X", app.custom_accent & 0xFFFFFF);
    buf_adds(&b, "  \"custom_accent\": \"");
    buf_adds(&b, hex);
    buf_adds(&b, "\",\n");
    buf_printf(&b, "  \"custom_radius\": %.2f,\n  \"custom_scale\": %.2f,\n",
               app.custom_radius, app.custom_scale);
    buf_printf(&b, "  \"show_icons\": %d,\n  \"auto_translate\": %d,\n",
               app.show_icons, app.auto_translate);
    buf_printf(&b, "  \"default_server\": %d,\n", app.default_server);
    buf_adds(&b, "  \"servers\": [");
    for (i = 0; i < app.server_n; i++) {
        buf_adds(&b, i ? ",\n    {" : "\n    {");
        buf_adds(&b, "\"path\": ");
        json_escape(app.servers[i].path, (int)strlen(app.servers[i].path), &b);
        buf_adds(&b, ", \"name\": ");
        json_escape(app.servers[i].name, (int)strlen(app.servers[i].name), &b);
        buf_printf(&b, ", \"kind\": %d}", app.servers[i].kind);
    }
    buf_adds(&b, app.server_n ? "\n  ],\n" : "],\n");
    buf_adds(&b, "  \"locked\": [");
    for (i = 0; i < app.locked_n; i++) {
        buf_adds(&b, i ? "," : "");
        json_escape(app.locked[i], (int)strlen(app.locked[i]), &b);
    }
    buf_adds(&b, "],\n");
    buf_adds(&b, "  \"sources\": [");
    for (i = 0; i < app.source_n; i++) {
        buf_adds(&b, i ? ",\n    {" : "\n    {");
        buf_adds(&b, "\"name\": ");
        json_escape(app.sources[i].name, (int)strlen(app.sources[i].name), &b);
        buf_adds(&b, ", \"url\": ");
        json_escape(app.sources[i].url, (int)strlen(app.sources[i].url), &b);
        buf_printf(&b, ", \"enabled\": %d, \"builtin\": %d}", app.sources[i].enabled, app.sources[i].builtin);
    }
    buf_adds(&b, app.source_n ? "\n  ]\n" : "]\n");
    buf_adds(&b, "}\n");
    fs_write_all(path, b.s, b.len);
    buf_free(&b);
}

void cfg_load(void)
{
    Buf b;
    char path[PB_MAX_PATH];
    JVal* root;
    char err[160];
    int i;
    cfg_path(path, sizeof(path));
    buf_init(&b);
    /* 默认值 */
    app.lang = 0;
    app.theme = THEME_AUTO;
    app.custom_dark = 0;
    app.custom_accent = 0x2F7BFF;
    app.custom_radius = 18.0f;
    app.custom_scale = 1.0f;
    app.show_icons = 1;
    app.auto_translate = 1;
    app.default_server = -1;
    app.detail = -1;
    app.pick_plugin = -1;
    app.cart_pick = -1;
    app.category = -1;
    if (fs_read_all(path, &b) && b.len > 0) {
        root = json_parse(b.s, b.len, err, sizeof(err));
        if (root) {
            app.declared = json_int(json_get(root, "declared"), 0);
            app.lang = json_int(json_get(root, "lang"), 0);
            app.theme = json_int(json_get(root, "theme"), THEME_MIUIX);
            app.custom_dark = json_int(json_get(root, "custom_dark"), 0);
            app.custom_accent = parse_hex_color(json_str(json_get(root, "custom_accent"), "2F7BFF"), 0x2F7BFF);
            app.custom_radius = (float)json_num(json_get(root, "custom_radius"), 18.0);
            app.custom_scale = (float)json_num(json_get(root, "custom_scale"), 1.0);
            app.show_icons = json_int(json_get(root, "show_icons"), 1);
            app.auto_translate = json_int(json_get(root, "auto_translate"), 1);
            app.default_server = json_int(json_get(root, "default_server"), -1);
            {
                JVal* arr = json_get(root, "servers");
                int n = json_len(arr);
                for (i = 0; i < n && app.server_n < PB_MAX_SERVERS; i++) {
                    JVal* o = json_at(arr, i);
                    const char* p = json_str(json_get(o, "path"), "");
                    char dir[PB_MAX_PATH];
                    int kind = json_int(json_get(o, "kind"), 0);
                    if (!p[0]) continue;
                    if (app_detect_plugin_dir(p, dir, sizeof(dir), &kind) != 0) {
                        snprintf(dir, sizeof(dir), "%s", p);
                    }
                    memset(&app.servers[app.server_n], 0, sizeof(Server));
                    snprintf(app.servers[app.server_n].path, PB_MAX_PATH, "%s", p);
                    snprintf(app.servers[app.server_n].plugin_dir, PB_MAX_PATH, "%s", dir);
                    snprintf(app.servers[app.server_n].name, sizeof(app.servers[0].name), "%s",
                             json_str(json_get(o, "name"), str_basename(p)));
                    app.servers[app.server_n].kind = kind;
                    app.server_n++;
                }
                if (app.server_n > 0 && app.default_server < 0) app.default_server = 0;
                if (app.default_server >= app.server_n) app.default_server = app.server_n - 1;
                for (i = 0; i < app.server_n; i++) {
                    app.servers[i].is_default = (i == app.default_server);
                }
            }
            {
                JVal* arr = json_get(root, "locked");
                int n = json_len(arr);
                for (i = 0; i < n && app.locked_n < 32; i++) {
                    const char* v = json_str(json_at(arr, i), "");
                    if (!v[0]) continue;
                    snprintf(app.locked[app.locked_n], sizeof(app.locked[0]), "%s", v);
                    app.locked_n++;
                }
            }
            {
                JVal* arr = json_get(root, "sources");
                int n = json_len(arr);
                for (i = 0; i < n && app.source_n < PB_MAX_SOURCES; i++) {
                    JVal* o = json_at(arr, i);
                    const char* u = json_str(json_get(o, "url"), "");
                    if (!u[0]) continue;
                    memset(&app.sources[app.source_n], 0, sizeof(Source));
                    snprintf(app.sources[app.source_n].name, sizeof(app.sources[0].name), "%s",
                             json_str(json_get(o, "name"), "source"));
                    snprintf(app.sources[app.source_n].url, sizeof(app.sources[0].url), "%s", u);
                    app.sources[app.source_n].enabled = json_int(json_get(o, "enabled"), 1);
                    app.sources[app.source_n].builtin = json_int(json_get(o, "builtin"), 0);
                    app.sources[app.source_n].status = ST_NONE;
                    app.source_n++;
                }
            }
            json_free(root);
        } else {
            pb_log("config parse error: %s", err);
        }
    }
    if (app.source_n == 0) {
        int n = app_builtin_source_count();
        for (i = 0; i < n && app.source_n < PB_MAX_SOURCES; i++) {
            const BuiltinSource* bs = app_builtin_source(i);
            memset(&app.sources[app.source_n], 0, sizeof(Source));
            snprintf(app.sources[app.source_n].name, sizeof(app.sources[0].name), "%s", bs->name);
            snprintf(app.sources[app.source_n].url, sizeof(app.sources[0].url), "%s", bs->url);
            app.sources[app.source_n].enabled = 1;
            app.sources[app.source_n].builtin = 1;
            app.source_n++;
        }
    }
    buf_free(&b);
}

/* 生命周期 */
void app_init(void)
{
    memset(&app, 0, sizeof(app));
    InitializeCriticalSection(&g_lock);
    g_lock_ready = 1;
    InitializeCriticalSection(&g_icon_lock);
    g_icon_lock_ready = 1;
    app_translate_init();
    g_initialized = 1;
    app.detail = -1;
    app.pick_plugin = -1;
    app.cart_pick = -1;
    cfg_load();
    i18n_set(app.lang);
    if (app.theme == THEME_CUSTOM) {
        theme_set_custom(app.custom_dark, app.custom_accent, app.custom_radius, app.custom_scale);
    } else {
        theme_set(app.theme);
    }
    app.now = 0;
    app.fade = 1.0f;
    app.page = app.declared ? PAGE_MARKET : PAGE_DECL;
    app_scan_installed();
    app_rebuild_categories();
    if (app.declared && app_trusted_source_count() > 0) {
        app_fetch_all_sources();
    }
    pb_log("app init, servers=%d sources=%d", app.server_n, app.source_n);
}

void app_shutdown(void)
{
    int i;
    for (i = 0; i < PB_MAX_JOBS; i++) {
        if (app.jobs[i].active) app.jobs[i].cancel = 1;
    }
    cfg_save();
    Sleep(120);
    g_initialized = 1;
}

void app_tick(void)
{
    static double last;
    static double theme_check;
    static int last_dark = -1;
    double now = (double)GetTickCount64() / 1000.0;
    float dt = last > 0 ? (float)(now - last) : 0.016f;
    int i, active_jobs = 0;
    if (dt < 0) dt = 0;
    if (dt > 0.2f) dt = 0.2f;
    last = now;
    app.now = now;
    if (app.theme == THEME_AUTO && now - theme_check > 2.0) {
        int dark;
        theme_check = now;
        dark = theme_system_dark();
        if (dark != last_dark) {
            last_dark = dark;
            theme_set(THEME_AUTO);
        }
    }
    if (app.fade < 1.0f) {
        app.fade += dt * 4.0f;
        if (app.fade > 1.0f) app.fade = 1.0f;
    }
    for (i = 0; i < app.toast_n; i++) {
        app.toasts[i].t += dt;
        if (app.toasts[i].t > app.toasts[i].life) {
            memmove(&app.toasts[i], &app.toasts[i + 1], sizeof(Toast) * (size_t)(app.toast_n - i - 1));
            app.toast_n--;
            i--;
        }
    }
    /* 拉取状态 */
    if (app.loading) {
        int pending = 0, total = 0;
        for (i = 0; i < app.source_n; i++) {
            if (app.sources[i].enabled) {
                total++;
                if (app.sources[i].status == ST_LOADING) pending++;
            }
        }
        if (pending > 0 && app.fetch_started > 0 && now - app.fetch_started > 30.0) {
            /* 超时兜底：网络卡住时不能让界面永远停在加载中 */
            for (i = 0; i < app.source_n; i++) {
                if (app.sources[i].status == ST_LOADING) {
                    app.sources[i].status = ST_FAIL;
                    snprintf(app.sources[i].msg, sizeof(app.sources[i].msg), "%s", tr("加载超时"));
                }
            }
            pending = 0;
            InterlockedExchange(&g_fetch_left, 0);
            app_toast(tr("部分插件源加载超时"), 2);
        }
        if (pending == 0) {
            char buf[160];
            app.loading = 0;
            app.loaded_once = 1;
            app_plugin_lock();
            app_rebuild_categories();
            app_plugin_unlock();
            app_scan_installed();
            snprintf(buf, sizeof(buf), "%s %d %s", tr("已加载"), app.plugin_n, tr("个插件"));
            app_toast(buf, 1);
            pb_log("fetch all done: %d plugins, %d sources", app.plugin_n, total);
        }
    }
    /* 安装任务 */
    for (i = 0; i < PB_MAX_JOBS; i++) {
        DlJob* j = &app.jobs[i];
        if (j->active && j->done) {
            char buf[300];
            if (j->ok) {
                snprintf(buf, sizeof(buf), "%s", tr("安装完成"));
                app_toast(buf, 1);
                app_scan_installed();
            } else {
                snprintf(buf, sizeof(buf), "%s: %s", tr("安装失败"), j->msg);
                app_toast(buf, 3);
            }
            j->active = 0;
            j->done = 0;
        }
        if (j->active) active_jobs++;
    }
    if (app.busy && !app.loading && active_jobs == 0) app.busy = 0;
    if (app.busy && app.loading) app.busy = 1;
}

/* 页面分发 */
void app_draw(Ui* u)
{
    if (!app.declared) {
        view_decl(u);
        app_draw_toasts(u);
        return;
    }
    app_draw_titlebar(u);
    app_draw_sidebar(u);
    app_draw_topbar(u, "", "");
    {
        int blocking = (app.cart_open || app.pick_plugin >= 0 || app.detail >= 0);
        if (blocking) {
            gfx_fill(ui_gfx(u), app_body(), th.bg, 0);
        } else {
            switch (app.page) {
            case PAGE_MARKET:    view_market(u); break;
            case PAGE_INSTALLED: view_installed(u); break;
            case PAGE_SERVERS:   view_servers(u); break;
            case PAGE_SOURCES:   view_sources(u); break;
            case PAGE_SETTINGS:  view_settings(u); break;
            default: break;
            }
        }
    }
    app_draw_toasts(u);
    app_draw_overlays(u);
}

void app_reset_all(void)
{
    char path[PB_MAX_PATH];
    cfg_path(path, sizeof(path));
    fs_remove_file(path);
    memset(app.servers, 0, sizeof(app.servers));
    app.server_n = 0;
    app.default_server = -1;
    app.source_n = 0;
    app.declared = 0;
    app.cart_n = 0;
    app.plugin_n = 0;
    app.page = PAGE_DECL;
    theme_set(THEME_MIUIX);
    i18n_set(0);
    cfg_save();
    app_toast(tr("已重置全部数据"), 1);
}
