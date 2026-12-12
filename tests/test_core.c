/* 核心模块单元测试，纯 C，可在 Linux 与 Windows 下编译运行 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "json.h"
#include "str.h"
#include "ver.h"

/* 解析辅助，失败返回 NULL */
static JVal* jp(const char* s)
{
    return json_parse(s, (int)strlen(s), NULL, 0);
}

static void test_buf(void)
{
    Buf b;
    char big[600];
    const char bin[3] = { 'a', 0, 'b' };

    buf_init(&b);
    assert(b.len == 0);
    assert(strcmp(buf_cstr(&b), "") == 0);

    buf_adds(&b, "abc");
    buf_add(&b, "de", 2);
    buf_addc(&b, '!');
    buf_printf(&b, "%d-%s", 42, "x");
    assert(b.len == (int)strlen("abcde!42-x"));
    assert(strcmp(buf_cstr(&b), "abcde!42-x") == 0);

    buf_reset(&b);
    assert(b.len == 0);
    assert(strcmp(buf_cstr(&b), "") == 0);

    memset(big, 'z', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    buf_printf(&b, "%s", big);
    assert(b.len == (int)strlen(big));
    assert(strcmp(buf_cstr(&b), big) == 0);

    buf_reset(&b);
    buf_add(&b, bin, 3);
    assert(b.len == 3);
    assert(b.s[0] == 'a' && b.s[1] == 0 && b.s[2] == 'b' && b.s[3] == 0);

    buf_reserve(&b, 4096);
    assert(b.cap >= 4097);
    b.s[b.len] = 0;

    buf_free(&b);
    assert(b.s == NULL && b.len == 0 && b.cap == 0);
}

static void test_str(void)
{
    char s[64];
    char* f;
    char u8[32];
    uint32_t h;

    f = str_fmt("%s-%d", "ok", 7);
    assert(f && strcmp(f, "ok-7") == 0);
    free(f);

    f = str_fmt("%s", "");
    assert(f && f[0] == 0);
    free(f);

    assert(str_ieq("ABC", "abc") == 1);
    assert(str_ieq("AbC", "aBc") == 1);
    assert(str_ieq("abc", "abcd") == 0);
    assert(str_ieq("", "") == 1);
    /* 非 ASCII 字节按原样比较 */
    assert(str_ieq("é", "É") == 0);

    assert(str_starts("PluginBox", "Plugin") == 1);
    assert(str_starts("PluginBox", "plugin") == 0);
    assert(str_starts("a", "") == 1);
    assert(str_istarts("PluginBox", "pLuGiN") == 1);
    assert(str_istarts("PluginBox", "Box") == 0);

    assert(str_ends_iext("a.TXT", "txt") == 1);
    assert(str_ends_iext("a.tar.GZ", "gz") == 1);
    assert(str_ends_iext("a.txt.bak", "txt") == 0);
    assert(str_ends_iext("archive", "zip") == 0);
    assert(str_ends_iext(".hidden", "hidden") == 0);
    assert(str_ends_iext("a.", "") == 0);

    strcpy(s, "  \t hello world \r\n");
    str_trim(s);
    assert(strcmp(s, "hello world") == 0);
    strcpy(s, "   ");
    str_trim(s);
    assert(strcmp(s, "") == 0);
    strcpy(s, "x");
    str_trim(s);
    assert(strcmp(s, "x") == 0);

    assert(strcmp(str_ext("a/b/c.tar.gz"), "gz") == 0);
    assert(strcmp(str_ext("c:\\dir.with.dot\\file"), "") == 0);
    assert(strcmp(str_ext("noext"), "") == 0);
    assert(strcmp(str_ext("a."), "") == 0);
    assert(strcmp(str_ext(".gitignore"), "") == 0);
    assert(strcmp(str_ext("dir.ext/a.txt"), "txt") == 0);

    assert(strcmp(str_basename("C:\\Users\\x\\a.txt"), "a.txt") == 0);
    assert(strcmp(str_basename("/usr/local/bin"), "bin") == 0);
    assert(strcmp(str_basename("abc"), "abc") == 0);
    assert(strcmp(str_basename(""), "") == 0);
    assert(strcmp(str_basename("a/b/"), "") == 0);

    strcpy(u8, "中文abc");
    str_truncate_utf8(u8, 4);
    assert(strcmp(u8, "中") == 0);
    strcpy(u8, "中文abc");
    str_truncate_utf8(u8, 6);
    assert(strcmp(u8, "中文") == 0);
    strcpy(u8, "中文abc");
    str_truncate_utf8(u8, 3);
    assert(strcmp(u8, "中") == 0);
    strcpy(u8, "中文abc");
    str_truncate_utf8(u8, 100);
    assert(strcmp(u8, "中文abc") == 0);
    strcpy(u8, "中文");
    str_truncate_utf8(u8, 0);
    assert(strcmp(u8, "") == 0);

    h = str_hash("");
    assert(h == 0x811c9dc5u);
    h = str_hash("a");
    assert(h == 0xe40c292cu);
    h = str_hash("foobar");
    assert(h == 0xbf9cf968u);
    assert(str_hash("abc") == str_hash("abc"));
    assert(str_hash("abc") != str_hash("abd"));

    assert(str_icontains("Hello World", "LO WO") == 1);
    assert(str_icontains("PluginBox", "box") == 1);
    assert(str_icontains("PluginBox", "xyz") == 0);
    assert(str_icontains("abc", "") == 1);
    assert(str_icontains("", "a") == 0);
}

static void test_vecstr(void)
{
    VecStr a;

    vecstr_init(&a);
    assert(a.n == 0 && a.cap == 0 && a.v == NULL);
    vecstr_push(&a, "alpha");
    vecstr_push(&a, "beta");
    vecstr_push(&a, "gamma");
    assert(a.n == 3);
    assert(vecstr_find(&a, "beta") == 1);
    assert(vecstr_find(&a, "gamma") == 2);
    assert(vecstr_find(&a, "missing") == -1);
    assert(vecstr_find(&a, "") == -1);
    vecstr_free(&a);
    assert(a.n == 0 && a.v == NULL);
}

static void test_error(void)
{
    pb_set_error("错误 %d", 42);
    assert(strcmp(pb_last_error(), "错误 42") == 0);
    pb_set_error("%s", "");
    assert(strcmp(pb_last_error(), "") == 0);
    pb_log("测试日志 %s", "ok");
    assert(pb_last_error() != NULL);
}

static void test_ver(void)
{
    assert(ver_cmp("1.20.4", "1.20.10") == -1);
    assert(ver_cmp("v1.0", "1.0.0") == 0);
    assert(ver_cmp("1.2.3-beta", "1.2.3") == -1);
    assert(ver_cmp("1.0.0", "1.0.1") == -1);
    assert(ver_cmp("2.0", "1.9.9") == 1);
    assert(ver_cmp("1.0.0+build", "1.0.0") == 0);
    assert(ver_cmp("1.0.0-beta+2020", "1.0.0") == -1);
    assert(ver_cmp("v1.2.3", "V1.2.3") == 0);
    assert(ver_cmp("1.2", "1.2.0.0") == 0);
    assert(ver_cmp("1.02", "1.2") == 0);
    assert(ver_cmp("0.9", "1.0") == -1);
    assert(ver_cmp("abc", "0") == 0);
    assert(ver_cmp("1.2.3-rc1", "1.2.3-beta") == 1);
    assert(ver_cmp("1.2.3", "1.2.3") == 0);
    assert(ver_cmp("1.10", "1.9") == 1);
    assert(ver_cmp("2026.12", "2026.11.30") == 1);
    assert(ver_cmp("1.0.0-alpha.2", "1.0.0-alpha.1") == 1);
    assert(ver_cmp("", "0.0") == 0);
    assert(ver_cmp("1.2.3-", "1.2.3") == 0);
    assert(ver_newer("1.0.1", "1.0.0") == 1);
    assert(ver_newer("1.0.0", "1.0.0") == 0);
    assert(ver_newer("1.0.0", "1.0.1") == 0);
}

static void test_json_basic(void)
{
    const char* doc =
        "{\"name\":\"插件\",\"ver\":1.25,\"on\":true,\"off\":false,"
        "\"nil\":null,\"list\":[1,2,3],\"obj\":{\"k\":\"v\"},"
        "\"neg\":-3.5e2,\"s\":\"line\\nbreak\"}";
    JVal* root = jp(doc);
    JVal* list;
    JVal* nil;
    char err[128];

    assert(root != NULL);
    assert(root->t == JOBJ);
    assert(strcmp(json_str(json_get(root, "name"), ""), "插件") == 0);
    assert(json_num(json_get(root, "ver"), 0.0) == 1.25);
    assert(json_bool(json_get(root, "on"), 0) == 1);
    assert(json_bool(json_get(root, "off"), 1) == 0);
    assert(json_int(json_get(root, "ver"), 0) == 1);
    assert(json_ll(json_get(root, "ver"), 0) == 1);
    assert(json_num(json_get(root, "neg"), 0.0) == -350.0);
    assert(strcmp(json_str(json_get(root, "s"), ""), "line\nbreak") == 0);

    nil = json_get(root, "nil");
    assert(nil != NULL && nil->t == JNULL);
    assert(strcmp(json_str(nil, "def"), "def") == 0);
    assert(json_num(nil, 7.0) == 7.0);
    assert(json_int(nil, 8) == 8);
    assert(json_ll(nil, 9) == 9);
    assert(json_bool(nil, 1) == 1);

    list = json_get(root, "list");
    assert(list && list->t == JARR);
    assert(json_len(list) == 3);
    assert(json_num(json_at(list, 0), -1) == 1.0);
    assert(json_num(json_at(list, 1), -1) == 2.0);
    assert(json_at(list, 3) == NULL);
    assert(json_at(list, -1) == NULL);
    assert(json_get(list, "0") == NULL);
    assert(json_at(root, 0) == NULL);
    assert(json_len(root) == 0);
    assert(json_get(root, "missing") == NULL);
    assert(strcmp(json_str(json_get(root, "ver"), "d"), "d") == 0);
    assert(json_num(json_get(root, "name"), 9.5) == 9.5);
    assert(json_int(NULL, 3) == 3);
    assert(json_bool(json_get(root, "missing"), 1) == 1);

    assert(json_parse(NULL, 0, err, (int)sizeof(err)) == NULL);
    assert(strlen(err) > 0);

    json_free(root);
    json_free(NULL);
}

static void test_json_numbers(void)
{
    JVal* v = jp("[0,-1.5,2e3,1E-2,123456789,1.0]");

    assert(v && v->t == JARR);
    assert(json_len(v) == 6);
    assert(json_num(json_at(v, 0), -1) == 0.0);
    assert(json_num(json_at(v, 1), 0) == -1.5);
    assert(json_num(json_at(v, 2), 0) == 2000.0);
    assert(json_num(json_at(v, 3), 0) == 0.01);
    assert(json_int(json_at(v, 4), 0) == 123456789);
    assert(json_ll(json_at(v, 4), 0) == 123456789);
    assert(json_int(json_at(v, 5), 0) == 1);
    json_free(v);

    v = jp("null");
    assert(v && v->t == JNULL);
    json_free(v);

    v = jp("true");
    assert(v && v->t == JBOOL && json_bool(v, 0) == 1);
    json_free(v);

    v = jp("false");
    assert(v && v->t == JBOOL && json_bool(v, 1) == 0);
    json_free(v);
}

static void test_json_string(void)
{
    JVal* v;
    const char* s;

    /* 转义序列 */
    v = jp("\"a\\nb\\tc\\\\d\\\"e\\/f\\bg\\fh\\ri\"");
    assert(v && v->t == JSTR);
    s = json_str(v, NULL);
    assert(s && strcmp(s, "a\nb\tc\\d\"e/f\bg\fh\ri") == 0);
    json_free(v);

    /* \u4e2d\u6587 */
    v = jp("{\"u\":\"\\u4e2d\\u6587\"}");
    assert(v != NULL);
    {
        JVal* u = json_get(v, "u");
        assert(u && u->t == JSTR);
        assert(u->u.str.len == 6);
        assert(strcmp(u->u.str.s, "中文") == 0);
    }
    json_free(v);

    /* 代理对，输出 4 字节 UTF-8 */
    v = jp("{\"e\":\"\\ud83d\\ude00\"}");
    assert(v != NULL);
    {
        JVal* e = json_get(v, "e");
        assert(e && e->t == JSTR);
        assert(e->u.str.len == 4);
        assert(memcmp(e->u.str.s, "\xF0\x9F\x98\x80", 4) == 0);
    }
    json_free(v);

    /* \u0000 计入字节长度 */
    v = jp("\"a\\u0000b\"");
    assert(v && v->t == JSTR);
    assert(v->u.str.len == 3);
    assert(memcmp(v->u.str.s, "a\0b", 3) == 0);
    json_free(v);

    /* 直接写入的 UTF-8 原样保留 */
    v = jp("\"中文\"");
    assert(v && v->t == JSTR && v->u.str.len == 6);
    assert(strcmp(v->u.str.s, "中文") == 0);
    json_free(v);

    /* 重复键取第一个 */
    v = jp("{\"a\":1,\"a\":2}");
    assert(v != NULL);
    assert(json_int(json_get(v, "a"), 0) == 1);
    json_free(v);
}

static void test_json_bom_and_errors(void)
{
    const char* bad[] = {
        "",
        "{",
        "[1,2",
        "{\"a\":1,}",
        "{}x",
        "tru",
        "\"a\\q\"",
        "{\"a\" 1}",
        "\"abc",
        "[1.2.3]"
    };
    int i;

    {
        JVal* v = jp("\xEF\xBB\xBF{\"a\":1}");
        assert(v != NULL);
        assert(json_int(json_get(v, "a"), 0) == 1);
        json_free(v);
    }

    for (i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); i++) {
        char err[128];
        JVal* v;

        err[0] = 0;
        v = json_parse(bad[i], (int)strlen(bad[i]), err, (int)sizeof(err));
        assert(v == NULL);
        assert(err[0] != 0);
        assert(strstr(err, "偏移") != NULL);
        json_free(v);
    }

    /* 深度上限 128：100 层可解析，200 层拒绝 */
    {
        Buf b;
        JVal* v;
        int k;

        buf_init(&b);
        for (k = 0; k < 100; k++) buf_addc(&b, '[');
        for (k = 0; k < 100; k++) buf_addc(&b, ']');
        v = json_parse(buf_cstr(&b), b.len, NULL, 0);
        assert(v != NULL);
        json_free(v);
        buf_free(&b);

        buf_init(&b);
        for (k = 0; k < 200; k++) buf_addc(&b, '[');
        for (k = 0; k < 200; k++) buf_addc(&b, ']');
        v = json_parse(buf_cstr(&b), b.len, NULL, 0);
        assert(v == NULL);
        buf_free(&b);
    }
}

static void test_json_escape(void)
{
    const char raw[] = "a\"b\\c/d\ne\tf\x01" "中";
    const char* want = "\"a\\\"b\\\\c\\/d\\ne\\tf\\u0001中\"";
    Buf esc;
    Buf doc;
    JVal* v;

    buf_init(&esc);
    json_escape(raw, (int)strlen(raw), &esc);
    assert(strcmp(buf_cstr(&esc), want) == 0);

    buf_reset(&esc);
    json_escape("x\x1Fy", 3, &esc);
    assert(strcmp(buf_cstr(&esc), "\"x\\u001Fy\"") == 0);

    buf_reset(&esc);
    json_escape(NULL, 0, &esc);
    assert(strcmp(buf_cstr(&esc), "\"\"") == 0);

    buf_reset(&esc);
    json_escape("abc", -1, &esc);
    assert(strcmp(buf_cstr(&esc), "\"abc\"") == 0);

    /* 往返：转义后重新解析应得到原文 */
    buf_init(&doc);
    buf_adds(&doc, "{\"x\":");
    json_escape(raw, (int)strlen(raw), &doc);
    buf_adds(&doc, "}");
    v = json_parse(buf_cstr(&doc), doc.len, NULL, 0);
    assert(v != NULL);
    assert(strcmp(json_str(json_get(v, "x"), ""), raw) == 0);
    json_free(v);
    buf_free(&doc);
    buf_free(&esc);
}

int main(void)
{
    test_buf();
    test_str();
    test_vecstr();
    test_error();
    test_ver();
    test_json_basic();
    test_json_numbers();
    test_json_string();
    test_json_bom_and_errors();
    test_json_escape();

    printf("ALL TESTS PASSED\n");
    return 0;
}
