/* 版本号比较 */
#include "ver.h"

#include <limits.h>
#include <string.h>

/* 拆出数字核心段与预发布段，忽略前缀 v 与 +build */
static void ver_parts(const char* s, char* core, size_t corecap,
                      char* pre, size_t precap)
{
    const char* p;
    size_t n = 0;

    if (!core || corecap == 0 || !pre || precap == 0) return;
    core[0] = 0;
    pre[0] = 0;
    if (!s) return;
    p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == 'v' || *p == 'V') p++;
    while (*p && *p != '-' && *p != '+') {
        if (n + 1 < corecap) {
            core[n] = *p;
            n++;
        }
        p++;
    }
    core[n] = 0;
    if (*p != '-') return;
    p++;
    n = 0;
    while (*p && *p != '+') {
        if (n + 1 < precap) {
            pre[n] = *p;
            n++;
        }
        p++;
    }
    pre[n] = 0;
}

/* 按点分段比较数字，缺省段按 0 处理 */
static int cmp_core(const char* a, const char* b)
{
    for (;;) {
        unsigned long long x = 0;
        unsigned long long y = 0;

        while (*a >= '0' && *a <= '9') {
            unsigned long long d = (unsigned long long)(*a - '0');
            if (x > (ULLONG_MAX - d) / 10ULL) x = ULLONG_MAX;
            else x = x * 10ULL + d;
            a++;
        }
        while (*b >= '0' && *b <= '9') {
            unsigned long long d = (unsigned long long)(*b - '0');
            if (y > (ULLONG_MAX - d) / 10ULL) y = ULLONG_MAX;
            else y = y * 10ULL + d;
            b++;
        }
        if (x != y) return x < y ? -1 : 1;
        if (*a != '.' && *b != '.') return 0;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
}

static int sign_of(int v)
{
    if (v < 0) return -1;
    if (v > 0) return 1;
    return 0;
}

int ver_cmp(const char* a, const char* b)
{
    char ca[128];
    char cb[128];
    char pa[128];
    char pb[128];
    int c;

    ver_parts(a, ca, sizeof(ca), pa, sizeof(pa));
    ver_parts(b, cb, sizeof(cb), pb, sizeof(pb));
    c = cmp_core(ca, cb);
    if (c != 0) return c;
    /* 预发布版本低于同号正式版 */
    if (pa[0] && !pb[0]) return -1;
    if (!pa[0] && pb[0]) return 1;
    if (pa[0] && pb[0]) return sign_of(strcmp(pa, pb));
    return 0;
}

int ver_newer(const char* a, const char* b)
{
    return ver_cmp(a, b) > 0;
}
