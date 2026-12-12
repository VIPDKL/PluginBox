/* 轻量 JSON 解析与输出 */
#include "json.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JSON_MAX_DEPTH 128
#define JSON_MAX_NUM 128

typedef struct {
    const char* s;
    int len;
    int pos;
    int depth;
    char* err;
    int errlen;
} JParse;

static void jerr(JParse* p, const char* msg)
{
    if (!p->err || p->errlen <= 0) return;
    snprintf(p->err, (size_t)p->errlen, "%s (偏移 %d)", msg, p->pos);
    if (p->errlen > 0) p->err[p->errlen - 1] = 0;
}

/* 跳过空白，同时兼容行注释与块注释这类非标准写法 */
static void jskip_ws(JParse* p)
{
    for (;;) {
        while (p->pos < p->len) {
            char c = p->s[p->pos];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
            p->pos++;
        }
        if (p->pos + 1 < p->len && p->s[p->pos] == '/' && p->s[p->pos + 1] == '/') {
            p->pos += 2;
            while (p->pos < p->len && p->s[p->pos] != '\n') p->pos++;
            continue;
        }
        if (p->pos + 1 < p->len && p->s[p->pos] == '/' && p->s[p->pos + 1] == '*') {
            p->pos += 2;
            while (p->pos + 1 < p->len &&
                   !(p->s[p->pos] == '*' && p->s[p->pos + 1] == '/')) {
                p->pos++;
            }
            if (p->pos + 1 < p->len) p->pos += 2;
            continue;
        }
        break;
    }
}

static JVal* jnew(JType t)
{
    JVal* v = (JVal*)xcalloc(1, sizeof(JVal));
    v->t = t;
    return v;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int read_hex4(const char* s, unsigned* out)
{
    int i;
    unsigned cp = 0;

    for (i = 0; i < 4; i++) {
        int v = hexval((unsigned char)s[i]);
        if (v < 0) return 0;
        cp = (cp << 4) | (unsigned)v;
    }
    *out = cp;
    return 1;
}

static void utf8_put(Buf* b, unsigned cp)
{
    char t[4];

    if (cp < 0x80) {
        t[0] = (char)cp;
        buf_add(b, t, 1);
    } else if (cp < 0x800) {
        t[0] = (char)(0xC0 | (cp >> 6));
        t[1] = (char)(0x80 | (cp & 0x3F));
        buf_add(b, t, 2);
    } else if (cp < 0x10000) {
        t[0] = (char)(0xE0 | (cp >> 12));
        t[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        t[2] = (char)(0x80 | (cp & 0x3F));
        buf_add(b, t, 3);
    } else {
        t[0] = (char)(0xF0 | (cp >> 18));
        t[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        t[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        t[3] = (char)(0x80 | (cp & 0x3F));
        buf_add(b, t, 4);
    }
}

/* 解析带引号的字符串，返回 malloc 串并写入字节长度 */
static char* jparse_string(JParse* p, int* outlen)
{
    Buf b;

    buf_init(&b);
    p->pos++;
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->s[p->pos];

        if (c == '"') {
            p->pos++;
            if (outlen) *outlen = b.len;
            buf_reserve(&b, b.len);
            return b.s;
        }
        if (c == '\\') {
            unsigned cp = 0;

            p->pos++;
            if (p->pos >= p->len) {
                jerr(p, "转义序列不完整");
                goto fail;
            }
            switch (p->s[p->pos]) {
            case '"': buf_addc(&b, '"'); p->pos++; break;
            case '\\': buf_addc(&b, '\\'); p->pos++; break;
            case '/': buf_addc(&b, '/'); p->pos++; break;
            case 'b': buf_addc(&b, '\b'); p->pos++; break;
            case 'f': buf_addc(&b, '\f'); p->pos++; break;
            case 'n': buf_addc(&b, '\n'); p->pos++; break;
            case 'r': buf_addc(&b, '\r'); p->pos++; break;
            case 't': buf_addc(&b, '\t'); p->pos++; break;
            case 'u':
                p->pos++;
                if (p->pos + 4 > p->len || !read_hex4(p->s + p->pos, &cp)) {
                    jerr(p, "\\u 转义不完整");
                    goto fail;
                }
                p->pos += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF && p->pos + 6 <= p->len &&
                    p->s[p->pos] == '\\' && p->s[p->pos + 1] == 'u') {
                    unsigned lo = 0;
                    if (read_hex4(p->s + p->pos + 2, &lo) &&
                        lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        p->pos += 6;
                    }
                }
                utf8_put(&b, cp);
                break;
            default:
                jerr(p, "非法转义序列");
                goto fail;
            }
            continue;
        }
        if (c < 0x20) {
            jerr(p, "字符串中出现控制字符");
            goto fail;
        }
        buf_addc(&b, (char)c);
        p->pos++;
    }
    jerr(p, "字符串未闭合");

fail:
    buf_free(&b);
    return NULL;
}

/* 严格按 JSON 数字文法扫描，再交给 strtod */
static int jscan_number(JParse* p, double* out)
{
    int start = p->pos;
    int i = p->pos;
    int digits = 0;
    int frac = 0;
    int expd = 0;
    char tmp[JSON_MAX_NUM];
    int n;

    if (i < p->len && p->s[i] == '-') i++;
    while (i < p->len && p->s[i] >= '0' && p->s[i] <= '9') {
        i++;
        digits++;
    }
    if (digits == 0) {
        jerr(p, "非法数字");
        return 0;
    }
    if (i < p->len && p->s[i] == '.') {
        i++;
        while (i < p->len && p->s[i] >= '0' && p->s[i] <= '9') {
            i++;
            frac++;
        }
        if (frac == 0) {
            jerr(p, "数字缺少小数部分");
            return 0;
        }
    }
    if (i < p->len && (p->s[i] == 'e' || p->s[i] == 'E')) {
        int e = i + 1;
        if (e < p->len && (p->s[e] == '+' || p->s[e] == '-')) e++;
        while (e < p->len && p->s[e] >= '0' && p->s[e] <= '9') {
            e++;
            expd++;
        }
        if (expd == 0) {
            jerr(p, "指数缺少数字");
            return 0;
        }
        i = e;
    }
    n = i - start;
    if (n >= JSON_MAX_NUM) {
        jerr(p, "数字过长");
        return 0;
    }
    memcpy(tmp, p->s + start, (size_t)n);
    tmp[n] = 0;
    *out = strtod(tmp, NULL);
    p->pos = i;
    return 1;
}

static JVal* jparse_value(JParse* p);

static void jarr_push(JVal* a, JVal* v)
{
    if (a->u.arr.n == a->u.arr.cap) {
        int ncap = a->u.arr.cap > 0 ? a->u.arr.cap * 2 : 8;
        a->u.arr.v = (JVal**)xrealloc(a->u.arr.v, (size_t)ncap * sizeof(JVal*));
        a->u.arr.cap = ncap;
    }
    a->u.arr.v[a->u.arr.n] = v;
    a->u.arr.n++;
}

static void jobj_push(JVal* o, char* k, JVal* v)
{
    if (o->u.obj.n == o->u.obj.cap) {
        int ncap = o->u.obj.cap > 0 ? o->u.obj.cap * 2 : 8;
        o->u.obj.k = (char**)xrealloc(o->u.obj.k, (size_t)ncap * sizeof(char*));
        o->u.obj.v = (JVal**)xrealloc(o->u.obj.v, (size_t)ncap * sizeof(JVal*));
        o->u.obj.cap = ncap;
    }
    o->u.obj.k[o->u.obj.n] = k;
    o->u.obj.v[o->u.obj.n] = v;
    o->u.obj.n++;
}

static JVal* jparse_array(JParse* p)
{
    JVal* a;

    p->pos++;
    if (++p->depth > JSON_MAX_DEPTH) {
        jerr(p, "嵌套层级超过上限");
        p->depth--;
        return NULL;
    }
    a = jnew(JARR);
    jskip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == ']') {
        p->pos++;
        p->depth--;
        return a;
    }
    for (;;) {
        JVal* v = jparse_value(p);
        if (!v) {
            json_free(a);
            p->depth--;
            return NULL;
        }
        jarr_push(a, v);
        jskip_ws(p);
        if (p->pos < p->len && p->s[p->pos] == ',') {
            p->pos++;
            jskip_ws(p);
            /* 允许尾随逗号 */
            if (p->pos < p->len && p->s[p->pos] == ']') {
                p->pos++;
                p->depth--;
                return a;
            }
            continue;
        }
        if (p->pos < p->len && p->s[p->pos] == ']') {
            p->pos++;
            p->depth--;
            return a;
        }
        jerr(p, "数组未正确结束");
        json_free(a);
        p->depth--;
        return NULL;
    }
}

static JVal* jparse_object(JParse* p)
{
    JVal* o;

    p->pos++;
    if (++p->depth > JSON_MAX_DEPTH) {
        jerr(p, "嵌套层级超过上限");
        p->depth--;
        return NULL;
    }
    o = jnew(JOBJ);
    jskip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') {
        p->pos++;
        p->depth--;
        return o;
    }
    for (;;) {
        char* k;
        JVal* v;

        jskip_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != '"') {
            jerr(p, "对象的键必须是字符串");
            break;
        }
        k = jparse_string(p, NULL);
        if (!k) break;
        jskip_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != ':') {
            free(k);
            jerr(p, "缺少冒号");
            break;
        }
        p->pos++;
        v = jparse_value(p);
        if (!v) {
            free(k);
            break;
        }
        jobj_push(o, k, v);
        jskip_ws(p);
        if (p->pos < p->len && p->s[p->pos] == ',') {
            p->pos++;
            jskip_ws(p);
            if (p->pos < p->len && p->s[p->pos] == '}') {
                p->pos++;
                return o;
            }
            continue;
        }
        if (p->pos < p->len && p->s[p->pos] == '}') {
            p->pos++;
            p->depth--;
            return o;
        }
        jerr(p, "对象未正确结束");
        break;
    }
    json_free(o);
    p->depth--;
    return NULL;
}

static int jmatch(JParse* p, const char* lit)
{
    int n = (int)strlen(lit);

    if (p->pos + n > p->len) return 0;
    if (memcmp(p->s + p->pos, lit, (size_t)n) != 0) return 0;
    p->pos += n;
    return 1;
}

static JVal* jparse_value(JParse* p)
{
    char c;

    jskip_ws(p);
    if (p->pos >= p->len) {
        jerr(p, "意外结束");
        return NULL;
    }
    c = p->s[p->pos];
    if (c == '{') return jparse_object(p);
    if (c == '[') return jparse_array(p);
    if (c == '"') {
        int len = 0;
        char* s = jparse_string(p, &len);
        JVal* v;

        if (!s) return NULL;
        v = jnew(JSTR);
        v->u.str.s = s;
        v->u.str.len = len;
        return v;
    }
    if (c == 't' || c == 'f' || c == 'n') {
        JVal* v;

        if (c == 't') {
            if (!jmatch(p, "true")) {
                jerr(p, "非法字面量");
                return NULL;
            }
            v = jnew(JBOOL);
            v->u.b = 1;
            return v;
        }
        if (c == 'f') {
            if (!jmatch(p, "false")) {
                jerr(p, "非法字面量");
                return NULL;
            }
            v = jnew(JBOOL);
            v->u.b = 0;
            return v;
        }
        if (!jmatch(p, "null")) {
            jerr(p, "非法字面量");
            return NULL;
        }
        return jnew(JNULL);
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        double d = 0.0;
        JVal* v;

        if (!jscan_number(p, &d)) return NULL;
        v = jnew(JNUM);
        v->u.n = d;
        return v;
    }
    jerr(p, "无法识别的值");
    return NULL;
}

JVal* json_parse(const char* text, int len, char* err, int errlen)
{
    JParse p;
    JVal* v;

    if (err && errlen > 0) err[0] = 0;
    if (!text) {
        if (err && errlen > 0) snprintf(err, (size_t)errlen, "输入为空 (偏移 0)");
        return NULL;
    }
    if (len <= 0) len = (int)strlen(text);
    p.s = text;
    p.len = len;
    p.pos = 0;
    p.depth = 0;
    p.err = err;
    p.errlen = errlen;
    /* 跳过 UTF-8 BOM */
    if (len >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        p.pos = 3;
    }
    v = jparse_value(&p);
    if (!v) return NULL;
    jskip_ws(&p);
    if (p.pos != p.len) {
        jerr(&p, "多余的内容");
        json_free(v);
        return NULL;
    }
    return v;
}

void json_free(JVal* v)
{
    int i;

    if (!v) return;
    switch (v->t) {
    case JSTR:
        free(v->u.str.s);
        break;
    case JARR:
        for (i = 0; i < v->u.arr.n; i++) json_free(v->u.arr.v[i]);
        free(v->u.arr.v);
        break;
    case JOBJ:
        for (i = 0; i < v->u.obj.n; i++) {
            free(v->u.obj.k[i]);
            json_free(v->u.obj.v[i]);
        }
        free(v->u.obj.k);
        free(v->u.obj.v);
        break;
    default:
        break;
    }
    free(v);
}

JVal* json_get(const JVal* o, const char* key)
{
    int i;

    if (!o || o->t != JOBJ || !key) return NULL;
    for (i = 0; i < o->u.obj.n; i++) {
        if (strcmp(o->u.obj.k[i], key) == 0) return o->u.obj.v[i];
    }
    return NULL;
}

JVal* json_at(const JVal* v, int i)
{
    if (!v || v->t != JARR) return NULL;
    if (i < 0 || i >= v->u.arr.n) return NULL;
    return v->u.arr.v[i];
}

int json_len(const JVal* v)
{
    if (!v || v->t != JARR) return 0;
    return v->u.arr.n;
}

const char* json_str(const JVal* v, const char* def)
{
    if (!v || v->t != JSTR || !v->u.str.s) return def;
    return v->u.str.s;
}

double json_num(const JVal* v, double def)
{
    if (!v || v->t != JNUM) return def;
    return v->u.n;
}

int json_int(const JVal* v, int def)
{
    double d;

    if (!v || v->t != JNUM) return def;
    d = v->u.n;
    if (d >= 2147483647.0) return INT_MAX;
    if (d <= -2147483648.0) return INT_MIN;
    return (int)d;
}

long long json_ll(const JVal* v, long long def)
{
    double d;

    if (!v || v->t != JNUM) return def;
    d = v->u.n;
    if (d >= 9223372036854775808.0) return LLONG_MAX;
    if (d <= -9223372036854775808.0) return LLONG_MIN;
    return (long long)d;
}

int json_bool(const JVal* v, int def)
{
    if (!v || v->t != JBOOL) return def;
    return v->u.b != 0;
}

void json_escape(const char* s, int len, Buf* out)
{
    int i;

    if (!out) return;
    if (!s) {
        buf_adds(out, "\"\"");
        return;
    }
    if (len < 0) len = (int)strlen(s);
    buf_addc(out, '"');
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];

        switch (c) {
        case '"': buf_adds(out, "\\\""); break;
        case '\\': buf_adds(out, "\\\\"); break;
        case '/': buf_adds(out, "\\/"); break;
        case '\b': buf_adds(out, "\\b"); break;
        case '\f': buf_adds(out, "\\f"); break;
        case '\n': buf_adds(out, "\\n"); break;
        case '\r': buf_adds(out, "\\r"); break;
        case '\t': buf_adds(out, "\\t"); break;
        default:
            if (c < 0x20) {
                char hex[8];
                snprintf(hex, sizeof(hex), "\\u%04X", (unsigned)c);
                buf_adds(out, hex);
            } else {
                buf_addc(out, (char)c);
            }
            break;
        }
    }
    buf_addc(out, '"');
}
