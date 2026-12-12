/* HTTP 客户端实现，基于 WinHTTP */
#include "http.h"

#include <errno.h>
#include <wchar.h>
#include <windows.h>
#include <winhttp.h>

/* 老版本 SDK 没有自动代理类型，退回默认代理 */
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY WINHTTP_ACCESS_TYPE_DEFAULT_PROXY
#endif

/* 单次响应体上限 32MB，下载接口不受此限制 */
#define PB_HTTP_MAX_BODY      (32 * 1024 * 1024)
/* 读缓冲块大小，下载时也作为进度回调的步长 */
#define PB_HTTP_CHUNK         (64 * 1024)
/* 连接/发送/接收超时，单位毫秒 */
#define PB_HTTP_TIMEOUT_CONN  15000
#define PB_HTTP_TIMEOUT_SEND  30000
#define PB_HTTP_TIMEOUT_RECV  60000
/* 重定向最大跳数 */
#define PB_HTTP_MAX_REDIRECTS 5
/* 重定向地址缓冲长度 */
#define PB_HTTP_LOC_MAX       2048

/* 全局会话，仅 init/shutdown 触碰，用临界区保护 */
static CRITICAL_SECTION g_cs;
static INIT_ONCE        g_once = INIT_ONCE_STATIC_INIT;
static HINTERNET        g_session = NULL;
static int              g_ref = 0;

static BOOL CALLBACK cs_init_once(PINIT_ONCE once, PVOID param, PVOID* ctx)
{
    (void)once;
    (void)param;
    (void)ctx;
    InitializeCriticalSection(&g_cs);
    return TRUE;
}

/* 第一次调用时初始化临界区，之后直接进入 */
static void cs_lock(void)
{
    InitOnceExecuteOnce(&g_once, cs_init_once, NULL, NULL);
    EnterCriticalSection(&g_cs);
}

static void cs_unlock(void)
{
    LeaveCriticalSection(&g_cs);
}

/* UTF-8 转 UTF-16，malloc 缓冲，失败返回 NULL */
static wchar_t* mb2w(const char* s)
{
    int need;
    wchar_t* w;

    if (!s) {
        return NULL;
    }
    need = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (need <= 0) {
        return NULL;
    }
    w = (wchar_t*)malloc((size_t)need * sizeof(wchar_t));
    if (!w) {
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, w, need) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

/* UTF-16 转 UTF-8，malloc 缓冲，失败返回 NULL */
static char* w2m(const wchar_t* w)
{
    int need;
    char* s;

    if (!w) {
        return NULL;
    }
    need = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (need <= 0) {
        return NULL;
    }
    s = (char*)malloc((size_t)need);
    if (!s) {
        return NULL;
    }
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, s, need, NULL, NULL) <= 0) {
        free(s);
        return NULL;
    }
    return s;
}

/* 纯文本错误，不附带错误码 */
static void set_err(char* err, int errlen, const char* fmt, ...)
{
    va_list ap;

    if (!err || errlen <= 0) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(err, (size_t)errlen, fmt, ap);
    va_end(ap);
}

/* Win32 调用失败，附带 GetLastError */
static void set_err_win(char* err, int errlen, const char* what, DWORD code)
{
    set_err(err, errlen, "%s失败，Win32 错误码 %lu", what, (unsigned long)code);
}

const char* http_user_agent(void)
{
    return PB_APP_NAME "/" PB_VERSION " (Windows) " PB_REPO_URL;
}

void http_global_init(void)
{
    cs_lock();
    if (g_ref == 0) {
        wchar_t* ua = mb2w(http_user_agent());
        if (ua) {
            g_session = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (!g_session) {
                g_session = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            }
            free(ua);
        }
        if (!g_session) {
            pb_log("http: WinHttpOpen 失败，错误码 %lu", (unsigned long)GetLastError());
        }
    }
    g_ref++;
    cs_unlock();
}

void http_global_shutdown(void)
{
    cs_lock();
    if (g_ref > 0) {
        g_ref--;
        if (g_ref == 0 && g_session) {
            WinHttpCloseHandle(g_session);
            g_session = NULL;
        }
    }
    cs_unlock();
}

void http_resp_init(HttpResp* r)
{
    if (!r) {
        return;
    }
    r->code = 0;
    buf_init(&r->body);
    r->final_url = NULL;
    r->size = 0;
}

void http_resp_free(HttpResp* r)
{
    if (!r) {
        return;
    }
    buf_free(&r->body);
    free(r->final_url);
    r->final_url = NULL;
    r->code = 0;
    r->size = 0;
}

/* RFC 3986 编码，保留 A-Za-z0-9-_.~，其余字节写成大写 %XX */
void url_encode(const char* in, Buf* out)
{
    static const char hex[] = "0123456789ABCDEF";
    const unsigned char* p;

    if (!in || !out) {
        return;
    }
    for (p = (const unsigned char*)in; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            buf_addc(out, (char)c);
        } else {
            char esc[3];
            esc[0] = '%';
            esc[1] = hex[c >> 4];
            esc[2] = hex[c & 0x0F];
            buf_add(out, esc, 3);
        }
    }
}

/* 判断是否带协议前缀 */
static int has_scheme(const char* s)
{
    return str_istarts(s, "http://") || str_istarts(s, "https://");
}

/* 把 Location 补成绝对地址：支持绝对、协议相对、站点根相对、路径相对 */
static int url_resolve(const char* base, const char* loc, Buf* out)
{
    const char* scheme_end;
    const char* auth_end;
    const char* path_end;
    const char* slash;
    const char* t;

    if (!base || !loc || !*loc || !out) {
        return -1;
    }
    if (has_scheme(loc)) {
        buf_adds(out, loc);
        return 0;
    }
    scheme_end = strstr(base, "://");
    if (!scheme_end) {
        return -1;
    }
    /* 站点部分到第一个路径/查询/锚点分隔符为止 */
    auth_end = scheme_end + 3 + strcspn(scheme_end + 3, "/?#");
    if (loc[0] == '/' && loc[1] == '/') {
        /* 协议相对：只保留 base 的 "scheme:"，Location 自带 "//host" */
        buf_add(out, base, (int)(scheme_end - base) + 1);
        buf_adds(out, loc);
        return 0;
    }
    if (loc[0] == '/') {
        /* 站点根相对 */
        buf_add(out, base, (int)(auth_end - base));
        buf_adds(out, loc);
        return 0;
    }
    /* 路径相对：取 base 的目录部分接上 Location，查询串与锚点丢弃 */
    path_end = auth_end;
    while (*path_end && *path_end != '?' && *path_end != '#') {
        path_end++;
    }
    slash = NULL;
    for (t = auth_end; t < path_end; t++) {
        if (*t == '/') {
            slash = t;
        }
    }
    if (slash) {
        buf_add(out, base, (int)(slash - base) + 1);
    } else {
        /* 没有目录部分，回到站点根 */
        buf_add(out, base, (int)(auth_end - base));
        buf_addc(out, '/');
    }
    buf_adds(out, loc);
    return 0;
}

/* 一个已收到响应头的请求，成功时 url 为最终请求地址（malloc） */
typedef struct HttpReq {
    HINTERNET session;
    HINTERNET connect;
    HINTERNET request;
    char*     url;
} HttpReq;

static void hreq_close(HttpReq* r)
{
    if (!r) {
        return;
    }
    if (r->request) {
        WinHttpCloseHandle(r->request);
    }
    if (r->connect) {
        WinHttpCloseHandle(r->connect);
    }
    if (r->session) {
        WinHttpCloseHandle(r->session);
    }
    free(r->url);
    r->request = NULL;
    r->connect = NULL;
    r->session = NULL;
    r->url = NULL;
}

static int query_status(HINTERNET req)
{
    DWORD code = 0;
    DWORD len = (DWORD)sizeof(code);

    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &code, &len,
                             WINHTTP_NO_HEADER_INDEX)) {
        return -1;
    }
    return (int)code;
}

/* 取本次请求的最终地址（自动重定向后 WinHTTP 会更新该值） */
static char* query_url(HINTERNET req, const char* fallback)
{
    DWORD need = 0;
    WCHAR* w;
    char* u;

    if (!WinHttpQueryOption(req, WINHTTP_OPTION_URL, NULL, &need) && need == 0) {
        return fallback ? xstrdup(fallback) : NULL;
    }
    w = (WCHAR*)malloc(need);
    if (!w) {
        return fallback ? xstrdup(fallback) : NULL;
    }
    if (!WinHttpQueryOption(req, WINHTTP_OPTION_URL, w, &need)) {
        free(w);
        return fallback ? xstrdup(fallback) : NULL;
    }
    u = w2m(w);
    free(w);
    if (!u) {
        return fallback ? xstrdup(fallback) : NULL;
    }
    return u;
}

/* 取 Location 头，成功返回 1 */
static int query_location(HINTERNET req, char* out, int out_cap)
{
    WCHAR buf[PB_HTTP_LOC_MAX];
    DWORD len = (DWORD)sizeof(buf);
    char* u;

    if (!out || out_cap <= 0) {
        return 0;
    }
    out[0] = 0;
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                             buf, &len, WINHTTP_NO_HEADER_INDEX)) {
        return 0;
    }
    u = w2m(buf);
    if (!u) {
        return 0;
    }
    snprintf(out, (size_t)out_cap, "%s", u);
    free(u);
    return out[0] != 0;
}

/* 取 Content-Length，未知返回 -1 */
static long long query_content_length(HINTERNET req)
{
    WCHAR buf[64];
    DWORD len = (DWORD)sizeof(buf);

    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                             buf, &len, WINHTTP_NO_HEADER_INDEX)) {
        return -1;
    }
    buf[(sizeof(buf) / sizeof(buf[0])) - 1] = 0;
    return (long long)wcstoll(buf, NULL, 10);
}

/* 建立连接并发送请求，失败时清理已打开的句柄 */
static int hreq_open(const char* url, const char* headers, HttpReq* r,
                     char* err, int errlen)
{
    URL_COMPONENTS uc;
    wchar_t host[512];
    wchar_t* wurl = NULL;
    wchar_t* wobj = NULL;
    wchar_t* whdr = NULL;
    wchar_t* ua = NULL;
    DWORD host_len;
    DWORD path_len;
    DWORD extra_len;
    DWORD flags;
    DWORD policy;
    size_t obj_cap;

    wurl = mb2w(url);
    if (!wurl) {
        set_err(err, errlen, "URL 转码失败");
        goto fail;
    }
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = (DWORD)sizeof(uc);
    uc.dwSchemeLength = (DWORD)-1;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
        set_err_win(err, errlen, "解析 URL", GetLastError());
        goto fail;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
        set_err(err, errlen, "只支持 http/https 地址");
        goto fail;
    }
    host_len = uc.dwHostNameLength;
    if (host_len == 0 || host_len >= (DWORD)(sizeof(host) / sizeof(host[0]))) {
        set_err(err, errlen, "URL 主机名长度异常");
        goto fail;
    }
    wmemcpy(host, uc.lpszHostName, host_len);
    host[host_len] = 0;

    /* 请求行：路径加查询串，URL 里的查询串原样保留 */
    path_len = uc.dwUrlPathLength;
    extra_len = uc.dwExtraInfoLength;
    obj_cap = (size_t)path_len + (size_t)extra_len + 2;
    wobj = (wchar_t*)malloc(obj_cap * sizeof(wchar_t));
    if (!wobj) {
        set_err(err, errlen, "内存不足");
        goto fail;
    }
    if (path_len == 0) {
        wobj[0] = L'/';
        path_len = 1;
    } else {
        wmemcpy(wobj, uc.lpszUrlPath, path_len);
    }
    if (extra_len > 0) {
        wmemcpy(wobj + path_len, uc.lpszExtraInfo, extra_len);
    }
    wobj[path_len + extra_len] = 0;

    /* 每次请求独立会话，全局句柄只负责初始化与关闭生命周期 */
    ua = mb2w(http_user_agent());
    r->session = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!r->session) {
        /* 旧系统不认识自动代理类型，退回默认代理 */
        r->session = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!r->session) {
        set_err_win(err, errlen, "创建 HTTP 会话", GetLastError());
        goto fail;
    }
    /* 超时设置失败不致命，部分系统不支持在自动代理会话上设置 */
    if (!WinHttpSetTimeouts(r->session, PB_HTTP_TIMEOUT_CONN, PB_HTTP_TIMEOUT_CONN,
                            PB_HTTP_TIMEOUT_SEND, PB_HTTP_TIMEOUT_RECV)) {
        pb_log("http: 设置超时失败，错误码 %lu", (unsigned long)GetLastError());
    }

    r->connect = WinHttpConnect(r->session, host, (INTERNET_PORT)uc.nPort, 0);
    if (!r->connect) {
        set_err_win(err, errlen, "连接主机", GetLastError());
        goto fail;
    }
    flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    r->request = WinHttpOpenRequest(r->connect, L"GET", wobj, NULL,
                                    WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!r->request) {
        set_err_win(err, errlen, "创建请求", GetLastError());
        goto fail;
    }
    if (headers && *headers) {
        whdr = mb2w(headers);
        if (!whdr) {
            set_err(err, errlen, "请求头转码失败");
            goto fail;
        }
        if (!WinHttpAddRequestHeaders(r->request, whdr, (DWORD)-1,
                                      WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
            set_err_win(err, errlen, "追加请求头", GetLastError());
            goto fail;
        }
    }
    /* 交给 WinHTTP 自动跟随重定向；证书按默认严格校验，不放开错误忽略 */
    policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    if (!WinHttpSetOption(r->request, WINHTTP_OPTION_REDIRECT_POLICY, &policy,
                          (DWORD)sizeof(policy))) {
        pb_log("http: 设置重定向策略失败，错误码 %lu", (unsigned long)GetLastError());
    }

    if (!WinHttpSendRequest(r->request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        set_err_win(err, errlen, "发送请求", GetLastError());
        goto fail;
    }
    if (!WinHttpReceiveResponse(r->request, NULL)) {
        set_err_win(err, errlen, "接收响应", GetLastError());
        goto fail;
    }

    free(wurl);
    free(wobj);
    free(whdr);
    free(ua);
    return 0;

fail:
    free(wurl);
    free(wobj);
    free(whdr);
    free(ua);
    hreq_close(r);
    return -1;
}

/* 建立请求并处理 WinHTTP 未自动跟随的 3xx，最多 PB_HTTP_MAX_REDIRECTS 跳 */
static int http_request(const char* url, const char* headers, HttpReq* r,
                        char* err, int errlen)
{
    char* cur;
    int hop = 0;
    int rc = -1;

    if (!url || !r) {
        set_err(err, errlen, "参数无效");
        return -1;
    }
    memset(r, 0, sizeof(*r));
    cur = xstrdup(url);
    if (!cur) {
        set_err(err, errlen, "内存不足");
        return -1;
    }
    for (;;) {
        char loc[PB_HTTP_LOC_MAX];
        int code;

        if (hreq_open(cur, headers, r, err, errlen) != 0) {
            break;
        }
        code = query_status(r->request);
        if (code < 0) {
            set_err(err, errlen, "读取响应码失败");
            break;
        }
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            if (hop >= PB_HTTP_MAX_REDIRECTS) {
                set_err(err, errlen, "重定向超过 %d 跳", PB_HTTP_MAX_REDIRECTS);
                break;
            }
            if (query_location(r->request, loc, (int)sizeof(loc))) {
                Buf next;
                buf_init(&next);
                if (url_resolve(cur, loc, &next) == 0) {
                    char* nu = xstrdup(buf_cstr(&next));
                    buf_free(&next);
                    if (!nu) {
                        set_err(err, errlen, "内存不足");
                        break;
                    }
                    hreq_close(r);
                    free(cur);
                    cur = nu;
                    hop++;
                    continue;
                }
                buf_free(&next);
            }
        }
        r->url = cur;
        cur = NULL;
        rc = 0;
        break;
    }
    if (rc != 0) {
        /* 失败时关闭本跳留下的句柄 */
        hreq_close(r);
    }
    free(cur);
    return rc;
}

int http_get(const char* url, const char* headers, HttpResp* out, char* err, int errlen)
{
    HttpReq req;
    char* buf;
    int rc = -1;
    int code;

    if (err && errlen > 0) {
        err[0] = 0;
    }
    if (!url || !out) {
        set_err(err, errlen, "参数无效");
        return -1;
    }
    /* out 需先经 http_resp_init 初始化 */
    out->code = 0;
    out->size = 0;
    free(out->final_url);
    out->final_url = NULL;
    buf_reset(&out->body);

    if (http_request(url, headers, &req, err, errlen) != 0) {
        return -1;
    }
    out->final_url = query_url(req.request, req.url ? req.url : url);

    code = query_status(req.request);
    if (code < 0) {
        set_err(err, errlen, "读取响应码失败");
        goto done;
    }
    out->code = code;

    buf = (char*)malloc(PB_HTTP_CHUNK);
    if (!buf) {
        set_err(err, errlen, "内存不足");
        goto done;
    }
    for (;;) {
        DWORD avail = 0;
        DWORD want;
        DWORD got = 0;

        if (!WinHttpQueryDataAvailable(req.request, &avail)) {
            set_err_win(err, errlen, "查询响应数据", GetLastError());
            free(buf);
            goto done;
        }
        if (avail == 0) {
            break;
        }
        want = (avail > (DWORD)PB_HTTP_CHUNK) ? (DWORD)PB_HTTP_CHUNK : avail;
        if (!WinHttpReadData(req.request, buf, want, &got)) {
            set_err_win(err, errlen, "读取响应数据", GetLastError());
            free(buf);
            goto done;
        }
        if (got == 0) {
            break;
        }
        if ((long long)out->body.len + (long long)got > (long long)PB_HTTP_MAX_BODY) {
            set_err(err, errlen, "响应体超过 %d 字节上限", PB_HTTP_MAX_BODY);
            free(buf);
            goto done;
        }
        buf_add(&out->body, buf, (int)got);
    }
    free(buf);
    out->size = (long long)out->body.len;
    rc = 0;

done:
    hreq_close(&req);
    return rc;
}

int http_download(const char* url, const char* dest, int* cancel_flag,
                  void (*progress)(void* ud, long long got, long long total), void* ud,
                  char* err, int errlen)
{
    HttpReq req;
    char* tmp;
    size_t tmp_cap;
    wchar_t* wtmp = NULL;
    wchar_t* wdest = NULL;
    FILE* f = NULL;
    char* buf = NULL;
    long long clen;
    long long total;
    long long got_total = 0;
    DWORD since = 0;
    int rc = -1;

    if (err && errlen > 0) {
        err[0] = 0;
    }
    if (!url || !dest || !*dest) {
        set_err(err, errlen, "参数无效");
        return -1;
    }
    tmp_cap = strlen(dest) + 6;
    tmp = (char*)malloc(tmp_cap);
    if (!tmp) {
        set_err(err, errlen, "内存不足");
        return -1;
    }
    snprintf(tmp, tmp_cap, "%s.part", dest);

    if (http_request(url, NULL, &req, err, errlen) != 0) {
        free(tmp);
        return -1;
    }
    /* Content-Length 未知时按 0 上报给进度回调 */
    clen = query_content_length(req.request);
    total = (clen > 0) ? clen : 0;
    if (cancel_flag && *cancel_flag) {
        rc = -2;
        goto done;
    }

    wtmp = mb2w(tmp);
    wdest = mb2w(dest);
    if (!wtmp || !wdest) {
        set_err(err, errlen, "路径转码失败");
        goto done;
    }
    /* 先写同目录临时文件，成功后再改名，避免留下半个文件 */
    f = _wfopen(wtmp, L"wb");
    if (!f) {
        set_err(err, errlen, "创建临时文件失败，errno %d", errno);
        goto done;
    }
    buf = (char*)malloc(PB_HTTP_CHUNK);
    if (!buf) {
        set_err(err, errlen, "内存不足");
        goto done;
    }

    for (;;) {
        DWORD avail = 0;
        DWORD want;
        DWORD got = 0;

        if (!WinHttpQueryDataAvailable(req.request, &avail)) {
            set_err_win(err, errlen, "查询响应数据", GetLastError());
            goto done;
        }
        if (avail == 0) {
            break;
        }
        want = (avail > (DWORD)PB_HTTP_CHUNK) ? (DWORD)PB_HTTP_CHUNK : avail;
        if (!WinHttpReadData(req.request, buf, want, &got)) {
            set_err_win(err, errlen, "读取响应数据", GetLastError());
            goto done;
        }
        if (got == 0) {
            break;
        }
        if (fwrite(buf, 1, (size_t)got, f) != (size_t)got) {
            set_err(err, errlen, "写入临时文件失败，errno %d", errno);
            goto done;
        }
        got_total += (long long)got;
        if (cancel_flag && *cancel_flag) {
            rc = -2;
            goto done;
        }
        since += got;
        if (progress && since >= (DWORD)PB_HTTP_CHUNK) {
            since = 0;
            progress(ud, got_total, total);
        }
    }
    if (fflush(f) != 0) {
        set_err(err, errlen, "刷新临时文件失败，errno %d", errno);
        goto done;
    }
    fclose(f);
    f = NULL;

    if (clen >= 0 && got_total != clen) {
        set_err(err, errlen, "下载长度不一致，期望 %lld 字节，实际 %lld 字节", clen, got_total);
        goto done;
    }
    if (!MoveFileExW(wtmp, wdest, MOVEFILE_REPLACE_EXISTING)) {
        set_err_win(err, errlen, "重命名下载文件", GetLastError());
        goto done;
    }
    if (progress) {
        progress(ud, got_total, total);
    }
    rc = 0;

done:
    if (f) {
        fclose(f);
    }
    if (rc != 0 && wtmp) {
        DeleteFileW(wtmp);
    }
    free(buf);
    free(wtmp);
    free(wdest);
    hreq_close(&req);
    free(tmp);
    return rc;
}
