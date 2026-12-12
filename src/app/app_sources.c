/* 插件源适配：同步拉取四种市场源，安装前补齐下载直链 */
#include <ctype.h>

#include "app.h"
#include "http.h"
#include "json.h"
#include "str.h"

/* 源类型，与 app_source_kind 的返回值一致：0 pb 1 modrinth 2 hangar 3 github */
enum { SRC_PB = 0, SRC_MODRINTH = 1, SRC_HANGAR = 2, SRC_GITHUB = 3 };

/* 解析结果，被新一轮拉取取代时不算失败，也不改源状态 */
enum { PARSE_FAIL = 0, PARSE_OK = 1, PARSE_STALE = -1 };

/* 摘要保留字节数，超出按 UTF-8 边界截断 */
#define SRC_DESC_BYTES   200
/* 单个源一次最多处理的条目数，防止异常响应吃满内存 */
#define SRC_MAX_ITEMS    200
/* modrinth 批量版本接口单次上限 */
#define SRC_MR_BATCH     100
/* 批量版本最多分几批 */
#define SRC_MR_ROOTS     ((SRC_MAX_ITEMS + SRC_MR_BATCH - 1) / SRC_MR_BATCH)
/* hangar 搜索阶段只给前若干条补版本，其余交给 source_resolve */
#define SRC_HANGAR_VERS  12

/* 统一 UA，Modrinth 与 GitHub 都要求能识别调用方 */
#define SRC_UA "PluginBox/" PB_VERSION " (https://github.com/VIPDKL/PluginBox)"
#define SRC_HDR_JSON "Accept: application/json\r\nUser-Agent: " SRC_UA "\r\n"
#define SRC_HDR_GH   "Accept: application/vnd.github+json\r\nUser-Agent: " SRC_UA "\r\n"

#define MR_API      "https://api.modrinth.com/v2"
#define HANGAR_API  "https://hangar.papermc.io/api/v1"
#define GH_API      "https://api.github.com"

/* 安全拷贝，始终留出结尾 0 */
static void put_str(char* dst, int cap, const char* s)
{
    int n;

    if (!dst || cap <= 0) {
        return;
    }
    if (!s) {
        dst[0] = 0;
        return;
    }
    n = (int)strlen(s);
    if (n > cap - 1) {
        n = cap - 1;
    }
    memcpy(dst, s, (size_t)n);
    dst[n] = 0;
}

/* 摘要按 200 字节截断并回到 UTF-8 字符边界 */
static void put_desc(Plugin* p, const char* s)
{
    put_str(p->desc, (int)sizeof(p->desc), s);
    str_truncate_utf8(p->desc, SRC_DESC_BYTES);
}

/* 取字符串字段，缺失或类型不符返回空串 */
static const char* jstr(const JVal* o, const char* key)
{
    return json_str(json_get(o, key), "");
}

/* 取字符串字段，主字段为空时退回别名 */
static const char* jstr_alias(const JVal* o, const char* key, const char* alias)
{
    const char* v = jstr(o, key);

    if (!v[0] && alias) {
        v = jstr(o, alias);
    }
    return v;
}

/* 取大小字段，兼容数字与数字字符串 */
static long long jsize(const JVal* o, const char* key)
{
    const JVal* v = json_get(o, key);

    if (!v) {
        return 0;
    }
    if (v->t == JNUM) {
        return json_ll(v, 0);
    }
    if (v->t == JSTR) {
        return atoll(json_str(v, "0"));
    }
    return 0;
}

/* 只接受绝对地址，相对地址一律当作不可用 */
static int url_is_abs(const char* s)
{
    return str_istarts(s, "http://") || str_istarts(s, "https://");
}

/* GET 并解析 JSON。code 可为空，用于回传 HTTP 状态码 */
/* 为 GitHub 资源生成多个镜像候选，依次尝试 */
static int build_mirrors(const char* url, char out[5][900])
{
    static const char* raw_host = "raw.githubusercontent.com/";
    static const char* js_host = "cdn.jsdelivr.net/gh/";
    static const char* cdn_hosts[3] = { "fastly.jsdelivr.net", "gcore.jsdelivr.net", "cdn.jsdelivr.net" };
    const char* p;
    int n = 0;
    char user[128];
    char repo[128];
    char rest[600];
    int i;

    snprintf(out[n++], 900, "%s", url);
    p = strstr(url, raw_host);
    if (p) {
        const char* s1;
        const char* s2;
        int lu, lr;
        p += strlen(raw_host);
        s1 = strchr(p, '/');
        if (!s1) return n;
        s2 = strchr(s1 + 1, '/');
        if (!s2) return n;
        lu = (int)(s1 - p);
        lr = (int)(s2 - s1 - 1);
        if (lu <= 0 || lu >= (int)sizeof(user) || lr <= 0 || lr >= (int)sizeof(repo)) return n;
        memcpy(user, p, (size_t)lu);
        user[lu] = 0;
        memcpy(repo, s1 + 1, (size_t)lr);
        repo[lr] = 0;
        snprintf(rest, sizeof(rest), "%s", s2 + 1);
        for (i = 0; i < 3 && n < 5; i++) {
            snprintf(out[n], 900, "https://%s/gh/%s/%s@%s", cdn_hosts[i], user, repo, rest);
            n++;
        }
        return n;
    }
    p = strstr(url, js_host);
    if (p) {
        const char* s1;
        const char* s2;
        int lu, lr;
        char tail[600];
        p += strlen(js_host);
        s1 = strchr(p, '/');
        if (!s1) return n;
        s2 = strchr(s1 + 1, '@');
        if (!s2) return n;
        lu = (int)(s1 - p);
        lr = (int)(s2 - s1 - 1);
        if (lu <= 0 || lu >= (int)sizeof(user) || lr <= 0 || lr >= (int)sizeof(repo)) return n;
        memcpy(user, p, (size_t)lu);
        user[lu] = 0;
        memcpy(repo, s1 + 1, (size_t)lr);
        repo[lr] = 0;
        snprintf(tail, sizeof(tail), "%s", s2 + 1);
        for (i = 0; i < 3 && n < 5; i++) {
            snprintf(out[n], 900, "https://%s/gh/%s/%s@%s", cdn_hosts[i], user, repo, tail);
            n++;
        }
        if (n < 5) {
            snprintf(out[n], 900, "https://raw.githubusercontent.com/%s/%s/%s", user, repo, tail);
            n++;
        }
    }
    return n;
}

static JVal* get_json(const char* url, const char* headers, char* err, int errlen,
                      int* code)
{
    HttpResp r;
    JVal* root;
    char perr[200];

    if (code) {
        *code = 0;
    }
    if (!err) {
        err = perr;
        errlen = (int)sizeof(perr);
    }
    err[0] = 0;
    if (!url || !url[0]) {
        snprintf(err, (size_t)errlen, "地址为空");
        return NULL;
    }
    http_resp_init(&r);
    if (http_get(url, headers, &r, perr, sizeof(perr)) != 0) {
        char mirrors[5][900];
        int mn = build_mirrors(url, mirrors);
        int mi;
        http_resp_free(&r);
        /* 原始地址失败时按镜像顺序重试 */
        for (mi = 1; mi < mn; mi++) {
            http_resp_init(&r);
            if (http_get(mirrors[mi], headers, &r, perr, sizeof(perr)) == 0) break;
            http_resp_free(&r);
        }
        if (mi >= mn) {
            snprintf(err, (size_t)errlen, "%s", perr[0] ? perr : "网络请求失败");
            return NULL;
        }
    }
    if (code) {
        *code = r.code;
    }
    if (r.code < 200 || r.code >= 300) {
        snprintf(err, (size_t)errlen, "HTTP %d", r.code);
        http_resp_free(&r);
        return NULL;
    }
    perr[0] = 0;
    root = json_parse(buf_cstr(&r.body), r.body.len, perr, sizeof(perr));
    if (!root) {
        snprintf(err, (size_t)errlen, "%s", perr[0] ? perr : "JSON 解析失败");
    }
    http_resp_free(&r);
    return root;
}

/* 代次变了说明主线程开始了新一轮拉取，本线程立即收手 */
static int is_stale(int gen)
{
    return gen != app_fetch_generation();
}

/* 分类映射表，先精确命中，再按关键词兜底 */
typedef struct CatRule {
    const char* key;
    const char* cn;
} CatRule;

static const CatRule k_cat_exact[] = {
    /* Modrinth 分类 */
    { "adventure",       "玩法" },
    { "cursed",          "玩法" },
    { "decoration",      "世界" },
    { "economy",         "经济" },
    { "equipment",       "玩法" },
    { "food",            "玩法" },
    { "game-mechanics",  "玩法" },
    { "library",         "工具" },
    { "magic",           "玩法" },
    { "management",      "管理" },
    { "minigame",        "玩法" },
    { "mobs",            "玩法" },
    { "optimization",    "工具" },
    { "social",          "聊天" },
    { "storage",         "管理" },
    { "technology",      "工具" },
    { "transportation",  "传送" },
    { "utility",         "工具" },
    { "worldgen",        "世界" },
    { "parkour",         "玩法" },
    { "pvp",             "玩法" },
    { "anticheat",       "保护" },
    /* Hangar 分类 */
    { "admin_tools",     "管理" },
    { "chat",            "聊天" },
    { "dev_tools",       "工具" },
    { "games",           "玩法" },
    { "gameplay",        "玩法" },
    { "misc",            "其他" },
    { "role_playing",    "玩法" },
    { "world_management", "世界" }
};

/* 加载器与游戏版本文档标签，不能当分类用 */
static const char* const k_cat_loader[] = {
    "bukkit", "spigot", "paper", "purpur", "folia", "sponge", "fabric",
    "forge", "quilt", "neoforge", "velocity", "waterfall", "bungeecord",
    "geyser", "java-agent", "nilloader", "babric", "bta-babric",
    "datapack", "mod", "plugin", "unknown"
};

/* 关键词兜底表，按顺序命中，越具体越靠前 */
static const CatRule k_cat_words[] = {
    { "聊天", "聊天" }, { "chat", "聊天" }, { "message", "聊天" },
    { "motd", "聊天" }, { "discord", "聊天" }, { "prefix", "聊天" },
    { "传送", "传送" }, { "teleport", "传送" }, { "warp", "传送" },
    { "spawn", "传送" }, { "portal", "传送" },
    { "经济", "经济" }, { "econom", "经济" }, { "shop", "经济" },
    { "market", "经济" }, { "money", "经济" }, { "bank", "经济" },
    { "trade", "经济" }, { "auction", "经济" }, { "currency", "经济" },
    { "保护", "保护" }, { "protect", "保护" }, { "claim", "保护" },
    { "grief", "保护" }, { "guard", "保护" }, { "security", "保护" },
    { "jail", "保护" }, { "ban", "保护" },
    { "世界", "世界" }, { "world", "世界" }, { "terrain", "世界" },
    { "chunk", "世界" }, { "biome", "世界" }, { "generat", "世界" },
    { "region", "世界" }, { "backup", "世界" },
    { "玩法", "玩法" }, { "game", "玩法" }, { "arena", "玩法" },
    { "rpg", "玩法" }, { "quest", "玩法" }, { "adventure", "玩法" },
    { "mechanic", "玩法" }, { "magic", "玩法" }, { "minigame", "玩法" },
    { "管理", "管理" }, { "admin", "管理" }, { "manage", "管理" },
    { "moderat", "管理" }, { "permission", "管理" }, { "command", "管理" },
    { "staff", "管理" }, { "rank", "管理" },
    { "工具", "工具" }, { "tool", "工具" }, { "util", "工具" },
    { "api", "工具" }, { "librar", "工具" }, { "dev", "工具" },
    { "hologram", "工具" }, { "placeholder", "工具" }
};

/* 判断是否加载器标签 */
static int cat_is_loader(const char* raw)
{
    int i;
    int n = (int)(sizeof(k_cat_loader) / sizeof(k_cat_loader[0]));

    for (i = 0; i < n; i++) {
        if (str_ieq(raw, k_cat_loader[i])) {
            return 1;
        }
    }
    return 0;
}

/* 单个分类值映射成中文，无法判断返回 NULL */
static const char* cat_map(const char* raw)
{
    char low[96];
    int i, n = 0;
    int cnt;

    if (!raw || !raw[0]) {
        return NULL;
    }
    for (i = 0; raw[i] && n < (int)sizeof(low) - 1; i++) {
        unsigned char c = (unsigned char)raw[i];

        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c + ('a' - 'A'));
        }
        low[n++] = (char)c;
    }
    low[n] = 0;
    str_trim(low);
    if (!low[0]) {
        return NULL;
    }
    cnt = (int)(sizeof(k_cat_exact) / sizeof(k_cat_exact[0]));
    for (i = 0; i < cnt; i++) {
        if (strcmp(low, k_cat_exact[i].key) == 0) {
            return k_cat_exact[i].cn;
        }
    }
    cnt = (int)(sizeof(k_cat_words) / sizeof(k_cat_words[0]));
    for (i = 0; i < cnt; i++) {
        if (strstr(low, k_cat_words[i].key)) {
            return k_cat_words[i].cn;
        }
    }
    return NULL;
}

/* 从标签数组里挑第一个非加载器的分类 */
static const char* cat_pick(const JVal* list)
{
    int i;
    int n = json_len(list);

    for (i = 0; i < n; i++) {
        const char* raw = json_str(json_at(list, i), "");

        if (!raw[0] || cat_is_loader(raw)) {
            continue;
        }
        {
            const char* cn = cat_map(raw);

            if (cn) {
                return cn;
            }
        }
    }
    return NULL;
}

/* 分类文字填充：先精确映射，其次保留中文原值，最后归入其他 */
static void put_category(Plugin* p, const char* raw)
{
    const char* cn;

    if (!raw || !raw[0]) {
        put_str(p->category, (int)sizeof(p->category), "其他");
        return;
    }
    if (cat_is_loader(raw)) {
        put_str(p->category, (int)sizeof(p->category), "其他");
        return;
    }
    cn = cat_map(raw);
    if (cn) {
        put_str(p->category, (int)sizeof(p->category), cn);
        return;
    }
    /* 自定义源可能直接写中文分类，非 ASCII 视为已经是可读文字 */
    if ((unsigned char)raw[0] >= 0x80) {
        put_str(p->category, (int)sizeof(p->category), raw);
        return;
    }
    put_str(p->category, (int)sizeof(p->category), "其他");
}

/* 自定义源的 kind 字段映射成分类 */
static const char* cat_from_kind(const char* kind)
{
    if (str_ieq(kind, "bedrock")) {
        return "基岩版";
    }
    if (str_ieq(kind, "java")) {
        return "Java版";
    }
    return NULL;
}

/* modrinth：从版本对象取版本号与主文件 */
static void mr_apply_files(const JVal* v, Plugin* p)
{
    const JVal* files;
    const JVal* f;
    int k;
    int fn;
    int pick = -1;

    if (!v || v->t != JOBJ) {
        return;
    }
    if (jstr(v, "version_number")[0]) {
        put_str(p->version, (int)sizeof(p->version), jstr(v, "version_number"));
    }
    files = json_get(v, "files");
    fn = json_len(files);
    for (k = 0; k < fn; k++) {
        if (json_bool(json_get(json_at(files, k), "primary"), 0)) {
            pick = k;
            break;
        }
    }
    if (pick < 0 && fn > 0) {
        pick = 0;
    }
    if (pick < 0) {
        return;
    }
    f = json_at(files, pick);
    put_str(p->dl, (int)sizeof(p->dl), jstr(f, "url"));
    put_str(p->file_name, (int)sizeof(p->file_name), jstr(f, "filename"));
    p->size = jsize(f, "size");
}

/* modrinth：在批量结果里按版本 id 查找 */
static int mr_fill_by_id(const JVal* vroot, const char* vid, Plugin* p)
{
    int i;
    int n = json_len(vroot);

    for (i = 0; i < n; i++) {
        const JVal* v = json_at(vroot, i);

        if (!v || v->t != JOBJ) {
            continue;
        }
        if (vid && vid[0] && strcmp(jstr(v, "id"), vid) != 0) {
            continue;
        }
        mr_apply_files(v, p);
        return 1;
    }
    return 0;
}

/* modrinth：分批拉取版本详情，最多 SRC_MR_ROOTS 批 */
static int mr_load_versions(const char** vids, int n, int gen,
                            JVal** roots, int* root_n)
{
    int i;
    char err[200];

    *root_n = 0;
    for (i = 0; i < n && *root_n < SRC_MR_ROOTS; i += SRC_MR_BATCH) {
        Buf ids, url;
        int j;
        int end = i + SRC_MR_BATCH;

        if (end > n) {
            end = n;
        }
        if (is_stale(gen)) {
            return PARSE_STALE;
        }
        buf_init(&ids);
        buf_init(&url);
        buf_addc(&ids, '[');
        for (j = i; j < end; j++) {
            if (!vids[j] || !vids[j][0]) {
                continue;
            }
            if (ids.len > 1) {
                buf_addc(&ids, ',');
            }
            json_escape(vids[j], -1, &ids);
        }
        buf_addc(&ids, ']');
        if (ids.len > 2) {
            buf_adds(&url, MR_API "/versions?ids=");
            url_encode(buf_cstr(&ids), &url);
            roots[*root_n] = get_json(buf_cstr(&url), SRC_HDR_JSON, err, sizeof(err), NULL);
            if (roots[*root_n]) {
                (*root_n)++;
            } else {
                /* 批量失败只降级，不影响列表本身 */
                pb_log("modrinth 版本详情失败: %s", err);
            }
        }
        buf_free(&ids);
        buf_free(&url);
    }
    return PARSE_OK;
}

/* modrinth：判断版本是否适配服务端加载器 */
static int mr_server_mode(const JVal* v)
{
    static const char* const k_srv[] = {
        "paper", "spigot", "bukkit", "purpur", "folia", "sponge",
        "velocity", "waterfall", "bungeecord"
    };
    const JVal* loaders = json_get(v, "loaders");
    int i;
    int j;
    int n = json_len(loaders);

    for (i = 0; i < n; i++) {
        const char* name = json_str(json_at(loaders, i), "");

        for (j = 0; j < (int)(sizeof(k_srv) / sizeof(k_srv[0])); j++) {
            if (str_ieq(name, k_srv[j])) {
                return 1;
            }
        }
    }
    return 0;
}

/* modrinth 列表解析 */
static int parse_modrinth(const JVal* root, int idx, int gen, int* out_n,
                          char* msg, int cap)
{
    const JVal* hits = json_get(root, "hits");
    const char** vids;
    JVal* roots[SRC_MR_ROOTS];
    int root_n = 0;
    int i, n, got = 0;
    int rc;

    memset(roots, 0, sizeof(roots));
    *out_n = 0;
    if (!hits || hits->t != JARR) {
        snprintf(msg, (size_t)cap, "响应缺少 hits 数组");
        return PARSE_FAIL;
    }
    n = json_len(hits);
    if (n > SRC_MAX_ITEMS) {
        n = SRC_MAX_ITEMS;
    }
    if (n <= 0) {
        snprintf(msg, (size_t)cap, "响应没有条目");
        return PARSE_FAIL;
    }

    vids = (const char**)xcalloc((size_t)n, sizeof(*vids));
    for (i = 0; i < n; i++) {
        vids[i] = jstr(json_at(hits, i), "latest_version");
    }
    rc = mr_load_versions(vids, n, gen, roots, &root_n);
    if (rc == PARSE_STALE) {
        free(vids);
        for (i = 0; i < SRC_MR_ROOTS; i++) {
            json_free(roots[i]);
        }
        return PARSE_STALE;
    }

    for (i = 0; i < n; i++) {
        const JVal* h = json_at(hits, i);
        const char* pid;
        const char* slug;
        const JVal* tags;
        const char* cn;
        Plugin p;
        char page[300];
        int k;

        if (is_stale(gen)) {
            free(vids);
            for (k = 0; k < SRC_MR_ROOTS; k++) {
                json_free(roots[k]);
            }
            return PARSE_STALE;
        }
        if (!h || h->t != JOBJ) {
            continue;
        }
        pid = jstr(h, "project_id");
        slug = jstr(h, "slug");
        if (!pid[0] && !slug[0]) {
            continue;
        }
        memset(&p, 0, sizeof(p));
        put_str(p.id, (int)sizeof(p.id), pid[0] ? pid : slug);
        put_str(p.name, (int)sizeof(p.name), jstr(h, "title"));
        if (!p.name[0]) {
            put_str(p.name, (int)sizeof(p.name), slug[0] ? slug : pid);
        }
        put_str(p.icon, (int)sizeof(p.icon), jstr(h, "icon_url"));
        {
            const JVal* vs = json_get(h, "versions");
            int vn = json_len(vs);
            int vi;
            p.versions[0] = 0;
            for (vi = 0; vi < vn && strlen(p.versions) < 300; vi++) {
                const char* v = json_str(json_at(vs, vi), "");
                if (!v[0]) continue;
                if (p.versions[0]) strncat(p.versions, ", ", sizeof(p.versions) - strlen(p.versions) - 1);
                strncat(p.versions, v, sizeof(p.versions) - strlen(p.versions) - 1);
            }
        }
        put_str(p.author, (int)sizeof(p.author), jstr(h, "author"));
        put_desc(&p, jstr(h, "description"));
        /* 分类优先看 display_categories，再退回 categories */
        tags = json_get(h, "display_categories");
        cn = cat_pick(tags);
        if (!cn) {
            cn = cat_pick(json_get(h, "categories"));
        }
        put_str(p.category, (int)sizeof(p.category), cn ? cn : "其他");
        if (slug[0]) {
            snprintf(page, sizeof(page), "https://modrinth.com/plugin/%s", slug);
        } else {
            snprintf(page, sizeof(page), "https://modrinth.com/project/%s", pid);
        }
        put_str(p.page, (int)sizeof(p.page), page);
        for (k = 0; k < root_n; k++) {
            if (mr_fill_by_id(roots[k], vids[i], &p)) {
                break;
            }
        }
        if (!p.version[0]) {
            put_str(p.version, (int)sizeof(p.version), "latest");
        }
        p.src = idx;
        p.state = 0;
        app_plugin_add(&p);
        got++;
    }
    free(vids);
    for (i = 0; i < SRC_MR_ROOTS; i++) {
        json_free(roots[i]);
    }
    if (got == 0) {
        snprintf(msg, (size_t)cap, "未解析到插件");
        return PARSE_FAIL;
    }
    *out_n = got;
    return PARSE_OK;
}

/* hangar：从源地址取平台名，缺省 PAPER */
static void hangar_platform(const char* url, char* out, int cap)
{
    const char* p;
    int n = 0;

    put_str(out, cap, "PAPER");
    if (!url) {
        return;
    }
    p = strstr(url, "platform=");
    if (!p) {
        return;
    }
    p += 9;
    while (p[n] && p[n] != '&' && n < cap - 1) {
        out[n] = (char)toupper((unsigned char)p[n]);
        n++;
    }
    out[n] = 0;
    if (!out[0]) {
        put_str(out, cap, "PAPER");
    }
}

/* hangar：取指定平台的下载块 */
static const JVal* hangar_dl(const JVal* downloads, const char* plat)
{
    const JVal* d;

    if (!downloads || downloads->t != JOBJ) {
        return NULL;
    }
    d = json_get(downloads, plat);
    if (d && d->t == JOBJ) {
        return d;
    }
    d = json_get(downloads, "PAPER");
    if (d && d->t == JOBJ) {
        return d;
    }
    return NULL;
}

/* hangar：在版本列表里挑第一个可直下的版本 */
static int hangar_fill(const JVal* list, const char* plat, Plugin* p)
{
    int i;
    int n = json_len(list);

    for (i = 0; i < n; i++) {
        const JVal* v = json_at(list, i);
        const JVal* dl;
        const JVal* info;
        const char* url;
        const char* ver;

        if (!v || v->t != JOBJ) {
            continue;
        }
        dl = hangar_dl(json_get(v, "downloads"), plat);
        if (!dl) {
            continue;
        }
        url = jstr(dl, "downloadUrl");
        if (!url[0]) {
            /* 只有 externalUrl 时指向站外页面，不能当直链用 */
            continue;
        }
        put_str(p->dl, (int)sizeof(p->dl), url);
        info = json_get(dl, "fileInfo");
        put_str(p->file_name, (int)sizeof(p->file_name), jstr(info, "name"));
        p->size = jsize(info, "sizeBytes");
        ver = jstr(v, "name");
        if (ver[0]) {
            put_str(p->version, (int)sizeof(p->version), ver);
        }
        return 1;
    }
    return 0;
}

/* hangar：查一个项目的版本列表并填直链 */
static int hangar_versions(const char* owner, const char* slug, const char* plat,
                           Plugin* p)
{
    Buf url;
    JVal* root;
    char err[200];
    int rc = -1;

    buf_init(&url);
    buf_adds(&url, HANGAR_API "/projects/");
    url_encode(owner, &url);
    buf_addc(&url, '/');
    url_encode(slug, &url);
    buf_adds(&url, "/versions?limit=5&platform=");
    buf_adds(&url, plat);
    root = get_json(buf_cstr(&url), SRC_HDR_JSON, err, sizeof(err), NULL);
    buf_free(&url);
    if (!root) {
        pb_log("hangar 版本失败 %s/%s: %s", owner, slug, err);
        return -1;
    }
    if (hangar_fill(json_get(root, "result"), plat, p)) {
        rc = 0;
    }
    json_free(root);
    return rc;
}

/* hangar 列表解析 */
static int parse_hangar(const JVal* root, int idx, int gen, const Source* s,
                        int* out_n, char* msg, int cap)
{
    const JVal* list = json_get(root, "result");
    char plat[24];
    int i, n, got = 0;

    *out_n = 0;
    if (!list || list->t != JARR) {
        snprintf(msg, (size_t)cap, "响应缺少 result 数组");
        return PARSE_FAIL;
    }
    n = json_len(list);
    if (n > SRC_MAX_ITEMS) {
        n = SRC_MAX_ITEMS;
    }
    hangar_platform(s ? s->url : "", plat, (int)sizeof(plat));

    for (i = 0; i < n; i++) {
        const JVal* it = json_at(list, i);
        const JVal* ns;
        const char* owner;
        const char* slug;
        Plugin p;
        char idbuf[160];
        char page[300];

        if (is_stale(gen)) {
            return PARSE_STALE;
        }
        if (!it || it->t != JOBJ) {
            continue;
        }
        ns = json_get(it, "namespace");
        owner = jstr(ns, "owner");
        slug = jstr(ns, "slug");
        if (!owner[0] || !slug[0]) {
            continue;
        }
        memset(&p, 0, sizeof(p));
        snprintf(idbuf, sizeof(idbuf), "%s/%s", owner, slug);
        put_str(p.id, (int)sizeof(p.id), idbuf);
        put_str(p.name, (int)sizeof(p.name), jstr(it, "name"));
        if (!p.name[0]) {
            put_str(p.name, (int)sizeof(p.name), slug);
        }
        put_str(p.icon, (int)sizeof(p.icon), jstr(it, "avatarUrl"));
        put_str(p.author, (int)sizeof(p.author), owner);
        put_str(p.version, (int)sizeof(p.version), "latest");
        put_desc(&p, jstr(it, "description"));
        put_category(&p, jstr(it, "category"));
        snprintf(page, sizeof(page), "https://hangar.papermc.io/%s/%s", owner, slug);
        put_str(p.page, (int)sizeof(p.page), page);
        /* 只给前若干条补版本，其余安装时由 source_resolve 补 */
        if (i < SRC_HANGAR_VERS) {
            hangar_versions(owner, slug, plat, &p);
        }
        p.src = idx;
        p.state = 0;
        app_plugin_add(&p);
        got++;
    }
    if (got == 0) {
        snprintf(msg, (size_t)cap, "未解析到插件");
        return PARSE_FAIL;
    }
    *out_n = got;
    return PARSE_OK;
}

/* github 列表解析，搜索阶段只填元数据 */
static int parse_github(const JVal* root, int idx, int gen, int* out_n,
                        char* msg, int cap)
{
    const JVal* items = json_get(root, "items");
    int i, n, got = 0;

    *out_n = 0;
    if (!items || items->t != JARR) {
        const char* m = jstr(root, "message");

        if (str_icontains(m, "rate limit")) {
            snprintf(msg, (size_t)cap, "GitHub 限流，稍后再试");
        } else if (m[0]) {
            snprintf(msg, (size_t)cap, "%s", m);
        } else {
            snprintf(msg, (size_t)cap, "响应缺少 items 数组");
        }
        return PARSE_FAIL;
    }
    n = json_len(items);
    if (n > SRC_MAX_ITEMS) {
        n = SRC_MAX_ITEMS;
    }
    for (i = 0; i < n; i++) {
        const JVal* it = json_at(items, i);
        const char* full;
        const char* name;
        Plugin p;
        char fname[180];

        if (is_stale(gen)) {
            return PARSE_STALE;
        }
        if (!it || it->t != JOBJ) {
            continue;
        }
        full = jstr(it, "full_name");
        name = jstr(it, "name");
        if (!full[0] && !name[0]) {
            continue;
        }
        memset(&p, 0, sizeof(p));
        put_str(p.id, (int)sizeof(p.id), full[0] ? full : name);
        put_str(p.icon, (int)sizeof(p.icon), jstr(json_get(it, "owner"), "avatar_url"));
        put_str(p.name, (int)sizeof(p.name), name[0] ? name : full);
        put_str(p.author, (int)sizeof(p.author), jstr(json_get(it, "owner"), "login"));
        put_desc(&p, jstr(it, "description"));
        put_str(p.category, (int)sizeof(p.category), "基岩版");
        put_str(p.page, (int)sizeof(p.page), jstr(it, "html_url"));
        snprintf(fname, sizeof(fname), "%s.phar", p.name);
        put_str(p.file_name, (int)sizeof(p.file_name), fname);
        put_str(p.version, (int)sizeof(p.version), "latest");
        /* 直链要查 release，搜索阶段一律留空，改由 source_resolve 补 */
        p.src = idx;
        p.state = 0;
        app_plugin_add(&p);
        got++;
    }
    if (got == 0) {
        snprintf(msg, (size_t)cap, "未解析到插件");
        return PARSE_FAIL;
    }
    *out_n = got;
    return PARSE_OK;
}

/* pb 自定义源解析，兼容别名 dl/desc/file */
static int parse_pb(const JVal* root, int idx, int gen, int* out_n,
                    char* msg, int cap)
{
    const JVal* list = root;
    int i, n, got = 0;

    *out_n = 0;
    if (!root) {
        snprintf(msg, (size_t)cap, "响应为空");
        return PARSE_FAIL;
    }
    if (root->t == JOBJ) {
        list = json_get(root, "plugins");
    }
    if (!list || list->t != JARR) {
        snprintf(msg, (size_t)cap, "缺少 plugins 数组");
        return PARSE_FAIL;
    }
    n = json_len(list);
    if (n > SRC_MAX_ITEMS) {
        n = SRC_MAX_ITEMS;
    }
    for (i = 0; i < n; i++) {
        const JVal* it = json_at(list, i);
        const char* dl;
        const char* kind;
        const char* cn;
        Plugin p;

        if (is_stale(gen)) {
            return PARSE_STALE;
        }
        if (!it || it->t != JOBJ) {
            continue;
        }
        dl = jstr_alias(it, "download", "dl");
        /* 相对地址无法下载，整条跳过并记录 */
        if (dl[0] && !url_is_abs(dl)) {
            pb_log("自定义源跳过相对地址: %s", dl);
            continue;
        }
        memset(&p, 0, sizeof(p));
        put_str(p.id, (int)sizeof(p.id), jstr(it, "id"));
        put_str(p.name, (int)sizeof(p.name), jstr(it, "name"));
        put_str(p.author, (int)sizeof(p.author), jstr(it, "author"));
        put_str(p.version, (int)sizeof(p.version), jstr(it, "version"));
        put_desc(&p, jstr_alias(it, "description", "desc"));
        put_str(p.dl, (int)sizeof(p.dl), dl);
        put_str(p.file_name, (int)sizeof(p.file_name), jstr_alias(it, "filename", "file"));
        put_str(p.icon, (int)sizeof(p.icon), jstr_alias(it, "icon", "avatar"));
        if (!p.file_name[0] && dl[0]) {
            const char* base = str_basename(dl);
            const char* q = strchr(base, '?');
            int bn = q ? (int)(q - base) : (int)strlen(base);

            if (bn > 0 && bn < (int)sizeof(p.file_name)) {
                memcpy(p.file_name, base, (size_t)bn);
                p.file_name[bn] = 0;
            }
        }
        p.size = jsize(it, "size");
        put_str(p.page, (int)sizeof(p.page), jstr(it, "page"));
        if (!p.page[0]) {
            put_str(p.page, (int)sizeof(p.page), jstr(it, "homepage"));
        }
        kind = jstr(it, "kind");
        cn = cat_from_kind(kind);
        if (jstr(it, "category")[0]) {
            put_category(&p, jstr(it, "category"));
        } else if (cn) {
            put_str(p.category, (int)sizeof(p.category), cn);
        } else {
            put_str(p.category, (int)sizeof(p.category), "其他");
        }
        if (!p.id[0]) {
            put_str(p.id, (int)sizeof(p.id), p.name);
        }
        if (!p.name[0]) {
            put_str(p.name, (int)sizeof(p.name),
                    p.file_name[0] ? p.file_name : p.id);
        }
        if (!p.id[0] && !p.name[0] && !dl[0]) {
            continue;
        }
        p.src = idx;
        p.state = 0;
        app_plugin_add(&p);
        got++;
    }
    if (got == 0) {
        snprintf(msg, (size_t)cap, "未解析到插件");
        return PARSE_FAIL;
    }
    *out_n = got;
    return PARSE_OK;
}

/* 覆盖或追加 offset 参数，用于翻页 */
static void set_offset_param(char* url, int cap, int offset)
{
    char num[32];
    char* p;
    size_t len;
    snprintf(num, sizeof(num), "offset=%d", offset);
    p = strstr(url, "offset=");
    if (p) {
        char* end = p;
        size_t nlen = strlen(num);
        while (*end && *end != '&') end++;
        len = strlen(end);
        if ((size_t)(p - url) + nlen + len + 1 < (size_t)cap) {
            memmove(p + nlen, end, len + 1);
            memcpy(p, num, nlen);
        }
        return;
    }
    len = strlen(url);
    if (len + strlen(num) + 2 < (size_t)cap) {
        url[len++] = strchr(url, '?') ? '&' : '?';
        memcpy(url + len, num, strlen(num) + 1);
    }
}

/* 同步拉取第 idx 个源，成功返回 0 */
int source_fetch(int idx)
{
    Source* s;
    JVal* root;
    char err[240];
    char msg[160];
    int kind, n = 0, ok, gen, code = 0;

    if (idx < 0 || idx >= app.source_n) {
        return -1;
    }
    s = &app.sources[idx];
    /* 进入时锁定代次，之后任何时刻变了都作废本次结果 */
    gen = app_fetch_generation();
    msg[0] = 0;
    if (!s->url[0]) {
        pb_log("源 %d 未配置地址", idx);
        app_source_finish(idx, 0, "源地址为空");
        return -1;
    }
    if (!url_is_abs(s->url)) {
        pb_log("源 %d 地址不支持: %s", idx, s->url);
        app_source_finish(idx, 0, "仅支持 http/https 源地址");
        return -1;
    }
    kind = app_source_kind(s);
    {
        char req_url[900];
        snprintf(req_url, sizeof(req_url), "%s", s->url);
        if (s->offset > 0) set_offset_param(req_url, (int)sizeof(req_url), s->offset);
        root = get_json(req_url, kind == SRC_GITHUB ? SRC_HDR_GH : SRC_HDR_JSON,
                        err, sizeof(err), &code);
    }
    if (!root) {
        if (kind == SRC_GITHUB && (code == 403 || code == 429)) {
            put_str(msg, (int)sizeof(msg), "GitHub 限流，稍后再试");
        } else {
            put_str(msg, (int)sizeof(msg), err);
        }
        pb_log("源 %d 拉取失败: %s", idx, msg);
        if (!is_stale(gen)) {
            app_source_finish(idx, 0, msg);
        }
        return -1;
    }
    if (is_stale(gen)) {
        pb_log("源 %d 已被新一轮拉取取代，丢弃结果", idx);
        json_free(root);
        return -1;
    }
    switch (kind) {
    case SRC_MODRINTH:
        ok = parse_modrinth(root, idx, gen, &n, msg, (int)sizeof(msg));
        break;
    case SRC_HANGAR:
        ok = parse_hangar(root, idx, gen, s, &n, msg, (int)sizeof(msg));
        break;
    case SRC_GITHUB:
        ok = parse_github(root, idx, gen, &n, msg, (int)sizeof(msg));
        break;
    default:
        ok = parse_pb(root, idx, gen, &n, msg, (int)sizeof(msg));
        break;
    }
    json_free(root);
    if (ok == PARSE_STALE) {
        pb_log("源 %d 解析中途被新一轮拉取取代", idx);
        return -1;
    }
    if (ok != PARSE_OK) {
        pb_log("源 %d 解析失败: %s", idx, msg);
        app_source_finish(idx, 0, msg);
        return -1;
    }
    s->count = n;
    snprintf(msg, sizeof(msg), "%d 条", n);
    app_source_finish(idx, 1, msg);
    return 0;
}

/* modrinth 直链补齐，版本号能对上时优先用它 */
static int resolve_modrinth(Plugin* p)
{
    Buf url;
    JVal* root;
    char err[200];
    int rc = -1;
    int i;
    int n;
    int pick;

    if (!p->id[0]) {
        return -1;
    }
    buf_init(&url);
    buf_adds(&url, MR_API "/project/");
    url_encode(p->id, &url);
    buf_adds(&url, "/version");
    root = get_json(buf_cstr(&url), SRC_HDR_JSON, err, sizeof(err), NULL);
    buf_free(&url);
    if (!root) {
        pb_log("modrinth 补链失败 %s: %s", p->id, err);
        return -1;
    }
    n = json_len(root);
    /* 同版本号可能同时有 fabric/neoforge/paper 多个文件，优先服务端加载器 */
    {
        int has_ver = (p->version[0] != 0 && strcmp(p->version, "latest") != 0);
        int same = -1;      /* 版本号一致且适配服务端 */
        int same_any = -1;  /* 版本号一致 */
        int srv = -1;       /* 仅适配服务端 */

        for (i = 0; i < n; i++) {
            const JVal* v = json_at(root, i);
            int is_srv;

            if (!v || v->t != JOBJ) {
                continue;
            }
            is_srv = mr_server_mode(v);
            if (srv < 0 && is_srv) {
                srv = i;
            }
            if (has_ver && strcmp(jstr(v, "version_number"), p->version) == 0) {
                if (same_any < 0) {
                    same_any = i;
                }
                if (is_srv) {
                    same = i;
                    break;
                }
            }
        }
        pick = (same >= 0) ? same : (same_any >= 0 ? same_any : (srv >= 0 ? srv : 0));
    }
    mr_apply_files(json_at(root, pick), p);
    if (p->dl[0]) {
        rc = 0;
    } else {
        pb_log("modrinth 没有可用文件: %s", p->id);
    }
    json_free(root);
    return rc;
}

/* hangar 直链补齐，id 形如 owner/slug */
static int resolve_hangar(Plugin* p, const Source* s)
{
    char owner[96];
    char slug[96];
    char plat[24];
    char* slash;
    int rc;

    put_str(owner, (int)sizeof(owner), p->id);
    slash = strchr(owner, '/');
    if (!slash) {
        pb_log("hangar 插件 id 缺少 owner: %s", p->id);
        return -1;
    }
    *slash = 0;
    put_str(slug, (int)sizeof(slug), slash + 1);
    if (!owner[0] || !slug[0]) {
        return -1;
    }
    hangar_platform(s ? s->url : "", plat, (int)sizeof(plat));
    rc = hangar_versions(owner, slug, plat, p);
    if (rc != 0) {
        /* 平台没命中时按 PAPER 再试一次 */
        if (strcmp(plat, "PAPER") != 0) {
            rc = hangar_versions(owner, slug, "PAPER", p);
        }
    }
    if (rc != 0) {
        pb_log("hangar 没有可下载版本: %s", p->id);
    }
    return rc;
}

/* github 直链补齐，优先 .phar，其次 .zip */
static int resolve_github(Plugin* p)
{
    Buf url;
    JVal* root;
    char err[200];
    int rc = -1;
    int code = 0;

    if (!p->id[0]) {
        return -1;
    }
    buf_init(&url);
    buf_adds(&url, GH_API "/repos/");
    buf_adds(&url, p->id);
    buf_adds(&url, "/releases/latest");
    root = get_json(buf_cstr(&url), SRC_HDR_GH, err, sizeof(err), &code);
    buf_free(&url);
    if (!root) {
        if (code == 403 || code == 429) {
            pb_log("GitHub 限流，稍后再试: %s", p->id);
        } else {
            pb_log("GitHub 无可用 release %s: %s", p->id, err);
        }
        return -1;
    }
    {
        const JVal* assets = json_get(root, "assets");
        int i;
        int n = json_len(assets);
        int phar = -1;
        int zip = -1;

        for (i = 0; i < n; i++) {
            const char* nm = jstr(json_at(assets, i), "name");

            if (!nm[0]) {
                continue;
            }
            if (phar < 0 && str_ends_iext(nm, "phar")) {
                phar = i;
            }
            if (zip < 0 && str_ends_iext(nm, "zip")) {
                zip = i;
            }
        }
        i = (phar >= 0) ? phar : zip;
        if (i >= 0) {
            const JVal* a = json_at(assets, i);
            const char* dl = jstr(a, "browser_download_url");

            if (url_is_abs(dl)) {
                put_str(p->dl, (int)sizeof(p->dl), dl);
                put_str(p->file_name, (int)sizeof(p->file_name), jstr(a, "name"));
                p->size = jsize(a, "size");
                rc = 0;
            }
        }
    }
    json_free(root);
    if (rc != 0) {
        pb_log("GitHub release 没有 .phar/.zip: %s", p->id);
    }
    return rc;
}

/* 补齐下载直链，成功返回 0（p->dl 非空） */
int source_resolve(Plugin* p)
{
    Source* s;
    int kind;

    if (!p) {
        return -1;
    }
    if (p->dl[0]) {
        return url_is_abs(p->dl) ? 0 : -1;
    }
    if (p->src < 0 || p->src >= app.source_n) {
        pb_log("插件来源下标无效: %s", p->id);
        return -1;
    }
    s = &app.sources[p->src];
    kind = app_source_kind(s);
    switch (kind) {
    case SRC_MODRINTH:
        return resolve_modrinth(p);
    case SRC_HANGAR:
        return resolve_hangar(p, s);
    case SRC_GITHUB:
        return resolve_github(p);
    default:
        break;
    }
    pb_log("自定义源缺少下载地址: %s", p->id);
    return -1;
}
