/* zip 模块测试：在 Linux 下直接运行，依赖 tests/make_zips.py 生成的测试包 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pack/zip.h"

#define PKG_DIR "/tmp/pbtest"
#define OUT_DIR PKG_DIR "/out"
#define EVIL_DIR PKG_DIR "/evil_out"
#define STORED_DIR PKG_DIR "/stored_out"
#define Z64_DIR PKG_DIR "/z64_out"
#define BAD_DIR PKG_DIR "/bad_out"

#define BIG_SIZE 200000
#define BIN_SIZE 4096

static int g_fail;
static int g_pass;

static void check(int cond, const char* what)
{
    if (cond) {
        g_pass++;
        printf("ok    %s\n", what);
    } else {
        g_fail++;
        printf("FAIL  %s\n", what);
    }
}

/* 递归删除，避免上次运行的残留干扰 */
static void remove_tree(const char* path)
{
    DIR* d = opendir(path);
    struct dirent* e;
    if (!d) {
        remove(path);
        return;
    }
    while ((e = readdir(d)) != NULL) {
        char sub[1024];
        struct stat st;
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
        if (stat(sub, &st) == 0 && S_ISDIR(st.st_mode)) remove_tree(sub);
        else remove(sub);
    }
    closedir(d);
    rmdir(path);
}

static int file_exists(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static long file_size(const char* path)
{
    FILE* f = fopen(path, "rb");
    long n;
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    n = ftell(f);
    fclose(f);
    return n;
}

static int file_eq(const char* path, const void* data, size_t n)
{
    FILE* f = fopen(path, "rb");
    unsigned char* tmp;
    size_t got;
    int ok;
    if (!f) return 0;
    tmp = (unsigned char*)malloc(n ? n : 1);
    if (!tmp) {
        fclose(f);
        return 0;
    }
    got = fread(tmp, 1, n, f);
    ok = (got == n) && (n == 0 || memcmp(tmp, data, n) == 0);
    /* 文件不应有多余尾部 */
    if (ok && fgetc(f) != EOF) ok = 0;
    free(tmp);
    fclose(f);
    return ok;
}

static void fill_big(unsigned char* out, size_t cap)
{
    size_t pos = 0;
    int i = 0;
    while (pos < cap) {
        char line[128];
        int n = snprintf(line, sizeof(line),
                         "行%06d PluginBox 压缩测试数据 abcdefghij\n", i++);
        int k;
        for (k = 0; k < n && pos < cap; k++) out[pos++] = (unsigned char)line[k];
    }
}

static void fill_bin(unsigned char* out, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) out[i] = (unsigned char)((i * 37 + 11) & 0xFF);
}

static void test_mixed(void)
{
    char err[512];
    Buf b;
    unsigned char* big;
    unsigned char* bin;

    printf("\n-- mixed.zip --\n");
    remove_tree(OUT_DIR);
    if (zip_extract(PKG_DIR "/mixed.zip", OUT_DIR, err, sizeof(err)) != 0) {
        check(0, "解压 mixed.zip");
        printf("      err: %s\n", err);
        return;
    }
    check(1, "解压 mixed.zip 返回成功");

    check(file_eq(OUT_DIR "/hello.txt", "hello zip\n", 10), "hello.txt 内容一致");

    big = (unsigned char*)malloc(BIG_SIZE);
    bin = (unsigned char*)malloc(BIN_SIZE);
    if (!big || !bin) {
        printf("FAIL  测试内存分配\n");
        g_fail++;
        free(big);
        free(bin);
        return;
    }
    fill_big(big, BIG_SIZE);
    fill_bin(bin, BIN_SIZE);

    check(file_size(OUT_DIR "/big.txt") == BIG_SIZE, "big.txt 大小 200000");
    check(file_eq(OUT_DIR "/big.txt", big, BIG_SIZE), "big.txt 内容一致");
    check(file_eq(OUT_DIR "/bin.dat", bin, BIN_SIZE), "bin.dat 内容一致");
    {
        /* 逐字节比较 50 行，避免依赖字符串字面量重复次数 */
        FILE* f = fopen(OUT_DIR "/sub/dir/nested.txt", "rb");
        int ok = 1;
        int i;
        if (!f) ok = 0;
        for (i = 0; ok && i < 50; i++) {
            char line[32];
            size_t got = fread(line, 1, 12, f);
            if (got != 12 || memcmp(line, "nested line\n", 12) != 0) ok = 0;
        }
        if (ok && fgetc(f) != EOF) ok = 0;
        if (f) fclose(f);
        check(ok, "sub/dir/nested.txt 内容一致");
    }
    check(file_eq(OUT_DIR "/中文名字.txt", "中文内容测试 PluginBox\n",
                  strlen("中文内容测试 PluginBox\n")),
          "中文文件名内容一致");
    check(file_size(OUT_DIR "/empty.txt") == 0, "empty.txt 为空文件");

    buf_init(&b);
    check(zip_read_file(PKG_DIR "/mixed.zip", "hello.txt", &b) == 0 &&
              b.len == 10 && memcmp(b.s, "hello zip\n", 10) == 0,
          "zip_read_file hello.txt");
    check(zip_read_file(PKG_DIR "/mixed.zip", "big.txt", &b) == 0 &&
              b.len == BIG_SIZE && memcmp(b.s, big, BIG_SIZE) == 0,
          "zip_read_file big.txt");
    check(zip_read_file(PKG_DIR "/mixed.zip", "HELLO.TXT", &b) != 0,
          "zip_read_file 大小写敏感");
    check(zip_read_file(PKG_DIR "/mixed.zip", "no_such.txt", &b) != 0,
          "zip_read_file 缺失项报错");
    buf_free(&b);

    check(zip_is_zip(PKG_DIR "/mixed.zip") == 1, "zip_is_zip 识别 zip");
    check(zip_is_zip(PKG_DIR "/notzip.bin") == 0, "zip_is_zip 拒绝非 zip");
    check(zip_is_zip(PKG_DIR "/不存在.zip") == 0, "zip_is_zip 不存在的文件");

    free(big);
    free(bin);
}

static void test_stored(void)
{
    char err[512];
    unsigned char bin[256];
    size_t i;

    printf("\n-- stored.zip --\n");
    remove_tree(STORED_DIR);
    if (zip_extract(PKG_DIR "/stored.zip", STORED_DIR, err, sizeof(err)) != 0) {
        check(0, "解压 stored.zip");
        printf("      err: %s\n", err);
        return;
    }
    check(1, "解压 stored.zip 返回成功");
    check(file_eq(STORED_DIR "/a.txt", "存A\n存A\n存A\n存A\n存A\n存A\n存A\n存A\n存A\n存A\n",
                  50),
          "a.txt 内容一致");
    for (i = 0; i < sizeof(bin); i++) bin[i] = (unsigned char)((i * 7 + 3) & 0xFF);
    check(file_eq(STORED_DIR "/b.bin", bin, sizeof(bin)), "b.bin 内容一致");
    check(file_eq(STORED_DIR "/sub/c.txt", "stored nested\n", 14),
          "sub/c.txt 内容一致");
}

static void test_zip64(void)
{
    char err[512];

    printf("\n-- zip64.zip --\n");
    remove_tree(Z64_DIR);
    if (zip_extract(PKG_DIR "/zip64.zip", Z64_DIR, err, sizeof(err)) != 0) {
        check(0, "解压 zip64.zip（EOCD64）");
        printf("      err: %s\n", err);
        return;
    }
    check(1, "解压 zip64.zip 返回成功");
    check(file_eq(Z64_DIR "/z64_1.txt", "zip64 one\n", 10), "z64_1.txt 内容一致");
    check(file_size(Z64_DIR "/z64_2.txt") == 1000, "z64_2.txt 大小 1000");
    check(file_eq(Z64_DIR "/z64_manual.txt", "zip64 extra field\n", 18),
          "ZIP64 扩展字段项解压正确");
}

/* 畸形包：必须返回错误而不是崩溃 */
static void test_bad_input(void)
{
    char err[512];
    Buf b;

    printf("\n-- 畸形包 --\n");
    remove_tree(BAD_DIR);

    err[0] = 0;
    check(zip_extract(PKG_DIR "/corrupt.zip", BAD_DIR, err, sizeof(err)) != 0 &&
              strstr(err, "第") != NULL,
          "CRC 不符时报错并指出项序号");
    check(!file_exists(BAD_DIR "/bad.txt"), "CRC 失败后不留下半个文件");

    buf_init(&b);
    check(zip_read_file(PKG_DIR "/corrupt.zip", "bad.txt", &b) != 0,
          "zip_read_file CRC 不符报错");
    buf_free(&b);

    err[0] = 0;
    check(zip_extract(PKG_DIR "/broken.zip", BAD_DIR, err, sizeof(err)) != 0 &&
              err[0] != 0,
          "截断包报错");

    err[0] = 0;
    remove_tree(BAD_DIR);
    check(zip_extract(PKG_DIR "/unsupported.zip", BAD_DIR, err, sizeof(err)) != 0 &&
              strstr(err, "压缩方法") != NULL,
          "未知压缩方法报错");
    check(!file_exists(BAD_DIR "/b.txt"), "未知方法项不写出文件");

    err[0] = 0;
    check(zip_extract(PKG_DIR "/empty.zip", BAD_DIR, err, sizeof(err)) != 0,
          "空文件报错");

    err[0] = 0;
    remove_tree(BAD_DIR);
    check(zip_extract(PKG_DIR "/empty_valid.zip", BAD_DIR, err, sizeof(err)) == 0,
          "合法空包解压成功");
    check(zip_is_zip(PKG_DIR "/empty_valid.zip") == 1,
          "zip_is_zip 识别只有 EOCD 的空包");

    err[0] = 0;
    check(zip_extract(PKG_DIR "/huge.zip", BAD_DIR, err, sizeof(err)) != 0 &&
              strstr(err, "声明大小异常") != NULL,
          "超过 256MB 的声明被拒绝");
    check(zip_extract(PKG_DIR "/notzip.bin", BAD_DIR, err, sizeof(err)) != 0,
          "非 zip 文件报错");
    check(zip_is_zip(PKG_DIR "/empty.zip") == 0, "zip_is_zip 拒绝空文件");
}

static void test_evil(void)
{
    char err[512];

    printf("\n-- evil.zip --\n");
    remove_tree(EVIL_DIR);
    remove(PKG_DIR "/evil.txt");
    remove(PKG_DIR "/abs.txt");
    zip_extract(PKG_DIR "/evil.zip", EVIL_DIR, err, sizeof(err));
    check(!file_exists(PKG_DIR "/evil.txt"), "未写出 ../evil.txt 到上级目录");
    check(!file_exists(PKG_DIR "/evil_out/../evil.txt"), "未写出穿越路径");
    check(!file_exists("/abs.txt"), "未写出 /abs.txt 到根目录");
    check(file_eq(EVIL_DIR "/safe.txt", "safe ok\n", 8), "合法项 safe.txt 正常解压");
}

int main(void)
{
    printf("zip 模块测试\n");
    test_mixed();
    test_stored();
    test_zip64();
    test_evil();
    test_bad_input();

    printf("\n结果：通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
