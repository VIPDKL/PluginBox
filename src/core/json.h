/* 轻量 JSON 解析与输出 */
#ifndef PB_JSON_H
#define PB_JSON_H

#include "common.h"
#include "str.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    JNULL = 0,
    JBOOL,
    JNUM,
    JSTR,
    JARR,
    JOBJ
} JType;

typedef struct JVal JVal;

struct JVal {
    JType t;
    union {
        int    b;
        double n;
        struct { char* s; int len; } str;
        struct { JVal** v; int n, cap; } arr;
        struct { char** k; JVal** v; int n, cap; } obj;
    } u;
};

/* 解析 UTF-8 JSON 文本，失败返回 NULL 并写入错误说明 */
JVal* json_parse(const char* text, int len, char* err, int errlen);
void  json_free(JVal* v);

JVal*       json_get(const JVal* o, const char* key);
JVal*       json_at(const JVal* v, int i);
int         json_len(const JVal* v);
const char* json_str(const JVal* v, const char* def);
double      json_num(const JVal* v, double def);
int         json_int(const JVal* v, int def);
long long   json_ll(const JVal* v, long long def);
int         json_bool(const JVal* v, int def);

/* 向 Buf 追加转义后的 JSON 字符串（含两侧引号） */
void json_escape(const char* s, int len, Buf* out);

#ifdef __cplusplus
}
#endif

#endif
