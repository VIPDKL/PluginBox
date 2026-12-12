/* 版本号比较 */
#ifndef PB_VER_H
#define PB_VER_H

#ifdef __cplusplus
extern "C" {
#endif

/* 返回 -1 / 0 / 1。忽略前缀 v，支持 1.2.3、1.2.3-beta、1.2.3+build */
int ver_cmp(const char* a, const char* b);

/* 判断 a 是否比 b 新 */
int ver_newer(const char* a, const char* b);

#ifdef __cplusplus
}
#endif

#endif
