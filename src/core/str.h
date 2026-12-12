/* 动态字节缓冲与字符串工具 */
#ifndef PB_STR_H
#define PB_STR_H

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char* s;
    int   len;
    int   cap;
} Buf;

void  buf_init(Buf* b);
void  buf_free(Buf* b);
void  buf_reset(Buf* b);
void  buf_reserve(Buf* b, int need);
void  buf_add(Buf* b, const void* data, int n);
void  buf_adds(Buf* b, const char* s);
void  buf_addc(Buf* b, char c);
void  buf_printf(Buf* b, const char* fmt, ...);
/* 取 C 字符串，内部保证结尾有 0 */
const char* buf_cstr(Buf* b);

char* str_fmt(const char* fmt, ...);
int   str_ieq(const char* a, const char* b);
int   str_starts(const char* s, const char* prefix);
int   str_istarts(const char* s, const char* prefix);
int   str_ends_iext(const char* s, const char* ext);
void  str_trim(char* s);
/* 取扩展名（不含点），无扩展名返回空串 */
const char* str_ext(const char* path);
/* 取文件名部分 */
const char* str_basename(const char* path);
/* 处理中文摘要截断，按 UTF-8 字符边界 */
void  str_truncate_utf8(char* s, int max_bytes);
/* 由字符串生成稳定的 32 位哈希 */
uint32_t str_hash(const char* s);
/* 大小写无关的包含判断 */
int  str_icontains(const char* hay, const char* needle);

#ifdef __cplusplus
}
#endif

#endif
