/* 应用状态、页面与业务接口 */
#ifndef PB_APP_H
#define PB_APP_H

#include "common.h"
#include "str.h"
#include "json.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "ui/widget.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PB_MAX_SERVERS 16
#define PB_MAX_SOURCES 24
#define PB_MAX_CART    64
#define PB_MAX_JOBS    8
#define PB_MAX_TOASTS  4
#define PB_MAX_INSTALLED 400

/* 布局常量，逻辑像素 */
#define PB_SIDEBAR_W  212
#define PB_TITLEBAR_H 46
#define PB_TOPBAR_H   64

typedef enum {
    PAGE_DECL = 0,
    PAGE_MARKET,
    PAGE_INSTALLED,
    PAGE_SERVERS,
    PAGE_SOURCES,
    PAGE_SETTINGS
} PageId;

enum { SRV_JAVA = 0, SRV_BEDROCK = 1 };

/* 状态值 */
enum { ST_NONE = 0, ST_LOADING = 1, ST_OK = 2, ST_FAIL = 3 };

typedef struct Server {
    char path[PB_MAX_PATH];        /* 服务器根目录 */
    char plugin_dir[PB_MAX_PATH];  /* 识别出的插件目录 */
    char name[80];
    int  kind;                     /* SRV_JAVA / SRV_BEDROCK */
    int  is_default;
} Server;

typedef struct Source {
    char name[96];
    char url[512];
    int  offset;
    int  enabled;
    int  builtin;
    int  status;
    int  count;
    char msg[160];
} Source;

typedef struct Plugin {
    char id[128];
    char name[160];
    char author[80];
    char version[40];
    char desc[600];
    char dl[900];
    char page[300];
    char category[48];
    char icon[600];
    char versions[360];
    char file_name[160];
    long long size;
    int  src;
    int  state;                    /* 0 未安装 1 可更新 2 已最新 */
    char inst_ver[40];
    char inst_file[PB_MAX_PATH];
} Plugin;

typedef struct Toast {
    char text[280];
    int  kind;      /* 0 信息 1 成功 2 警告 3 错误 */
    float life;
    float t;
} Toast;

typedef struct InstalledItem {
    char name[128];
    char version[40];
    char file[PB_MAX_PATH];
    int  server;
    int  plugin;        /* 对应市场插件下标，-1 表示本地文件 */
    int  update;        /* 0 无 1 有更新 */
} InstalledItem;

typedef struct DlJob {
    int   active;
    int   plugin;
    int   server;
    int   cancel;
    int   done;
    int   ok;
    float progress;
    long long got, total;
    char  msg[200];
    char  temp[PB_MAX_PATH];
    char  final_path[PB_MAX_PATH];
    void* thread;
} DlJob;

typedef struct App {
    int   page;
    int   declared;                /* 0 未同意声明 */
    int   lang;                    /* 0 中文 1 English */
    int   theme;                   /* ThemeId */
    int   custom_dark;
    uint32_t custom_accent;
    float custom_radius;
    float custom_scale;

    Server servers[PB_MAX_SERVERS]; int server_n;
    Source sources[PB_MAX_SOURCES]; int source_n;
    int    default_server;

    Plugin* plugins; int plugin_n; int plugin_cap;
    InstalledItem* installed; int installed_n; int installed_cap;
    int    loading;
    int    loaded_once;
    double fetch_started;
    int    fetch_gen;

    int   cart[PB_MAX_CART]; int cart_n;
    char  search[128];
    int   category;                /* -1 全部 */
    int   sort;                    /* 0 默认 1 名称 2 下载量 3 更新时间 */
    int   only_installed;
    char  locked[32][200];
    int   locked_n;
    int   show_icons;
    int   auto_translate;

    float scroll_market;
    float scroll_installed;
    float scroll_sources;
    float scroll_servers;
    float scroll_cart;

    int   detail;                  /* 详情插件下标，-1 无 */
    int   cart_open;
    int   cart_pick;               /* 为购物车选服务器的插件下标，-1 无 */
    int   pick_plugin;             /* 待选择服务器的插件下标，-1 无 */
    int   pick_from_cart;          /* 由购物车发起 */
    int   installing_all;
    int   cart_server;

    Toast toasts[PB_MAX_TOASTS]; int toast_n;
    DlJob jobs[PB_MAX_JOBS]; int job_n;

    double now;
    float  fade;                   /* 页面切换淡入 */
    int    busy;                   /* 有后台任务 */
    int    updates_checked;
    int    update_count;

    char   status[240];            /* 底部状态条文字 */
    float  status_t;
    int    request_exit;
    int    dirty;
} App;

extern App app;

/* 生命周期 */
void app_init(void);
void app_shutdown(void);
void app_tick(void);
void app_draw(Ui* u);
void app_save(void);

/* 页面 */
void view_decl(Ui* u);
void view_market(Ui* u);
void view_installed(Ui* u);
void view_servers(Ui* u);
void view_sources(Ui* u);
void view_settings(Ui* u);

/* 侧栏与顶栏由 app.c 绘制 */
Rect app_win(void);
Rect app_body(void);

/* 业务操作 */
void app_toast(const char* text, int kind);
void app_status(const char* text);
int  app_add_server(const char* root, char* msg, int cap);
void app_remove_server(int idx);
void app_set_default(int idx);
int  app_detect_plugin_dir(const char* root, char* out, int cap, int* kind);
void app_fetch_all_sources(void);
/* 追加下一页，已加载的列表保留 */
void app_fetch_more(void);
void app_fetch_source(int idx);
void app_install(int plugin_idx, int server_idx);
void app_install_cart(void);
void app_update_plugin(int plugin_idx);
void app_remove_source(int idx);
void app_check_updates(void);
/* 一键修复：版本不一致的重新安装为服务端匹配版本，旧文件删除 */
void app_repair_installed(void);
/* 更新锁定，借鉴 PrismLauncher 的单插件锁定 */
int  app_is_locked(const char* file);
void app_toggle_lock(const char* file);
void app_update_all(void);
void app_scan_installed(void);
int  app_plugin_needs_update(const Plugin* p);
void app_open_plugin_page(int idx);
void app_set_lang(int lang);
void app_set_theme(int id);
void app_reset_all(void);
void app_fmt_size(long long n, char* out, int cap);
/* 常见插件中文名，没有对应项返回 NULL */
const char* app_plugin_cn(const char* name);
/* 插件图标缓存路径，未缓存时后台下载并返回 NULL */
const char* app_icon_path(const char* url);
/* 插件描述翻译：命中缓存返回译文，否则触发后台翻译并返回 NULL */
const char* app_translate_text(const char* text);
int  app_translate_pending(const char* text);
void app_translate_init(void);
int  app_source_kind_of(const Source* s);
/* 窗口客户区逻辑尺寸，由 main.c 提供 */
void pb_view_size(float* w, float* h);
int  app_pick_target_server(int plugin_idx, int silent);
const char* app_server_label(int idx);
int  app_trusted_source_count(void);
void app_rebuild_categories(void);
const char* const* app_categories(int* count);

/* 配置读写 */
void cfg_load(void);
void cfg_save(void);

/* 供源适配器调用，带锁操作插件列表 */
void    app_plugin_lock(void);
void    app_plugin_unlock(void);
void    app_plugin_reset(void);
Plugin* app_plugin_push(void);
/* 线程安全地把一条插件追加到市场列表，推荐源适配器使用 */
void    app_plugin_add(const Plugin* p);
void    app_source_finish(int idx, int ok, const char* msg);
int     app_fetch_generation(void);
/* 在 app_sources.c 实现：同步拉取第 idx 个源 */
int     source_fetch(int idx);
/* 在 app_sources.c 实现：补齐插件下载直链 */
int     source_resolve(Plugin* p);

/* 语言 */
const char* tr(const char* key);
void i18n_set(int lang);
int  i18n_lang(void);
const char* i18n_label(int lang);
void i18n_refresh(void);

/* 内置源 */
typedef struct BuiltinSource {
    const char* name;
    const char* url;
    const char* kind;   /* pb / modrinth / hangar / poggit */
} BuiltinSource;
int app_builtin_source_count(void);
const BuiltinSource* app_builtin_source(int idx);
int app_source_kind(const Source* s);

/* 顶部提示与弹窗 */
void ui_page_title(Ui* u, const char* title, const char* sub, int icon);
void app_draw_titlebar(Ui* u);
void app_draw_sidebar(Ui* u);
void app_draw_topbar(Ui* u, const char* title, const char* sub);
void app_draw_toasts(Ui* u);
void app_draw_overlays(Ui* u);

#ifdef __cplusplus
}
#endif

#endif
