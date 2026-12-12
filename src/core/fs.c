/* 文件系统实现 */
#include "fs.h"
#include <windows.h>
#include <shlobj.h>
#include <commdlg.h>
#include <shellapi.h>
#include <wchar.h>

/* 缓存的应用目录，UTF-8 */
static char  g_dir[PB_MAX_PATH];
static char  g_cache[PB_MAX_PATH];
static char  g_logs[PB_MAX_PATH];
static int   g_ready;

wchar_t* u2w(const char* s)
{
    int n;
    wchar_t* w;
    if (!s) return NULL;
    n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    w = (wchar_t*)xmalloc((size_t)n * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

void wfree(void* p)
{
    free(p);
}

char* w2u(const wchar_t* s)
{
    int n;
    char* o;
    if (!s) return NULL;
    n = WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    o = (char*)xmalloc((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, s, -1, o, n, NULL, NULL);
    return o;
}

static int mkdir_w(const wchar_t* path)
{
    wchar_t tmp[PB_MAX_PATH];
    int i, len;
    if (!path || !path[0]) return 0;
    len = (int)wcslen(path);
    if (len >= PB_MAX_PATH) return 0;
    wcscpy(tmp, path);
    for (i = 3; i < len; i++) {
        if (tmp[i] == L'\\' || tmp[i] == L'/') {
            wchar_t c = tmp[i];
            tmp[i] = 0;
            CreateDirectoryW(tmp, NULL);
            tmp[i] = c;
        }
    }
    if (CreateDirectoryW(tmp, NULL)) return 1;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

static void compute_dirs(void)
{
    wchar_t base[PB_MAX_PATH];
    wchar_t full[PB_MAX_PATH];
    wchar_t c[PB_MAX_PATH];
    wchar_t l[PB_MAX_PATH];
    DWORD n;
    char* u;
    if (g_ready) return;
    base[0] = 0;
    n = GetEnvironmentVariableW(L"APPDATA", base, PB_MAX_PATH);
    if (n == 0 || n >= PB_MAX_PATH) {
        GetCurrentDirectoryW(PB_MAX_PATH, base);
    }
    _snwprintf(full, PB_MAX_PATH, L"%s\\%s", base, L"PluginBox");
    full[PB_MAX_PATH - 1] = 0;
    mkdir_w(full);
    u = w2u(full);
    if (u) { strncpy(g_dir, u, PB_MAX_PATH - 1); free(u); }
    g_dir[PB_MAX_PATH - 1] = 0;
    _snwprintf(c, PB_MAX_PATH, L"%s\\cache", full);
    _snwprintf(l, PB_MAX_PATH, L"%s\\logs", full);
    c[PB_MAX_PATH - 1] = 0;
    l[PB_MAX_PATH - 1] = 0;
    mkdir_w(c);
    mkdir_w(l);
    u = w2u(c);
    if (u) { strncpy(g_cache, u, PB_MAX_PATH - 1); free(u); }
    u = w2u(l);
    if (u) { strncpy(g_logs, u, PB_MAX_PATH - 1); free(u); }
    g_ready = 1;
}

const char* fs_app_dir(void)
{
    compute_dirs();
    return g_dir;
}

const char* fs_cache_dir(void)
{
    compute_dirs();
    return g_cache;
}

const char* fs_log_dir(void)
{
    compute_dirs();
    return g_logs;
}

int fs_exists(const char* path)
{
    wchar_t* w;
    DWORD a;
    if (!path || !path[0]) return 0;
    w = u2w(path);
    if (!w) return 0;
    a = GetFileAttributesW(w);
    wfree(w);
    return a != INVALID_FILE_ATTRIBUTES;
}

int fs_is_dir(const char* path)
{
    wchar_t* w;
    DWORD a;
    if (!path || !path[0]) return 0;
    w = u2w(path);
    if (!w) return 0;
    a = GetFileAttributesW(w);
    wfree(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

int fs_mkdirs(const char* path)
{
    wchar_t* w;
    int r;
    if (!path || !path[0]) return 0;
    w = u2w(path);
    if (!w) return 0;
    r = mkdir_w(w);
    wfree(w);
    return r;
}

int fs_remove_file(const char* path)
{
    wchar_t* w;
    int ok;
    if (!path) return 0;
    w = u2w(path);
    if (!w) return 0;
    ok = DeleteFileW(w) != 0;
    wfree(w);
    return ok;
}

static int remove_recursive(const wchar_t* dir)
{
    wchar_t pat[PB_MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    _snwprintf(pat, PB_MAX_PATH, L"%s\\*", dir);
    pat[PB_MAX_PATH - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            wchar_t sub[PB_MAX_PATH];
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            _snwprintf(sub, PB_MAX_PATH, L"%s\\%s", dir, fd.cFileName);
            sub[PB_MAX_PATH - 1] = 0;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                remove_recursive(sub);
                RemoveDirectoryW(sub);
            } else {
                SetFileAttributesW(sub, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(sub);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return RemoveDirectoryW(dir) != 0;
}

int fs_remove_dir(const char* path)
{
    wchar_t* w;
    int ok;
    if (!path) return 0;
    w = u2w(path);
    if (!w) return 0;
    ok = remove_recursive(w);
    wfree(w);
    return ok;
}

long long fs_size(const char* path)
{
    wchar_t* w;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    long long r = -1;
    if (!path) return -1;
    w = u2w(path);
    if (!w) return -1;
    if (GetFileAttributesExW(w, GetFileExInfoStandard, &fa)) {
        r = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    }
    wfree(w);
    return r;
}

int fs_read_all(const char* path, Buf* out)
{
    HANDLE h;
    wchar_t* w;
    char tmp[65536];
    DWORD got = 0;
    int ok = 1;
    if (!path || !out) return 0;
    w = u2w(path);
    if (!w) return 0;
    h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    wfree(w);
    if (h == INVALID_HANDLE_VALUE) return 0;
    buf_reset(out);
    for (;;) {
        if (!ReadFile(h, tmp, sizeof(tmp), &got, NULL)) { ok = 0; break; }
        if (got == 0) break;
        buf_add(out, tmp, (int)got);
    }
    CloseHandle(h);
    return ok;
}

static int write_mode(const char* path, const void* data, int len, int append)
{
    HANDLE h;
    wchar_t* w;
    DWORD put = 0;
    int ok = 1;
    if (!path) return 0;
    w = u2w(path);
    if (!w) return 0;
    h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                    append ? OPEN_ALWAYS : CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    wfree(w);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (append) SetFilePointer(h, 0, NULL, FILE_END);
    if (len > 0 && data) {
        if (!WriteFile(h, data, (DWORD)len, &put, NULL) || (int)put != len) ok = 0;
    }
    CloseHandle(h);
    return ok;
}

int fs_write_all(const char* path, const void* data, int len)
{
    return write_mode(path, data, len, 0);
}

int fs_append_all(const char* path, const void* data, int len)
{
    return write_mode(path, data, len, 1);
}

int fs_copy_file(const char* from, const char* to)
{
    wchar_t* a;
    wchar_t* b;
    int ok;
    if (!from || !to) return 0;
    a = u2w(from);
    b = u2w(to);
    if (!a || !b) { wfree(a); wfree(b); return 0; }
    ok = CopyFileW(a, b, FALSE) != 0;
    wfree(a);
    wfree(b);
    return ok;
}

int fs_move_file(const char* from, const char* to)
{
    wchar_t* a;
    wchar_t* b;
    int ok;
    if (!from || !to) return 0;
    a = u2w(from);
    b = u2w(to);
    if (!a || !b) { wfree(a); wfree(b); return 0; }
    ok = MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
    wfree(a);
    wfree(b);
    return ok;
}

int fs_rename_path(const char* from, const char* to)
{
    wchar_t* a;
    wchar_t* b;
    int ok;
    if (!from || !to) return 0;
    a = u2w(from);
    b = u2w(to);
    if (!a || !b) { wfree(a); wfree(b); return 0; }
    ok = MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) ok = MoveFileW(a, b) != 0;
    wfree(a);
    wfree(b);
    return ok;
}

int fs_list_dir(const char* dir, const char* ext, VecStr* out)
{
    wchar_t* dw;
    wchar_t pat[PB_MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int count = 0;
    if (!dir || !out) return 0;
    dw = u2w(dir);
    if (!dw) return 0;
    _snwprintf(pat, PB_MAX_PATH, L"%s\\*", dw);
    pat[PB_MAX_PATH - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            char* u;
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            u = w2u(fd.cFileName);
            if (!u) continue;
            if (ext && ext[0]) {
                if (!str_ends_iext(u, ext)) { free(u); continue; }
            }
            vecstr_push(out, u);
            count++;
            free(u);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    wfree(dw);
    return count;
}

int fs_pick_folder(void* hwnd, char* out, int out_cap, const char* title)
{
    BROWSEINFOW bi;
    LPITEMIDLIST pidl;
    wchar_t* tw;
    int ok = 0;
    if (!out || out_cap <= 0) return 0;
    memset(&bi, 0, sizeof(bi));
    tw = u2w(title ? title : "选择文件夹");
    bi.hwndOwner = (HWND)hwnd;
    bi.lpszTitle = tw;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_USENEWUI;
    pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t path[PB_MAX_PATH];
        if (SHGetPathFromIDListW(pidl, path)) {
            char* u = w2u(path);
            if (u) {
                strncpy(out, u, (size_t)out_cap - 1);
                out[out_cap - 1] = 0;
                free(u);
                ok = 1;
            }
        }
        CoTaskMemFree(pidl);
    }
    wfree(tw);
    return ok;
}

int fs_pick_file(void* hwnd, char* out, int out_cap, const char* title, const char* filter)
{
    OPENFILENAMEW ofn;
    wchar_t file[PB_MAX_PATH];
    wchar_t* tw;
    wchar_t* fw;
    int ok;
    if (!out || out_cap <= 0) return 0;
    file[0] = 0;
    tw = u2w(title ? title : "选择文件");
    fw = u2w(filter && filter[0] ? filter : "JSON 文件\0*.json\0所有文件\0*.*\0");
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = (HWND)hwnd;
    ofn.lpstrFile = file;
    ofn.nMaxFile = PB_MAX_PATH;
    ofn.lpstrTitle = tw;
    ofn.lpstrFilter = fw;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ok = GetOpenFileNameW(&ofn) ? 1 : 0;
    if (ok) {
        char* u = w2u(file);
        if (u) {
            strncpy(out, u, (size_t)out_cap - 1);
            out[out_cap - 1] = 0;
            free(u);
        } else ok = 0;
    }
    wfree(tw);
    wfree(fw);
    return ok;
}

int fs_open_folder(const char* path)
{
    wchar_t* w;
    HINSTANCE r;
    if (!path) return 0;
    w = u2w(path);
    if (!w) return 0;
    r = ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL);
    wfree(w);
    return ((INT_PTR)r > 32);
}

void path_normalize(char* path)
{
    char* p;
    int n;
    if (!path) return;
    for (p = path; *p; p++) if (*p == '/') *p = '\\';
    n = (int)strlen(path);
    while (n > 3 && path[n - 1] == '\\') path[--n] = 0;
    if (n == 3 && path[1] == ':' && path[2] == '\\') path[3] = 0;
}

void path_join(char* out, int cap, const char* a, const char* b)
{
    int n;
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (!b || !b[0]) {
        if (a) { strncpy(out, a, (size_t)cap - 1); out[cap - 1] = 0; }
        return;
    }
    if (!a || !a[0]) {
        strncpy(out, b, (size_t)cap - 1);
        out[cap - 1] = 0;
        return;
    }
    if ((b[0] == '\\' || b[0] == '/') || (b[1] == ':' && (b[2] == '\\' || b[2] == '/'))) {
        strncpy(out, b, (size_t)cap - 1);
        out[cap - 1] = 0;
        return;
    }
    snprintf(out, (size_t)cap, "%s\\%s", a, b);
    n = (int)strlen(out);
    if (n >= cap) out[cap - 1] = 0;
    path_normalize(out);
}
