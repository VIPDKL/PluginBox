/* 动态字节缓冲与字符串工具 */
#include "str.h"

#include <limits.h>

/* ASCII 空白判断，避免受 locale 影响 */
static int is_space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

/* 只折叠 ASCII 大写，其余字节原样比较 */
static unsigned char lower_ascii(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return (unsigned char)(c + 32);
    return c;
}

void buf_init(Buf* b)
{
    if (!b) return;
    b->s = NULL;
    b->len = 0;
    b->cap = 0;
}

void buf_free(Buf* b)
{
    if (!b) return;
    free(b->s);
    b->s = NULL;
    b->len = 0;
    b->cap = 0;
}

void buf_reset(Buf* b)
{
    if (!b) return;
    b->len = 0;
    if (b->s && b->cap > 0) b->s[0] = 0;
}

/* need 为需要的可用字节数，内部额外保留一个结尾 0 */
void buf_reserve(Buf* b, int need)
{
    int want;
    int ncap;

    if (!b || need < 0) return;
    if (need < b->len) need = b->len;
    want = need + 1;
    if (want <= b->cap) return;
    ncap = b->cap > 0 ? b->cap : 32;
    while (ncap < want) {
        if (ncap > INT_MAX / 2) {
            ncap = want;
            break;
        }
        ncap *= 2;
    }
    b->s = (char*)xrealloc(b->s, (size_t)ncap);
    b->cap = ncap;
    b->s[b->len] = 0;
}

void buf_add(Buf* b, const void* data, int n)
{
    if (!b || !data || n <= 0) return;
    if (n > INT_MAX - b->len) return;
    buf_reserve(b, b->len + n);
    memcpy(b->s + b->len, data, (size_t)n);
    b->len += n;
    b->s[b->len] = 0;
}

void buf_adds(Buf* b, const char* s)
{
    if (!b || !s) return;
    buf_add(b, s, (int)strlen(s));
}

void buf_addc(Buf* b, char c)
{
    if (!b) return;
    if (b->len == INT_MAX) return;
    buf_reserve(b, b->len + 1);
    b->s[b->len] = c;
    b->len++;
    b->s[b->len] = 0;
}

void buf_printf(Buf* b, const char* fmt, ...)
{
    va_list ap;
    int need = 128;

    if (!b || !fmt) return;
    va_start(ap, fmt);
    for (;;) {
        va_list aq;
        int got;
        int room;

        buf_reserve(b, b->len + need);
        room = b->cap - b->len;
        va_copy(aq, ap);
        got = vsnprintf(b->s + b->len, (size_t)room, fmt, aq);
        va_end(aq);
        if (got >= 0 && got < room) {
            b->len += got;
            b->s[b->len] = 0;
            break;
        }
        /* 老式 vsnprintf 截断时返回 -1，只能扩大缓冲重试 */
        need = got > 0 ? got + 1 : need * 2;
        if (need > (1 << 20)) break;
    }
    va_end(ap);
}

const char* buf_cstr(Buf* b)
{
    if (!b) return "";
    if (!b->s) buf_reserve(b, 0);
    return b->s ? b->s : "";
}

char* str_fmt(const char* fmt, ...)
{
    va_list ap;
    char* buf;
    size_t cap = 128;

    if (!fmt) return NULL;
    buf = (char*)xmalloc(cap);
    va_start(ap, fmt);
    for (;;) {
        va_list aq;
        int got;

        va_copy(aq, ap);
        got = vsnprintf(buf, cap, fmt, aq);
        va_end(aq);
        if (got >= 0 && (size_t)got < cap) {
            va_end(ap);
            return buf;
        }
        if (got >= 0) {
            cap = (size_t)got + 1;
        } else {
            if (cap > (size_t)1 << 20) {
                buf[0] = 0;
                va_end(ap);
                return buf;
            }
            cap *= 2;
        }
        buf = (char*)xrealloc(buf, cap);
    }
}

int str_ieq(const char* a, const char* b)
{
    if (a == b) return 1;
    if (!a || !b) return 0;
    while (*a && *b) {
        if (lower_ascii((unsigned char)*a) != lower_ascii((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

int str_starts(const char* s, const char* prefix)
{
    size_t n;

    if (!s || !prefix) return 0;
    n = strlen(prefix);
    return strncmp(s, prefix, n) == 0;
}

int str_istarts(const char* s, const char* prefix)
{
    if (!s || !prefix) return 0;
    while (*prefix) {
        if (!*s) return 0;
        if (lower_ascii((unsigned char)*s) != lower_ascii((unsigned char)*prefix)) return 0;
        s++;
        prefix++;
    }
    return 1;
}

int str_ends_iext(const char* s, const char* ext)
{
    size_t ns;
    size_t ne;
    const char* base;
    size_t i;

    if (!s || !ext || !*ext) return 0;
    ns = strlen(s);
    ne = strlen(ext);
    if (ns <= ne) return 0;
    if (s[ns - ne - 1] != '.') return 0;
    for (i = 0; i < ne; i++) {
        if (lower_ascii((unsigned char)s[ns - ne + i]) !=
            lower_ascii((unsigned char)ext[i])) return 0;
    }
    base = str_basename(s);
    /* 点必须属于文件名，".hidden" 不算扩展名 */
    return (s + ns - ne - 1) > base;
}

void str_trim(char* s)
{
    size_t n;
    size_t i;

    if (!s) return;
    n = strlen(s);
    i = 0;
    while (i < n && is_space((unsigned char)s[i])) i++;
    if (i > 0) memmove(s, s + i, n - i + 1);
    n -= i;
    while (n > 0 && is_space((unsigned char)s[n - 1])) n--;
    s[n] = 0;
}

const char* str_ext(const char* path)
{
    const char* base;
    const char* dot;
    size_t len;

    if (!path) return "";
    base = str_basename(path);
    len = strlen(base);
    if (len == 0) return base;
    dot = strrchr(base, '.');
    if (!dot || dot == base) return base + len;
    return dot + 1;
}

const char* str_basename(const char* path)
{
    const char* p;
    const char* base;

    if (!path) return "";
    base = path;
    for (p = path; *p; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    return base;
}

void str_truncate_utf8(char* s, int max_bytes)
{
    size_t len;
    int n;

    if (!s) return;
    if (max_bytes < 0) {
        s[0] = 0;
        return;
    }
    len = strlen(s);
    if (len <= (size_t)max_bytes) return;
    n = max_bytes;
    /* 回退到 UTF-8 字符起始字节 */
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    s[n] = 0;
}

uint32_t str_hash(const char* s)
{
    uint32_t h = 2166136261u;

    if (!s) return h;
    while (*s) {
        h ^= (uint32_t)(unsigned char)*s;
        h *= 16777619u;
        s++;
    }
    return h;
}

int str_icontains(const char* hay, const char* needle)
{
    if (!hay || !needle) return 0;
    if (!*needle) return 1;
    for (; *hay; hay++) {
        const char* h = hay;
        const char* n = needle;
        while (*h && *n &&
               lower_ascii((unsigned char)*h) == lower_ascii((unsigned char)*n)) {
            h++;
            n++;
        }
        if (!*n) return 1;
    }
    return 0;
}
