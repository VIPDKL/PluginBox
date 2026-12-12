/* 公共基础设施：内存、字符串数组、日志与错误缓冲 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "common.h"

#include <time.h>
#include <wchar.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

/* 单条日志正文上限，错误信息上限 */
#define PB_LOG_MAX 4096
#define PB_ERR_MAX 1024

/* 分配失败直接终止，避免带病运行 */
static void pb_oom(void)
{
#ifdef _WIN32
    MessageBoxW(NULL, L"内存分配失败，程序即将退出。", L"PluginBox",
                MB_OK | MB_ICONERROR);
    ExitProcess(1);
#else
    fputs("PluginBox: out of memory\n", stderr);
    abort();
#endif
}

void* xmalloc(size_t n)
{
    void* p;

    if (n == 0) n = 1;
    p = malloc(n);
    if (!p) pb_oom();
    return p;
}

void* xcalloc(size_t n, size_t size)
{
    void* p;

    if (n == 0) n = 1;
    if (size == 0) size = 1;
    p = calloc(n, size);
    if (!p) pb_oom();
    return p;
}

void* xrealloc(void* p, size_t n)
{
    void* q;

    if (n == 0) n = 1;
    q = realloc(p, n);
    if (!q) pb_oom();
    return q;
}

char* xstrdup(const char* s)
{
    size_t n;
    char* p;

    if (!s) return NULL;
    n = strlen(s);
    p = (char*)xmalloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}

char* xstrndup(const char* s, size_t n)
{
    size_t len = 0;
    char* p;

    if (!s) return NULL;
    while (len < n && s[len] != 0) len++;
    p = (char*)xmalloc(len + 1);
    memcpy(p, s, len);
    p[len] = 0;
    return p;
}

void vecstr_init(VecStr* a)
{
    if (!a) return;
    a->v = NULL;
    a->n = 0;
    a->cap = 0;
}

void vecstr_free(VecStr* a)
{
    int i;

    if (!a) return;
    for (i = 0; i < a->n; i++) free(a->v[i]);
    free(a->v);
    vecstr_init(a);
}

void vecstr_push(VecStr* a, const char* s)
{
    if (!a || !s) return;
    if (a->n == a->cap) {
        int ncap = a->cap > 0 ? a->cap * 2 : 16;
        a->v = (char**)xrealloc(a->v, (size_t)ncap * sizeof(char*));
        a->cap = ncap;
    }
    a->v[a->n] = xstrdup(s);
    a->n++;
}

int vecstr_find(const VecStr* a, const char* s)
{
    int i;

    if (!a || !s) return -1;
    for (i = 0; i < a->n; i++) {
        if (strcmp(a->v[i], s) == 0) return i;
    }
    return -1;
}

#ifdef _WIN32

static volatile LONG g_log_cs_state = 0;
static CRITICAL_SECTION g_log_cs;

/* 首次调用时初始化临界区，之后直接进入 */
static void log_enter(void)
{
    if (g_log_cs_state != 2) {
        if (InterlockedCompareExchange(&g_log_cs_state, 1, 0) == 0) {
            InitializeCriticalSection(&g_log_cs);
            InterlockedExchange(&g_log_cs_state, 2);
        } else {
            while (InterlockedCompareExchange(&g_log_cs_state, 2, 2) != 2) {
                Sleep(0);
            }
        }
    }
    EnterCriticalSection(&g_log_cs);
}

static void log_leave(void)
{
    LeaveCriticalSection(&g_log_cs);
}

static void wide_append(wchar_t* dst, size_t cap, const wchar_t* src)
{
    size_t n = 0;
    size_t m;

    if (!dst || cap == 0 || !src) return;
    while (dst[n] != 0 && n + 1 < cap) n++;
    m = 0;
    while (src[m] != 0 && n + m + 1 < cap) m++;
    memcpy(dst + n, src, m * sizeof(wchar_t));
    dst[n + m] = 0;
}

/* 逐级创建目录，字符串会被临时改写 */
static void ensure_dir_chain(const wchar_t* dir)
{
    wchar_t tmp[PB_MAX_PATH];
    size_t n;
    size_t i;

    if (!dir) return;
    n = wcslen(dir);
    if (n == 0 || n >= PB_MAX_PATH) return;
    memcpy(tmp, dir, (n + 1) * sizeof(wchar_t));
    for (i = 3; i < n; i++) {
        if (tmp[i] == L'\\') {
            tmp[i] = 0;
            CreateDirectoryW(tmp, NULL);
            tmp[i] = L'\\';
        }
    }
    CreateDirectoryW(tmp, NULL);
}

/* 生成 %APPDATA%\PluginBox\logs 并确保存在 */
static int build_log_dir(wchar_t* out, size_t cap)
{
    wchar_t appdata[PB_MAX_PATH];
    DWORD n;

    if (!out || cap < 4) return 0;
    n = GetEnvironmentVariableW(L"APPDATA", appdata,
                                (DWORD)(sizeof(appdata) / sizeof(appdata[0])));
    if (n == 0 || n >= (DWORD)(sizeof(appdata) / sizeof(appdata[0]))) return 0;
    out[0] = 0;
    wide_append(out, cap, appdata);
    wide_append(out, cap, L"\\PluginBox\\logs");
    ensure_dir_chain(out);
    return 1;
}

#endif

void pb_log(const char* fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    pb_logv(fmt, ap);
    va_end(ap);
}

void pb_logv(const char* fmt, va_list ap)
{
    char body[PB_LOG_MAX];

    if (!fmt) return;
    body[0] = 0;
    vsnprintf(body, sizeof(body), fmt, ap);

#ifdef _WIN32
    {
        char line[PB_LOG_MAX + 128];
        SYSTEMTIME st;
        wchar_t dir[PB_MAX_PATH];
        wchar_t path[PB_MAX_PATH + 32];
        HANDLE h;
        DWORD written = 0;
        int n;

        GetLocalTime(&st);
        n = snprintf(line, sizeof(line),
                     "%04d-%02d-%02d %02d:%02d:%02d.%03d [%lu] %s\r\n",
                     (int)st.wYear, (int)st.wMonth, (int)st.wDay,
                     (int)st.wHour, (int)st.wMinute, (int)st.wSecond,
                     (int)st.wMilliseconds, (unsigned long)GetCurrentThreadId(),
                     body);
        if (n < 0) return;
        if (n > (int)sizeof(line) - 1) n = (int)sizeof(line) - 1;

        if (!build_log_dir(dir, sizeof(dir) / sizeof(dir[0]))) {
            fputs(line, stderr);
            return;
        }
        path[0] = 0;
        wide_append(path, sizeof(path) / sizeof(path[0]), dir);
        wide_append(path, sizeof(path) / sizeof(path[0]), L"\\app.log");

        log_enter();
        h = CreateFileW(path, FILE_APPEND_DATA,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            WriteFile(h, line, (DWORD)n, &written, NULL);
            CloseHandle(h);
        } else {
            fputs(line, stderr);
        }
        log_leave();
    }
#else
    {
        struct timespec ts;
        struct tm tmv;
        unsigned long tid;

        tid = (unsigned long)(uintptr_t)pthread_self();
        if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
            time_t sec = ts.tv_sec;
            localtime_r(&sec, &tmv);
            fprintf(stderr, "%04d-%02d-%02d %02d:%02d:%02d.%03ld [%lu] %s\n",
                    tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                    tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
                    (long)(ts.tv_nsec / 1000000L), tid, body);
        } else {
            fprintf(stderr, "[%lu] %s\n", tid, body);
        }
        fflush(stderr);
    }
#endif
}

#ifdef _WIN32

static DWORD g_err_tls = TLS_OUT_OF_INDEXES;
static volatile LONG g_err_tls_state = 0;

/* 每个线程独立一块错误缓冲 */
static char* err_buf(void)
{
    char* p;

    if (g_err_tls == TLS_OUT_OF_INDEXES) {
        if (InterlockedCompareExchange(&g_err_tls_state, 1, 0) == 0) {
            g_err_tls = TlsAlloc();
            InterlockedExchange(&g_err_tls_state, 2);
        } else {
            while (g_err_tls_state != 2) Sleep(0);
        }
    }
    if (g_err_tls == TLS_OUT_OF_INDEXES) return NULL;
    p = (char*)TlsGetValue(g_err_tls);
    if (!p) {
        p = (char*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, PB_ERR_MAX);
        if (p) TlsSetValue(g_err_tls, p);
    }
    return p;
}

#else

static _Thread_local char g_err_buf[PB_ERR_MAX];

static char* err_buf(void)
{
    return g_err_buf;
}

#endif

void pb_set_error(const char* fmt, ...)
{
    char* buf = err_buf();
    va_list ap;

    if (!buf) return;
    if (!fmt) fmt = "";
    va_start(ap, fmt);
    vsnprintf(buf, PB_ERR_MAX, fmt, ap);
    va_end(ap);
}

const char* pb_last_error(void)
{
    char* buf = err_buf();

    return buf ? buf : "";
}
