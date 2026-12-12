/* ZIP 读取与解压，内置 inflate 实现 */
#ifndef PB_ZIP_H
#define PB_ZIP_H

#include "common.h"
#include "str.h"

#ifdef __cplusplus
extern "C" {
#endif

int zip_is_zip(const char* path);
/* 解压到目录，跳过路径穿越项。失败写入 err */
int zip_extract(const char* zip_path, const char* dest_dir, char* err, int errlen);
/* 读取包内单个文件到内存 */
int zip_read_file(const char* zip_path, const char* entry, Buf* out);

#ifdef __cplusplus
}
#endif

#endif
