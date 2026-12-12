/* 文件系统与路径 */
#ifndef PB_FS_H
#define PB_FS_H

#include "common.h"
#include "str.h"

#ifdef __cplusplus
extern "C" {
#endif

int  fs_exists(const char* path);
int  fs_is_dir(const char* path);
int  fs_mkdirs(const char* path);
int  fs_remove_file(const char* path);
int  fs_remove_dir(const char* path);
long long fs_size(const char* path);
int  fs_read_all(const char* path, Buf* out);
int  fs_write_all(const char* path, const void* data, int len);
int  fs_append_all(const char* path, const void* data, int len);
int  fs_copy_file(const char* from, const char* to);
int  fs_move_file(const char* from, const char* to);
int  fs_rename_path(const char* from, const char* to);

/* 列目录。ext 为 NULL 或空串表示全部，否则按扩展名过滤（不含点） */
int  fs_list_dir(const char* dir, const char* ext, VecStr* out);

/* 配置目录 %APPDATA%\PluginBox，首次调用时创建 */
const char* fs_app_dir(void);
const char* fs_cache_dir(void);
const char* fs_log_dir(void);

/* UTF-8 转 UTF-16，返回 malloc 缓冲，用完 wfree */
wchar_t* u2w(const char* s);
void     wfree(void* p);
/* UTF-16 转 UTF-8 */
char* w2u(const wchar_t* s);
/* 目录选择对话框，取消返回 0，成功写入 UTF-8 路径 */
int  fs_pick_folder(void* hwnd, char* out, int out_cap, const char* title);
int  fs_pick_file(void* hwnd, char* out, int out_cap, const char* title, const char* filter);
int  fs_open_folder(const char* path);

/* 路径拼接与规范化（处理 / 与 \） */
void path_join(char* out, int cap, const char* a, const char* b);
void path_normalize(char* path);

#ifdef __cplusplus
}
#endif

#endif
