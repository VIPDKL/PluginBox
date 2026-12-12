/* ZIP 读取与解压，内置 inflate（RFC 1951），不依赖 zlib */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "zip.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#endif

/* ZIP 结构签名 */
#define ZF_SIG_LOCAL      0x04034b50u
#define ZF_SIG_CENTRAL    0x02014b50u
#define ZF_SIG_EOCD       0x06054b50u
#define ZF_SIG_EOCD64     0x06064b50u
#define ZF_SIG_EOCD64_LOC 0x07064b50u

/* 后续实现，先声明以便 Windows 分支提前使用 */
#ifdef _WIN32
static wchar_t* path_to_w(const char* s);
#endif
static FILE* zf_open_read(const char* path);
static FILE* zf_open_write(const char* path);
static int   zf_remove(const char* path);

/* 安全上限：单项 256MB，中央目录 64MB，最多 100 万个项 */
#define PB_ZIP_MAX_ENTRY ((uint64_t)256u * 1024u * 1024u)
#define PB_ZIP_MAX_CD    ((uint64_t)64u * 1024u * 1024u)
#define PB_ZIP_MAX_ITEMS ((uint64_t)1000000u)

/* ---------- 基础工具 ---------- */

static void set_err(char* err, int errlen, const char* fmt, ...)
{
    va_list ap;
    if (!err || errlen <= 0) return;
    va_start(ap, fmt);
    vsnprintf(err, (size_t)errlen, fmt, ap);
    va_end(ap);
}

static uint16_t rd16(const unsigned char* p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const unsigned char* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const unsigned char* p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

/* 大文件定位：Windows 用 64 位 CRT 接口，POSIX 用 fseeko */
#ifdef _WIN32
static int zf_seek_to(FILE* f, uint64_t off)
{
    return _fseeki64(f, (__int64)off, SEEK_SET) == 0 ? 0 : -1;
}
static int zf_seek_end(FILE* f)
{
    return _fseeki64(f, 0, SEEK_END) == 0 ? 0 : -1;
}
static int64_t zf_tell(FILE* f)
{
    return (int64_t)_ftelli64(f);
}
#else
static int zf_seek_to(FILE* f, uint64_t off)
{
    return fseeko(f, (off_t)off, SEEK_SET) == 0 ? 0 : -1;
}
static int zf_seek_end(FILE* f)
{
    return fseeko(f, 0, SEEK_END) == 0 ? 0 : -1;
}
static int64_t zf_tell(FILE* f)
{
    return (int64_t)ftello(f);
}
#endif

static int zf_file_size(FILE* f, uint64_t* out)
{
    int64_t pos;
    if (zf_seek_end(f) != 0) return -1;
    pos = zf_tell(f);
    if (pos < 0) return -1;
    *out = (uint64_t)pos;
    return zf_seek_to(f, 0);
}

/* ---------- 字节序与 CRC32 ---------- */

static uint32_t g_crc_table[256];
static int g_crc_ready;

static void crc_init(void)
{
    uint32_t i, j, c;
    if (g_crc_ready) return;
    for (i = 0; i < 256; i++) {
        c = i;
        for (j = 0; j < 8; j++)
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        g_crc_table[i] = c;
    }
    g_crc_ready = 1;
}

/* 累加 CRC32，调用方负责初值 0xFFFFFFFF 与末尾取反 */
static uint32_t crc_upd(uint32_t crc, const unsigned char* p, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        crc = g_crc_table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    return crc;
}

/* ---------- inflate 解码 ---------- */

#define INF_IBUF   8192
#define INF_WINDOW 32768
#define INF_CHUNK  16384
#define INF_OBUF   (INF_WINDOW + INF_CHUNK)

typedef int (*SinkFn)(void* ctx, const unsigned char* p, size_t n);

typedef struct {
    FILE* f;
    uint64_t left;              /* 剩余可读的压缩字节 */
    unsigned char ibuf[INF_IBUF];
    int ipos;
    int ilen;
    uint32_t bitbuf;
    int bitcnt;
    unsigned char* obuf;        /* 窗口 + 输出块，共 INF_OBUF 字节 */
    size_t olen;
    uint32_t crc;
    uint64_t total;
    uint64_t limit;             /* 声明解压大小，0 表示不检查 */
    int over;                   /* 输出超过声明大小 */
    int io;                     /* 写出失败 */
    SinkFn sink;
    void* ctx;
} Inf;

/* 从文件补充输入缓冲，没有数据返回 0 */
static int inf_fill(Inf* z)
{
    size_t want = sizeof(z->ibuf);
    size_t n;
    if (z->left == 0) return 0;
    if ((uint64_t)want > z->left) want = (size_t)z->left;
    n = fread(z->ibuf, 1, want, z->f);
    if (n == 0) return 0;
    z->left -= (uint64_t)n;
    z->ipos = 0;
    z->ilen = (int)n;
    return 1;
}

/* 取 n 位（n <= 24），低位在前 */
static int inf_bits(Inf* z, int n, uint32_t* out)
{
    if (n <= 0) {
        *out = 0;
        return 1;
    }
    while (z->bitcnt < n) {
        if (z->ipos >= z->ilen) {
            if (!inf_fill(z)) return 0;
        }
        z->bitbuf |= (uint32_t)z->ibuf[z->ipos++] << z->bitcnt;
        z->bitcnt += 8;
    }
    *out = z->bitbuf & ((1u << n) - 1u);
    z->bitbuf >>= n;
    z->bitcnt -= n;
    return 1;
}

/* 取一个字节（用于 stored 块） */
static int inf_byte(Inf* z, unsigned char* c)
{
    if (z->bitcnt >= 8) {
        *c = (unsigned char)(z->bitbuf & 0xFFu);
        z->bitbuf >>= 8;
        z->bitcnt -= 8;
        return 1;
    }
    if (z->ipos >= z->ilen) {
        if (!inf_fill(z)) return 0;
    }
    *c = z->ibuf[z->ipos++];
    return 1;
}

/* 把暂存区前部交给 sink，保留末尾 keep 字节作为滑动窗口 */
static int inf_flush(Inf* z, size_t keep)
{
    size_t n = z->olen - keep;
    if (n > 0) {
        if (z->sink(z->ctx, z->obuf, n) != 0) {
            z->io = 1;
            return 0;
        }
        z->olen -= n;
        if (keep > 0) memmove(z->obuf, z->obuf + n, z->olen);
    }
    return 1;
}

/* 输出一个字节：更新 CRC、总量，并在缓冲满时刷出 */
static int inf_put(Inf* z, unsigned char c)
{
    if (z->olen >= INF_OBUF) {
        if (!inf_flush(z, INF_WINDOW)) return 0;
    }
    z->obuf[z->olen++] = c;
    z->crc = g_crc_table[(z->crc ^ c) & 0xFFu] ^ (z->crc >> 8);
    z->total++;
    if (z->limit && z->total > z->limit) {
        z->over = 1;
        return 0;
    }
    return 1;
}

typedef struct {
    short count[16];
    short symbol[288];
} Huff;

/* 按码长构建规范 Huffman 表；返回剩余码空间，负数为溢出 */
static int huff_build(Huff* h, const short* lens, int n)
{
    short offs[16];
    int i, len, left;
    for (i = 0; i < 16; i++) h->count[i] = 0;
    for (i = 0; i < n; i++) h->count[lens[i]]++;
    if (h->count[0] == n) return 0;
    left = 1;
    for (len = 1; len <= 15; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return -1;
    }
    offs[1] = 0;
    for (len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (i = 0; i < n; i++) {
        if (lens[i]) h->symbol[offs[lens[i]]++] = (short)i;
    }
    return left;
}

/* 解码一个符号，失败返回 -1 */
static int huff_decode(Inf* z, const Huff* h)
{
    int len, code = 0, first = 0, index = 0, count;
    for (len = 1; len <= 15; len++) {
        uint32_t bit;
        if (!inf_bits(z, 1, &bit)) return -1;
        code |= (int)bit;
        count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static const short g_len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51,
    59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const short g_len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4,
    4, 5, 5, 5, 5, 0
};
static const short g_dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
    513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const short g_dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10,
    10, 11, 11, 12, 12, 13, 13
};

/* 解码长度/距离码直到本块结束 */
static int inf_codes(Inf* z, const Huff* lit, const Huff* dst)
{
    unsigned char c;
    for (;;) {
        int sym = huff_decode(z, lit);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (!inf_put(z, (unsigned char)sym)) return -1;
            continue;
        }
        if (sym == 256) return 0;
        sym -= 257;
        if (sym >= 29) return -1;
        {
            uint32_t v = 0;
            int len, dsym, d, i;
            if (!inf_bits(z, g_len_extra[sym], &v)) return -1;
            len = g_len_base[sym] + (int)v;
            dsym = huff_decode(z, dst);
            if (dsym < 0 || dsym >= 30) return -1;
            if (!inf_bits(z, g_dist_extra[dsym], &v)) return -1;
            d = g_dist_base[dsym] + (int)v;
            if ((size_t)d > z->olen) return -1;   /* 距离越界 */
            for (i = 0; i < len; i++) {
                c = z->obuf[z->olen - (size_t)d];
                if (!inf_put(z, c)) return -1;
            }
        }
    }
}

/* stored 块：先对齐到字节边界 */
static int inf_stored(Inf* z)
{
    uint32_t len, nlen;
    int drop = z->bitcnt & 7;
    int i;
    z->bitbuf >>= drop;
    z->bitcnt -= drop;
    if (!inf_bits(z, 16, &len)) return -1;
    if (!inf_bits(z, 16, &nlen)) return -1;
    if ((len ^ 0xFFFFu) != nlen) return -1;
    for (i = 0; i < (int)len; i++) {
        unsigned char c;
        if (!inf_byte(z, &c)) return -1;
        if (!inf_put(z, c)) return -1;
    }
    return 0;
}

/* 固定 Huffman 块 */
static int inf_fixed(Inf* z)
{
    short lens[288];
    Huff lit, dst;
    int i;
    for (i = 0; i < 144; i++) lens[i] = 8;
    for (; i < 256; i++) lens[i] = 9;
    for (; i < 280; i++) lens[i] = 7;
    for (; i < 288; i++) lens[i] = 8;
    if (huff_build(&lit, lens, 288) < 0) return -1;
    for (i = 0; i < 30; i++) lens[i] = 5;
    if (huff_build(&dst, lens, 30) < 0) return -1;
    return inf_codes(z, &lit, &dst);
}

/* 动态 Huffman 块 */
static int inf_dynamic(Inf* z)
{
    static const short order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    short lens[320];
    short clens[19];
    Huff clh, lit, dst;
    uint32_t v = 0;
    int hlit, hdist, hclen, i, n;

    if (!inf_bits(z, 5, &v)) return -1;
    hlit = (int)v + 257;
    if (!inf_bits(z, 5, &v)) return -1;
    hdist = (int)v + 1;
    if (!inf_bits(z, 4, &v)) return -1;
    hclen = (int)v + 4;
    if (hlit > 286 || hdist > 30) return -1;

    for (i = 0; i < 19; i++) clens[i] = 0;
    for (i = 0; i < hclen; i++) {
        if (!inf_bits(z, 3, &v)) return -1;
        clens[order[i]] = (short)v;
    }
    if (huff_build(&clh, clens, 19) < 0) return -1;

    n = hlit + hdist;
    for (i = 0; i < 320; i++) lens[i] = 0;
    i = 0;
    while (i < n) {
        int sym = huff_decode(z, &clh);
        int rep;
        if (sym < 0) return -1;
        if (sym < 16) {
            lens[i++] = (short)sym;
            continue;
        }
        if (sym == 16) {
            short prev;
            if (i == 0) return -1;
            if (!inf_bits(z, 2, &v)) return -1;
            rep = 3 + (int)v;
            prev = lens[i - 1];
            if (rep > n - i) return -1;
            while (rep-- > 0) lens[i++] = prev;
        } else if (sym == 17) {
            if (!inf_bits(z, 3, &v)) return -1;
            rep = 3 + (int)v;
            if (rep > n - i) return -1;
            while (rep-- > 0) lens[i++] = 0;
        } else {
            if (!inf_bits(z, 7, &v)) return -1;
            rep = 11 + (int)v;
            if (rep > n - i) return -1;
            while (rep-- > 0) lens[i++] = 0;
        }
    }
    if (lens[256] == 0) return -1;   /* 缺少块结束符 */
    if (huff_build(&lit, lens, hlit) < 0) return -1;
    if (huff_build(&dst, lens + hlit, hdist) < 0) return -1;
    return inf_codes(z, &lit, &dst);
}

static int inf_run(Inf* z)
{
    for (;;) {
        uint32_t last = 0, type = 0;
        if (!inf_bits(z, 1, &last)) return -1;
        if (!inf_bits(z, 2, &type)) return -1;
        if (type == 0) {
            if (inf_stored(z) != 0) return -1;
        } else if (type == 1) {
            if (inf_fixed(z) != 0) return -1;
        } else if (type == 2) {
            if (inf_dynamic(z) != 0) return -1;
        } else {
            return -1;
        }
        if (last) break;
    }
    return 0;
}

/* 解压一段 deflate 流；limit 为声明大小，超出视为数据损坏 */
static int inf_decompress(FILE* f, uint64_t clen, uint64_t limit, SinkFn sink,
                          void* ctx, uint64_t* out_total, uint32_t* out_crc)
{
    Inf* z = (Inf*)calloc(1, sizeof(Inf));
    int rc;
    if (!z) return -2;
    z->obuf = (unsigned char*)malloc(INF_OBUF);
    if (!z->obuf) {
        free(z);
        return -2;
    }
    z->f = f;
    z->left = clen;
    z->limit = limit;
    z->crc = 0xFFFFFFFFu;
    z->sink = sink;
    z->ctx = ctx;
    rc = inf_run(z);
    if (rc == 0 && !inf_flush(z, 0)) rc = -1;
    if (z->io) rc = -2;
    else if (rc == 0 && z->over) rc = -1;
    if (rc == 0) {
        *out_total = z->total;
        *out_crc = z->crc ^ 0xFFFFFFFFu;
    }
    free(z->obuf);
    free(z);
    return rc;
}

/* ---------- ZIP 目录结构 ---------- */

typedef struct {
    char* name;
    uint16_t flags;
    uint16_t method;
    uint32_t crc;
    uint32_t attr;
    uint64_t csize;
    uint64_t usize;
    uint64_t local_off;
} ZipEnt;

typedef struct {
    uint64_t cd_off;
    uint64_t cd_size;
    uint64_t count;
} ZipDirInfo;

static void free_ents(ZipEnt* ents, uint64_t n)
{
    uint64_t i;
    if (!ents) return;
    for (i = 0; i < n; i++) free(ents[i].name);
    free(ents);
}

/* 解析 ZIP64 扩展字段（0x0001），仅补齐被标记为 0xFFFFFFFF 的字段 */
static void apply_extra(const unsigned char* ex, size_t elen, ZipEnt* e)
{
    size_t i = 0;
    while (i + 4 <= elen) {
        uint16_t id = rd16(ex + i);
        uint16_t sz = rd16(ex + i + 2);
        const unsigned char* d = ex + i + 4;
        if (i + 4 + (size_t)sz > elen) return;
        if (id == 0x0001) {
            size_t p = 0;
            if (e->usize == 0xFFFFFFFFu && p + 8 <= (size_t)sz) {
                e->usize = rd64(d + p);
                p += 8;
            }
            if (e->csize == 0xFFFFFFFFu && p + 8 <= (size_t)sz) {
                e->csize = rd64(d + p);
                p += 8;
            }
            if (e->local_off == 0xFFFFFFFFu && p + 8 <= (size_t)sz) {
                e->local_off = rd64(d + p);
                p += 8;
            }
            return;
        }
        i += 4 + (size_t)sz;
    }
}

/* 定位中央目录，含 ZIP64 EOCD 处理 */
static int find_dir_info(FILE* f, uint64_t fsize, ZipDirInfo* di, char* msg, int msglen)
{
    unsigned char* tail;
    uint64_t tail_len, start, eocd_pos;
    int i, found = 0;

    if (fsize < 22) {
        set_err(msg, msglen, "文件过小，不是有效的 ZIP");
        return -1;
    }
    tail_len = fsize < (uint64_t)(22 + 65535) ? fsize : (uint64_t)(22 + 65535);
    start = fsize - tail_len;
    tail = (unsigned char*)malloc((size_t)tail_len);
    if (!tail) {
        set_err(msg, msglen, "内存不足");
        return -1;
    }
    if (zf_seek_to(f, start) != 0 ||
        fread(tail, 1, (size_t)tail_len, f) != (size_t)tail_len) {
        free(tail);
        set_err(msg, msglen, "读取文件末尾失败");
        return -1;
    }
    for (i = (int)tail_len - 22; i >= 0; i--) {
        if (rd32(tail + i) == ZF_SIG_EOCD) {
            found = 1;
            break;
        }
    }
    if (!found) {
        free(tail);
        set_err(msg, msglen, "未找到中央目录结束记录");
        return -1;
    }
    eocd_pos = start + (uint64_t)i;
    di->count = rd16(tail + i + 10);
    di->cd_size = rd32(tail + i + 12);
    di->cd_off = rd32(tail + i + 16);
    free(tail);

    /* EOCD 前 20 字节可能是 ZIP64 定位器 */
    if (eocd_pos >= 20) {
        unsigned char loc[20];
        unsigned char h[56];
        if (zf_seek_to(f, eocd_pos - 20) == 0 && fread(loc, 1, 20, f) == 20 &&
            rd32(loc) == ZF_SIG_EOCD64_LOC) {
            uint64_t off64 = rd64(loc + 8);
            if (zf_seek_to(f, off64) == 0 && fread(h, 1, 56, f) == 56 &&
                rd32(h) == ZF_SIG_EOCD64) {
                uint64_t cnt = rd64(h + 32);
                uint64_t cds = rd64(h + 40);
                uint64_t cdo = rd64(h + 48);
                if (cnt) di->count = cnt;
                if (cds) {
                    di->cd_size = cds;
                    di->cd_off = cdo;
                }
            }
        }
    }

    if (di->cd_size > PB_ZIP_MAX_CD) {
        set_err(msg, msglen, "中央目录过大");
        return -1;
    }
    if (di->count > PB_ZIP_MAX_ITEMS) {
        set_err(msg, msglen, "项数过多");
        return -1;
    }
    if (di->cd_size && (di->cd_off > fsize || di->cd_size > fsize - di->cd_off)) {
        set_err(msg, msglen, "中央目录越界");
        return -1;
    }
    return 0;
}

/* 读取并解析全部中央目录项 */
static int read_dir(FILE* f, const ZipDirInfo* di, ZipEnt** out, uint64_t* out_n,
                    char* msg, int msglen)
{
    unsigned char* cd = NULL;
    ZipEnt* ents = NULL;
    uint64_t n = 0, cap = 0, pos = 0;

    *out = NULL;
    *out_n = 0;
    if (di->cd_size == 0) return 0;
    cd = (unsigned char*)malloc((size_t)di->cd_size);
    if (!cd) {
        set_err(msg, msglen, "内存不足");
        return -1;
    }
    if (zf_seek_to(f, di->cd_off) != 0 ||
        fread(cd, 1, (size_t)di->cd_size, f) != (size_t)di->cd_size) {
        free(cd);
        set_err(msg, msglen, "读取中央目录失败");
        return -1;
    }

    while (pos + 46 <= di->cd_size) {
        const unsigned char* p = cd + pos;
        uint16_t nlen, elen, clen;
        ZipEnt* e;
        uint64_t k;

        if (rd32(p) != ZF_SIG_CENTRAL) {
            if (n == 0) {
                set_err(msg, msglen, "中央目录签名错误");
                goto bad;
            }
            break;
        }
        nlen = rd16(p + 28);
        elen = rd16(p + 30);
        clen = rd16(p + 32);
        if (pos + 46 + nlen + elen + clen > di->cd_size) {
            set_err(msg, msglen, "中央目录项越界");
            goto bad;
        }
        if (n == cap) {
            uint64_t ncap = cap ? cap * 2 : 32;
            ZipEnt* t;
            if (ncap > PB_ZIP_MAX_ITEMS) ncap = PB_ZIP_MAX_ITEMS;
            if (n >= ncap) {
                set_err(msg, msglen, "项数过多");
                goto bad;
            }
            t = (ZipEnt*)realloc(ents, (size_t)ncap * sizeof(ZipEnt));
            if (!t) {
                set_err(msg, msglen, "内存不足");
                goto bad;
            }
            ents = t;
            cap = ncap;
        }
        e = &ents[n];
        memset(e, 0, sizeof(*e));
        e->flags = rd16(p + 8);
        e->method = rd16(p + 10);
        e->crc = rd32(p + 16);
        e->csize = rd32(p + 20);
        e->usize = rd32(p + 24);
        e->attr = rd32(p + 38);
        e->local_off = rd32(p + 42);
        e->name = (char*)malloc((size_t)nlen + 1);
        if (!e->name) {
            set_err(msg, msglen, "内存不足");
            goto bad;
        }
        if (nlen) memcpy(e->name, p + 46, nlen);
        e->name[nlen] = 0;
        for (k = 0; k < nlen; k++) {
            if (e->name[k] == '\\') e->name[k] = '/';
        }
        if (elen) apply_extra(p + 46 + nlen, elen, e);
        n++;
        pos += 46 + (uint64_t)nlen + elen + clen;
    }

    if (di->count && n != di->count) {
        pb_log("ZIP 中央目录项数不符：声明 %llu，解析 %llu",
               (unsigned long long)di->count, (unsigned long long)n);
    }
    free(cd);
    *out = ents;
    *out_n = n;
    return 0;

bad:
    free(cd);
    free_ents(ents, n);
    return -1;
}

/* 打开 ZIP 并加载目录 */
static int zip_open_dir(const char* path, FILE** out_f, ZipEnt** out_ents,
                        uint64_t* out_n, char* msg, int msglen)
{
    FILE* f;
    uint64_t fsize = 0;
    ZipDirInfo di;

    *out_f = NULL;
    *out_ents = NULL;
    *out_n = 0;
    f = zf_open_read(path);
    if (!f) {
        set_err(msg, msglen, "无法打开 ZIP 文件：%s", path);
        return -1;
    }
    if (zf_file_size(f, &fsize) != 0) {
        fclose(f);
        set_err(msg, msglen, "读取文件大小失败");
        return -1;
    }
    memset(&di, 0, sizeof(di));
    if (find_dir_info(f, fsize, &di, msg, msglen) != 0) {
        fclose(f);
        return -1;
    }
    if (read_dir(f, &di, out_ents, out_n, msg, msglen) != 0) {
        fclose(f);
        return -1;
    }
    *out_f = f;
    return 0;
}

/* 计算本地文件头之后的数据偏移 */
static int local_data_off(FILE* f, const ZipEnt* e, uint64_t* off, char* msg, int msglen)
{
    unsigned char h[30];
    if (zf_seek_to(f, e->local_off) != 0 || fread(h, 1, 30, f) != 30) {
        set_err(msg, msglen, "读取本地文件头失败");
        return -1;
    }
    if (rd32(h) != ZF_SIG_LOCAL) {
        set_err(msg, msglen, "本地文件头签名错误");
        return -1;
    }
    *off = e->local_off + 30 + (uint64_t)rd16(h + 26) + (uint64_t)rd16(h + 28);
    return 0;
}

/* ---------- 输出与文件系统 ---------- */

static int sink_file(void* ctx, const unsigned char* p, size_t n)
{
    FILE* f = (FILE*)ctx;
    if (n == 0) return 0;
    return fwrite(p, 1, n, f) == n ? 0 : -1;
}

static int sink_buf(void* ctx, const unsigned char* p, size_t n)
{
    Buf* b = (Buf*)ctx;
    if (n == 0) return 0;
    buf_add(b, p, (int)n);
    return 0;
}

/* 解出一项的数据，校验大小与 CRC；返回 0 表示成功 */
static int extract_data(FILE* zf, const ZipEnt* e, SinkFn sink, void* ctx,
                        uint64_t* out_total, uint32_t* out_crc, char* msg, int msglen)
{
    uint64_t off = 0, total = 0;
    uint32_t crc = 0xFFFFFFFFu;
    int rc;

    if (local_data_off(zf, e, &off, msg, msglen) != 0) return -1;
    if (zf_seek_to(zf, off) != 0) {
        set_err(msg, msglen, "定位数据区失败");
        return -1;
    }

    if (e->method == 0) {
        unsigned char tmp[16384];
        uint64_t left = e->csize;
        while (left > 0) {
            size_t want = (uint64_t)sizeof(tmp) < left ? sizeof(tmp) : (size_t)left;
            size_t got = fread(tmp, 1, want, zf);
            if (got != want) {
                set_err(msg, msglen, "读取压缩数据失败");
                return -1;
            }
            crc = crc_upd(crc, tmp, got);
            if (sink(ctx, tmp, got) != 0) {
                set_err(msg, msglen, "写出解压数据失败");
                return -1;
            }
            total += (uint64_t)got;
            left -= (uint64_t)got;
        }
        crc ^= 0xFFFFFFFFu;
    } else if (e->method == 8) {
        rc = inf_decompress(zf, e->csize, e->usize, sink, ctx, &total, &crc);
        if (rc == -2) {
            set_err(msg, msglen, "写出解压数据失败");
            return -1;
        }
        if (rc != 0) {
            set_err(msg, msglen, "deflate 数据损坏");
            return -1;
        }
    } else {
        set_err(msg, msglen, "不支持的压缩方法 %u", (unsigned)e->method);
        return -1;
    }

    if (total != e->usize) {
        set_err(msg, msglen, "解压大小不符（%llu / %llu）",
                (unsigned long long)total, (unsigned long long)e->usize);
        return -1;
    }
    if (crc != e->crc) {
        set_err(msg, msglen, "CRC32 校验失败");
        return -1;
    }
    *out_total = total;
    *out_crc = crc;
    return 0;
}

/* ---------- 路径处理 ---------- */

static int path_mkdir_one(const char* path)
{
#ifdef _WIN32
    wchar_t* w = path_to_w(path);
    int ok;
    if (!w) return -1;
    if (CreateDirectoryW(w, NULL)) ok = 0;
    else ok = (GetLastError() == ERROR_ALREADY_EXISTS) ? 0 : -1;
    free(w);
    return ok;
#else
    if (mkdir(path, 0755) == 0) return 0;
    return errno == EEXIST ? 0 : -1;
#endif
}

/* 逐级创建目录 */
static int mkdirs_p(const char* path)
{
    char tmp[PB_MAX_PATH];
    size_t i, len;

    if (!path || !path[0]) return -1;
    len = strlen(path);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, path, len + 1);
    for (i = 1; i < len; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char save = tmp[i];
            tmp[i] = 0;
#ifdef _WIN32
            /* 跳过 "C:" 这类盘符前缀 */
            if (!(i == 2 && tmp[1] == ':')) {
                if (path_mkdir_one(tmp) != 0) return -1;
            }
#else
            if (path_mkdir_one(tmp) != 0) return -1;
#endif
            tmp[i] = save;
        }
    }
    return path_mkdir_one(tmp);
}

/* 取父目录，无分隔符则清空 */
static void parent_dir(char* path)
{
    char* p = strrchr(path, '/');
#ifdef _WIN32
    char* q = strrchr(path, '\\');
    if (q && (!p || q > p)) p = q;
#endif
    if (!p) {
        path[0] = 0;
        return;
    }
    if (p == path) p[1] = 0;
    else *p = 0;
}

/* 拼目标路径，Windows 下统一成反斜杠 */
static int build_path(char* out, int cap, const char* dir, const char* rel)
{
    int n = snprintf(out, (size_t)cap, "%s/%s", dir, rel);
    if (n < 0 || n >= cap) return -1;
#ifdef _WIN32
    {
        char* p;
        for (p = out; *p; p++) {
            if (*p == '/') *p = '\\';
        }
    }
#endif
    return 0;
}

/* 校验项名并规范化成相对路径；不安全返回 0 */
static int entry_path_safe(const char* raw, char* out, int cap)
{
    int o = 0;
    const char* p = raw;

    if (!raw || !raw[0]) return 0;
    if (raw[0] == '/' || raw[0] == '\\') return 0;
    if (raw[1] == ':') return 0;   /* 盘符或备用流 */

    while (*p) {
        const char* seg = p;
        int slen;
        while (*p && *p != '/' && *p != '\\') {
            if (*p == ':') return 0;
            p++;
        }
        slen = (int)(p - seg);
        if (slen > 0 && !(slen == 1 && seg[0] == '.')) {
            if (slen == 2 && seg[0] == '.' && seg[1] == '.') return 0;
            if (o + slen + 2 >= cap) return 0;
            if (o > 0) out[o++] = '/';
            memcpy(out + o, seg, (size_t)slen);
            o += slen;
        }
        if (*p) p++;
    }
    out[o] = 0;
    return o > 0;
}

static int ent_is_dir(const ZipEnt* e)
{
    size_t l = strlen(e->name);
    if (l > 0 && e->name[l - 1] == '/') return 1;
    return (e->attr & 0x10u) != 0;
}

/* ---------- 对外接口 ---------- */

#ifdef _WIN32
/* UTF-8 转 UTF-16，非法 UTF-8 时退回系统代码页 */
static wchar_t* path_to_w(const char* s)
{
    int n;
    wchar_t* w;
    if (!s) return NULL;
    n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (n > 0) {
        w = (wchar_t*)malloc((size_t)n * sizeof(wchar_t));
        if (!w) return NULL;
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) == n) return w;
        free(w);
    }
    n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    w = (wchar_t*)malloc((size_t)n * sizeof(wchar_t));
    if (!w) return NULL;
    if (MultiByteToWideChar(CP_ACP, 0, s, -1, w, n) != n) {
        free(w);
        return NULL;
    }
    return w;
}

static FILE* zf_open_read(const char* path)
{
    wchar_t* w = path_to_w(path);
    FILE* f;
    if (!w) return NULL;
    f = _wfopen(w, L"rb");
    free(w);
    return f;
}

static FILE* zf_open_write(const char* path)
{
    wchar_t* w = path_to_w(path);
    FILE* f;
    if (!w) return NULL;
    f = _wfopen(w, L"wb");
    free(w);
    return f;
}

static int zf_remove(const char* path)
{
    wchar_t* w = path_to_w(path);
    int rc;
    if (!w) return -1;
    rc = _wremove(w);
    free(w);
    return rc;
}
#else
static FILE* zf_open_read(const char* path)
{
    return fopen(path, "rb");
}

static FILE* zf_open_write(const char* path)
{
    return fopen(path, "wb");
}

static int zf_remove(const char* path)
{
    return remove(path);
}
#endif

int zip_is_zip(const char* path)
{
    FILE* f;
    unsigned char h[4];
    size_t n;

    if (!path || !path[0]) return 0;
    f = zf_open_read(path);
    if (!f) return 0;
    n = fread(h, 1, sizeof(h), f);
    fclose(f);
    if (n != sizeof(h)) return 0;
    return rd32(h) == ZF_SIG_LOCAL || rd32(h) == ZF_SIG_EOCD;
}

int zip_extract(const char* zip_path, const char* dest_dir, char* err, int errlen)
{
    FILE* zf = NULL;
    ZipEnt* ents = NULL;
    uint64_t n = 0, i;
    uint64_t bad = 0, first_bad = 0;
    uint64_t skipped = 0;
    char msg[512];
    char badmsg[512];
    char badname[160];
    int rc = -1;

    if (err && errlen > 0) err[0] = 0;
    badmsg[0] = 0;
    badname[0] = 0;

    if (!zip_path || !zip_path[0] || !dest_dir || !dest_dir[0]) {
        set_err(err, errlen, "参数为空");
        return -1;
    }
    crc_init();
    if (mkdirs_p(dest_dir) != 0) {
        set_err(err, errlen, "无法创建目标目录：%s", dest_dir);
        return -1;
    }
    if (zip_open_dir(zip_path, &zf, &ents, &n, msg, sizeof(msg)) != 0) {
        set_err(err, errlen, "%s", msg);
        return -1;
    }

    for (i = 0; i < n; i++) {
        ZipEnt* e = &ents[i];
        char rel[PB_MAX_PATH];
        char full[PB_MAX_PATH];

        if (ent_is_dir(e)) {
            if (entry_path_safe(e->name, rel, (int)sizeof(rel)) &&
                build_path(full, (int)sizeof(full), dest_dir, rel) == 0) {
                mkdirs_p(full);
            }
            continue;
        }
        if (!entry_path_safe(e->name, rel, (int)sizeof(rel))) {
            pb_log("ZIP 跳过不安全路径项：%s", e->name);
            skipped++;
            continue;
        }
        if (e->method != 0 && e->method != 8) {
            snprintf(msg, sizeof(msg), "不支持的压缩方法 %u", (unsigned)e->method);
            goto item_fail;
        }
        if (e->flags & 0x0001u) {
            snprintf(msg, sizeof(msg), "不支持加密项");
            goto item_fail;
        }
        if (e->usize > PB_ZIP_MAX_ENTRY || e->csize > PB_ZIP_MAX_ENTRY) {
            snprintf(msg, sizeof(msg), "声明大小异常（%llu 字节）",
                     (unsigned long long)e->usize);
            goto item_fail;
        }
        if (build_path(full, (int)sizeof(full), dest_dir, rel) != 0) {
            snprintf(msg, sizeof(msg), "路径过长");
            goto item_fail;
        }
        {
            char dirbuf[PB_MAX_PATH];
            snprintf(dirbuf, sizeof(dirbuf), "%s", full);
            parent_dir(dirbuf);
            if (dirbuf[0] && mkdirs_p(dirbuf) != 0) {
                snprintf(msg, sizeof(msg), "无法创建目录");
                goto item_fail;
            }
        }
        {
            FILE* of = zf_open_write(full);
            uint64_t total = 0;
            uint32_t crc = 0;
            int erc;
            if (!of) {
                snprintf(msg, sizeof(msg), "无法创建文件");
                goto item_fail;
            }
            erc = extract_data(zf, e, sink_file, of, &total, &crc, msg, sizeof(msg));
            if (fclose(of) != 0 && erc == 0) {
                erc = -1;
                snprintf(msg, sizeof(msg), "写入文件失败");
            }
            if (erc == 0 && crc != e->crc) {
                erc = -1;
                snprintf(msg, sizeof(msg), "CRC32 校验失败");
            }
            if (erc != 0) {
                zf_remove(full);
                goto item_fail;
            }
        }
        continue;

item_fail:
        bad++;
        if (bad == 1) {
            first_bad = i + 1;
            snprintf(badmsg, sizeof(badmsg), "%s", msg);
            snprintf(badname, sizeof(badname), "%s", e->name);
        }
        pb_log("ZIP 第 %llu 项（%s）解压失败：%s",
               (unsigned long long)(i + 1), e->name, msg);
    }

    if (bad > 0) {
        set_err(err, errlen, "第 %llu 项（%s）解压失败：%s；共 %llu 项失败",
                (unsigned long long)first_bad, badname, badmsg,
                (unsigned long long)bad);
        goto done;
    }
    if (skipped > 0) {
        pb_log("ZIP 已跳过 %llu 个不安全路径项", (unsigned long long)skipped);
    }
    rc = 0;

done:
    free_ents(ents, n);
    if (zf) fclose(zf);
    return rc;
}

int zip_read_file(const char* zip_path, const char* entry, Buf* out)
{
    FILE* zf = NULL;
    ZipEnt* ents = NULL;
    uint64_t n = 0, i;
    const ZipEnt* hit = NULL;
    char msg[512];
    int rc = -1;

    if (!zip_path || !zip_path[0] || !entry || !entry[0] || !out) {
        pb_set_error("参数为空");
        return -1;
    }
    crc_init();
    if (zip_open_dir(zip_path, &zf, &ents, &n, msg, sizeof(msg)) != 0) {
        pb_set_error("%s", msg);
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (strcmp(ents[i].name, entry) == 0) {
            hit = &ents[i];
            break;
        }
    }
    if (!hit) {
        pb_set_error("包内没有条目：%s", entry);
        goto done;
    }
    if (ent_is_dir(hit)) {
        pb_set_error("条目是目录：%s", entry);
        goto done;
    }
    if (hit->flags & 0x0001u) {
        pb_set_error("不支持加密项：%s", entry);
        goto done;
    }
    if (hit->method != 0 && hit->method != 8) {
        pb_set_error("不支持的压缩方法 %u：%s", (unsigned)hit->method, entry);
        goto done;
    }
    if (hit->usize > PB_ZIP_MAX_ENTRY) {
        pb_set_error("条目过大：%s", entry);
        goto done;
    }
    buf_reset(out);
    buf_reserve(out, (int)hit->usize + 1);
    {
        uint64_t total = 0;
        uint32_t crc = 0;
        if (extract_data(zf, hit, sink_buf, out, &total, &crc, msg, sizeof(msg)) != 0) {
            buf_reset(out);
            pb_set_error("%s", msg);
            goto done;
        }
    }
    rc = 0;

done:
    free_ents(ents, n);
    if (zf) fclose(zf);
    return rc;
}
