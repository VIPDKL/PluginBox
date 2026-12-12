/* HTTP 客户端，基于 WinHTTP */
#ifndef PB_HTTP_H
#define PB_HTTP_H

#include "common.h"
#include "str.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HttpResp {
    int       code;
    Buf       body;
    char*     final_url;
    long long size;
} HttpResp;

void http_global_init(void);
void http_global_shutdown(void);
void http_resp_init(HttpResp* r);
void http_resp_free(HttpResp* r);

/* 同步 GET，成功返回 0。失败写入 err */
int http_get(const char* url, const char* headers, HttpResp* out, char* err, int errlen);

/* 同步下载到文件。cancel 可为空。返回 0 成功 */
int http_download(const char* url, const char* dest, int* cancel_flag,
                  void (*progress)(void* ud, long long got, long long total), void* ud,
                  char* err, int errlen);

/* URL 编码辅助 */
void url_encode(const char* in, Buf* out);
const char* http_user_agent(void);

#ifdef __cplusplus
}
#endif

#endif
