/* 插件描述翻译，带内存与磁盘缓存 */
#include <windows.h>
#include "common.h"
#include "app.h"
#include "fs.h"
#include "http.h"
#include "json.h"
#include "str.h"

#define TR_MAX_ITEMS   160
#define TR_MAX_PENDING 48
#define TR_TEXT_MAX    700

typedef struct {
    uint32_t h;
    char     text[TR_TEXT_MAX];
} TrItem;

static CRITICAL_SECTION g_tr_lock;
static int   g_tr_lock_ready;
static TrItem g_tr[TR_MAX_ITEMS];
static int   g_tr_n;
static uint32_t g_pending[TR_MAX_PENDING];
static int   g_pending_n;
static volatile LONG g_tr_active;

static uint32_t tr_hash(const char* s)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; s && s[i]; i++) {
        h ^= (unsigned char)s[i];
        h *= 16777619u;
    }
    return h;
}

static void tr_dir(char* out, int cap)
{
    snprintf(out, (size_t)cap, "%s\\translate", fs_cache_dir());
}

static void tr_file(uint32_t h, char* out, int cap)
{
    char dir[PB_MAX_PATH];
    tr_dir(dir, sizeof(dir));
    snprintf(out, (size_t)cap, "%s\\%08x.txt", dir, h);
}

static const char* tr_lookup(uint32_t h)
{
    int i;
    const char* r = NULL;
    if (!g_tr_lock_ready) return NULL;
    EnterCriticalSection(&g_tr_lock);
    for (i = 0; i < g_tr_n; i++) {
        if (g_tr[i].h == h) {
            r = g_tr[i].text;
            break;
        }
    }
    LeaveCriticalSection(&g_tr_lock);
    return r;
}

static void tr_store(uint32_t h, const char* text)
{
    int i;
    if (!g_tr_lock_ready || !text || !text[0]) return;
    EnterCriticalSection(&g_tr_lock);
    for (i = 0; i < g_tr_n; i++) {
        if (g_tr[i].h == h) break;
    }
    if (i == g_tr_n && g_tr_n < TR_MAX_ITEMS) {
        g_tr_n++;
    }
    if (i < TR_MAX_ITEMS) {
        g_tr[i].h = h;
        snprintf(g_tr[i].text, sizeof(g_tr[i].text), "%s", text);
    }
    LeaveCriticalSection(&g_tr_lock);
}

static int tr_pending_add(uint32_t h)
{
    int i, added = 0;
    if (!g_tr_lock_ready) return 0;
    EnterCriticalSection(&g_tr_lock);
    for (i = 0; i < g_pending_n; i++) {
        if (g_pending[i] == h) break;
    }
    if (i == g_pending_n && g_pending_n < TR_MAX_PENDING) {
        g_pending[g_pending_n++] = h;
        added = 1;
    }
    LeaveCriticalSection(&g_tr_lock);
    return added;
}

static void tr_pending_remove(uint32_t h)
{
    int i;
    if (!g_tr_lock_ready) return;
    EnterCriticalSection(&g_tr_lock);
    for (i = 0; i < g_pending_n; i++) {
        if (g_pending[i] == h) {
            if (i + 1 < g_pending_n) {
                memmove(&g_pending[i], &g_pending[i + 1],
                        sizeof(g_pending[0]) * (size_t)(g_pending_n - i - 1));
            }
            g_pending_n--;
            break;
        }
    }
    LeaveCriticalSection(&g_tr_lock);
}

/* 解析谷歌翻译返回的嵌套数组，取第一段译文 */
static int tr_parse_google(const char* body, char* out, int cap)
{
    JVal* root;
    JVal* seg;
    char err[120];
    int ok = 0;
    root = json_parse(body, (int)strlen(body), err, sizeof(err));
    if (!root) return 0;
    seg = json_at(root, 0);
    seg = seg ? json_at(seg, 0) : NULL;
    if (seg) {
        const char* t = json_str(json_at(seg, 0), "");
        if (t[0]) {
            snprintf(out, (size_t)cap, "%s", t);
            ok = 1;
        }
    }
    json_free(root);
    return ok;
}

static int tr_parse_mymemory(const char* body, char* out, int cap)
{
    JVal* root;
    char err[120];
    int ok = 0;
    root = json_parse(body, (int)strlen(body), err, sizeof(err));
    if (!root) return 0;
    {
        const char* t = json_str(json_get(json_get(root, "responseData"), "translatedText"), "");
        if (t[0]) {
            snprintf(out, (size_t)cap, "%s", t);
            ok = 1;
        }
    }
    json_free(root);
    return ok;
}

typedef struct {
    uint32_t h;
    char     src[TR_TEXT_MAX];
} TrJob;

static DWORD WINAPI tr_thread(LPVOID param)
{
    TrJob* job = (TrJob*)param;
    Buf enc;
    char url[2400];
    char body[TR_TEXT_MAX];
    HttpResp resp;
    int ok = 0;
    char file[PB_MAX_PATH];
    char dir[PB_MAX_PATH];

    buf_init(&enc);
    url_encode(job->src, &enc);
    snprintf(url, sizeof(url),
             "https://translate.googleapis.com/translate_a/single?client=gtx&sl=en&tl=zh-CN&dt=t&q=%s",
             buf_cstr(&enc));
    http_resp_init(&resp);
    if (http_get(url, NULL, &resp, NULL, 0) == 0 && resp.code >= 200 && resp.code < 300) {
        ok = tr_parse_google(resp.body.s ? resp.body.s : "", body, sizeof(body));
    }
    http_resp_free(&resp);

    if (!ok) {
        buf_reset(&enc);
        url_encode(job->src, &enc);
        snprintf(url, sizeof(url),
                 "https://api.mymemory.translated.net/get?q=%s&langpair=en%%7Czh-CN",
                 buf_cstr(&enc));
        http_resp_init(&resp);
        if (http_get(url, NULL, &resp, NULL, 0) == 0 && resp.code >= 200 && resp.code < 300) {
            ok = tr_parse_mymemory(resp.body.s ? resp.body.s : "", body, sizeof(body));
        }
        http_resp_free(&resp);
    }
    buf_free(&enc);

    if (ok && body[0]) {
        tr_store(job->h, body);
        tr_dir(dir, sizeof(dir));
        fs_mkdirs(dir);
        tr_file(job->h, file, sizeof(file));
        fs_write_all(file, body, (int)strlen(body));
    }
    tr_pending_remove(job->h);
    InterlockedDecrement(&g_tr_active);
    free(job);
    return 0;
}

const char* app_translate_text(const char* text)
{
    static char buf[TR_TEXT_MAX];
    uint32_t h;
    const char* hit;
    char file[PB_MAX_PATH];
    Buf b;
    TrJob* job;
    HANDLE th;

    if (!text || !text[0]) return NULL;
    h = tr_hash(text);
    hit = tr_lookup(h);
    if (hit) return hit;

    tr_file(h, file, sizeof(file));
    buf_init(&b);
    if (fs_read_all(file, &b) && b.len > 0) {
        b.s[b.len] = 0;
        snprintf(buf, sizeof(buf), "%s", b.s);
        tr_store(h, buf);
        buf_free(&b);
        return tr_lookup(h);
    }
    buf_free(&b);

    if (g_tr_active >= 2) return NULL;
    if (!tr_pending_add(h)) return NULL;
    job = (TrJob*)xcalloc(1, sizeof(TrJob));
    job->h = h;
    snprintf(job->src, sizeof(job->src), "%s", text);
    /* 翻译服务对长文本容易超限，截到 160 字节 */
    str_truncate_utf8(job->src, 160);
    InterlockedIncrement(&g_tr_active);
    th = CreateThread(NULL, 0, tr_thread, job, 0, NULL);
    if (th) {
        CloseHandle(th);
    } else {
        InterlockedDecrement(&g_tr_active);
        tr_pending_remove(h);
        free(job);
    }
    return NULL;
}

int app_translate_pending(const char* text)
{
    uint32_t h;
    int i, found = 0;
    if (!text || !text[0] || !g_tr_lock_ready) return 0;
    h = tr_hash(text);
    EnterCriticalSection(&g_tr_lock);
    for (i = 0; i < g_pending_n; i++) {
        if (g_pending[i] == h) { found = 1; break; }
    }
    LeaveCriticalSection(&g_tr_lock);
    return found;
}

void app_translate_init(void)
{
    if (g_tr_lock_ready) return;
    InitializeCriticalSection(&g_tr_lock);
    g_tr_lock_ready = 1;
}
