/* PluginBox 公共定义 */
#ifndef PB_COMMON_H
#define PB_COMMON_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PB_APP_NAME "PluginBox"
#define PB_APP_CN   "插件盒子"
#define PB_VERSION  "1.0.4"
#define PB_AUTHOR   "VIPDKL"
#define PB_COPYRIGHT "Copyright (c) 2026 VIPDKL"
#define PB_REPO_URL  "https://github.com/VIPDKL/PluginBox"

#define PB_MAX_PATH 1024

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifdef __cplusplus
extern "C" {
#endif

void* xmalloc(size_t n);
void* xcalloc(size_t n, size_t size);
void* xrealloc(void* p, size_t n);
char* xstrdup(const char* s);
char* xstrndup(const char* s, size_t n);

/* 字符串数组，用于目录列举与标签 */
typedef struct {
    char** v;
    int n;
    int cap;
} VecStr;

void vecstr_init(VecStr* a);
void vecstr_free(VecStr* a);
void vecstr_push(VecStr* a, const char* s);
int  vecstr_find(const VecStr* a, const char* s);

/* 日志与错误 */
void pb_log(const char* fmt, ...);
void pb_logv(const char* fmt, va_list ap);
void pb_set_error(const char* fmt, ...);
const char* pb_last_error(void);

#ifdef __cplusplus
}
#endif

#endif
