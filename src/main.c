/* 程序入口，窗口与消息循环 */
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <imm.h>
#include <time.h>
#include "common.h"
#include "fs.h"
#include "theme.h"
#include "gfx.h"
#include "widget.h"
#include "app.h"
#include "net/http.h"

HWND g_hwnd = NULL;

static Gfx*  s_gfx;
static Ui*   s_ui;
static UiInput s_in;
static UiInput s_events;
static float s_scale = 1.0f;
static int   s_timer_interval;
static int   s_mouse_in;
static int   s_inited;
static float s_view_w = 1180.0f;
static float s_view_h = 780.0f;
static double s_start;

typedef BOOL (WINAPI* PfnSetDpiAwarenessContext)(void*);

static double now_seconds(void)
{
    LARGE_INTEGER f, c;
    if (s_start == 0) {
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&c);
        s_start = (double)c.QuadPart / (double)f.QuadPart;
        return 0.0;
    }
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart - s_start;
}

static void update_scale(HWND h)
{
    (void)h;
    s_scale = 1.0f;
}

static void apply_frame(HWND h)
{
    BOOL dark = th.dark ? TRUE : FALSE;
    int corner = 2;
    MARGINS m;
    HINSTANCE dwm = LoadLibraryW(L"dwmapi.dll");
    typedef HRESULT (WINAPI* PfnSet)(HWND, DWORD, LPCVOID, DWORD);
    PfnSet set = (PfnSet)(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    m.cxLeftWidth = 1;
    m.cxRightWidth = 1;
    m.cyTopHeight = 1;
    m.cyBottomHeight = 1;
    typedef HRESULT (WINAPI* PfnExt)(HWND, const MARGINS*);
    PfnExt ext = (PfnExt)(void*)GetProcAddress(dwm, "DwmExtendFrameIntoClientArea");
    if (ext) ext(h, &m);
    if (set) {
        set(h, 20, &dark, sizeof(dark));
        set(h, 19, &dark, sizeof(dark));
        set(h, 33, &corner, sizeof(corner));
    }
}

static int titlebar_height(void)
{
    return 46;
}

static int window_button_area(void)
{
    return 138;
}

static LRESULT hit_test(HWND h, LPARAM lp)
{
    POINT pt;
    RECT wr;
    int bw, x, y, ww, wh;
    int lx, ly, lw;
    pt.x = GET_X_LPARAM(lp);
    pt.y = GET_Y_LPARAM(lp);
    GetWindowRect(h, &wr);
    ww = wr.right - wr.left;
    wh = wr.bottom - wr.top;
    x = pt.x - wr.left;
    y = pt.y - wr.top;
    bw = (int)(7 * s_scale);
    if (bw < 5) bw = 5;
    if (!IsZoomed(h)) {
        if (y < bw) {
            if (x < bw) return HTTOPLEFT;
            if (x >= ww - bw) return HTTOPRIGHT;
            return HTTOP;
        }
        if (y >= wh - bw) {
            if (x < bw) return HTBOTTOMLEFT;
            if (x >= ww - bw) return HTBOTTOMRIGHT;
            return HTBOTTOM;
        }
        if (x < bw) return HTLEFT;
        if (x >= ww - bw) return HTRIGHT;
    }
    lx = (int)(x / s_scale);
    ly = (int)(y / s_scale);
    lw = (int)(ww / s_scale);
    if (ly >= 0 && ly < titlebar_height() && lx < lw - window_button_area()) {
        return HTCAPTION;
    }
    if (IsZoomed(h) && ly >= 0 && ly < titlebar_height()) {
        return HTCAPTION;
    }
    return HTCLIENT;
}

static void clipboard_paste(void)
{
    if (!OpenClipboard(g_hwnd)) return;
    {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (h) {
            const wchar_t* w = (const wchar_t*)GlobalLock(h);
            if (w) {
                char* u = w2u(w);
                if (u) {
                    strncpy(s_events.text_clip, u, PB_MAX_PATH - 1);
                    s_events.text_clip[PB_MAX_PATH - 1] = 0;
                    s_events.has_text_clip = 1;
                    free(u);
                }
                GlobalUnlock(h);
            }
        }
    }
    CloseClipboard();
}

static void clear_events(void)
{
    s_events.mouse_pressed = 0;
    s_events.mouse_released = 0;
    s_events.mouse_double = 0;
    s_events.wheel = 0;
    s_events.key_enter = 0;
    s_events.key_esc = 0;
    s_events.key_tab = 0;
    s_events.key_backspace = 0;
    s_events.key_delete = 0;
    s_events.key_left = 0;
    s_events.key_right = 0;
    s_events.key_up = 0;
    s_events.key_down = 0;
    s_events.key_home = 0;
    s_events.key_end = 0;
    s_events.key_char_n = 0;
    s_events.has_text_clip = 0;
}

static void render_impl(void)
{
    if (!s_gfx || !s_ui) return;
    s_in = s_events;
    {
        HDC dc = gfx_begin(s_gfx, th.bg);
        (void)dc;
    }
    ui_frame_begin(s_ui, &s_in, now_seconds());
    app_draw(s_ui);
    ui_frame_end(s_ui);
    gfx_end(s_gfx);
    clear_events();
}

static void render(void)
{
    render_impl();
}

void pb_view_size(float* w, float* h)
{
    if (w) *w = s_view_w;
    if (h) *h = s_view_h;
}

static void retune_timer(void)
{
    UINT want;
    if (!g_hwnd) return;
    want = (s_mouse_in || app.busy || app.toast_n > 0 || app.fade < 0.999f) ? 16u : 250u;
    if ((UINT)s_timer_interval != want) {
        KillTimer(g_hwnd, 1);
        SetTimer(g_hwnd, 1, want, NULL);
        s_timer_interval = (int)want;
    }
}

static void init_draw(void)
{
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    update_scale(g_hwnd);
    s_gfx = gfx_create(g_hwnd, rc.right > 0 ? rc.right : 100, rc.bottom > 0 ? rc.bottom : 100);
    s_ui = ui_create(s_gfx);
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        return 0;

    case WM_NCCALCSIZE:
        if (wp) {
            NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)lp;
            if (IsZoomed(h)) {
                HMONITOR mon = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi;
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(mon, &mi)) p->rgrc[0] = mi.rcWork;
                return 0;
            }
            return 0;
        }
        break;

    case WM_NCHITTEST:
        return hit_test(h, lp);

    case WM_GETMINMAXINFO:
        {
            MINMAXINFO* mm = (MINMAXINFO*)lp;
            mm->ptMinTrackSize.x = (LONG)(1000 * s_scale);
            mm->ptMinTrackSize.y = (LONG)(660 * s_scale);
        }
        return 0;

    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) {
            s_view_w = (float)LOWORD(lp) / s_scale;
            s_view_h = (float)HIWORD(lp) / s_scale;
            if (s_gfx) gfx_resize(s_gfx, LOWORD(lp), HIWORD(lp));
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;

    case WM_DPICHANGED:
        update_scale(h);
        {
            RECT cr;
            GetClientRect(h, &cr);
            s_view_w = (float)cr.right / s_scale;
            s_view_h = (float)cr.bottom / s_scale;
        }
        {
            RECT* r = (RECT*)lp;
            SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        {
            RECT rc;
            GetClientRect(h, &rc);
            if (s_gfx) gfx_resize(s_gfx, rc.right, rc.bottom);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            (void)dc;
            render();
            EndPaint(h, &ps);
        }
        return 0;

    case WM_TIMER:
        if (wp == 1) {
            app_tick();
            if (app.request_exit) {
                PostMessageW(h, WM_CLOSE, 0, 0);
                return 0;
            }
            InvalidateRect(h, NULL, FALSE);
            retune_timer();
        }
        return 0;

    case WM_MOUSEMOVE:
        if (!s_mouse_in) {
            TRACKMOUSEEVENT tme;
            s_mouse_in = 1;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = h;
            tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
        }
        s_events.mouse_x = (float)GET_X_LPARAM(lp) / s_scale;
        s_events.mouse_y = (float)GET_Y_LPARAM(lp) / s_scale;
        return 0;

    case WM_MOUSELEAVE:
        s_mouse_in = 0;
        s_events.mouse_x = -1000;
        s_events.mouse_y = -1000;
        return 0;

    case WM_LBUTTONDOWN:
        SetFocus(h);
        SetCapture(h);
        s_events.mouse_down = 1;
        s_events.mouse_pressed = 1;
        s_events.mouse_x = (float)GET_X_LPARAM(lp) / s_scale;
        s_events.mouse_y = (float)GET_Y_LPARAM(lp) / s_scale;
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_LBUTTONUP:
        s_events.mouse_down = 0;
        s_events.mouse_released = 1;
        s_events.mouse_x = (float)GET_X_LPARAM(lp) / s_scale;
        s_events.mouse_y = (float)GET_Y_LPARAM(lp) / s_scale;
        ReleaseCapture();
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_LBUTTONDBLCLK:
        s_events.mouse_double = 1;
        return 0;

    case WM_MOUSEWHEEL:
        s_events.wheel += (float)GET_WHEEL_DELTA_WPARAM(wp) / 120.0f;
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_KEYDOWN:
        s_events.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
        s_events.shift = (GetKeyState(VK_SHIFT) & 0x8000) ? 1 : 0;
        if (s_events.ctrl && (wp == 'V' || wp == 'v')) {
            clipboard_paste();
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        switch (wp) {
        case VK_RETURN: s_events.key_enter = 1; break;
        case VK_ESCAPE: s_events.key_esc = 1; break;
        case VK_TAB:    s_events.key_tab = 1; break;
        case VK_BACK:   s_events.key_backspace = 1; break;
        case VK_DELETE: s_events.key_delete = 1; break;
        case VK_LEFT:   s_events.key_left = 1; break;
        case VK_RIGHT:  s_events.key_right = 1; break;
        case VK_UP:     s_events.key_up = 1; break;
        case VK_DOWN:   s_events.key_down = 1; break;
        case VK_HOME:   s_events.key_home = 1; break;
        case VK_END:    s_events.key_end = 1; break;
        default: break;
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;

    case WM_CHAR:
        if (wp >= 32 && wp != 127) {
            if (s_events.key_char_n < 32) {
                s_events.key_char[s_events.key_char_n++] = (wchar_t)wp;
            }
        }
        return 0;

    case WM_DROPFILES:
        {
            HDROP d = (HDROP)wp;
            UINT n = DragQueryFileW(d, 0xFFFFFFFF, NULL, 0);
            UINT i;
            for (i = 0; i < n && i < 8; i++) {
                wchar_t path[MAX_PATH];
                if (DragQueryFileW(d, i, path, MAX_PATH)) {
                    char* u = w2u(path);
                    if (u) {
                        char msg[160];
                        if (app_add_server(u, msg, sizeof(msg))) {
                            app_toast(msg, 1);
                        } else if (msg[0]) {
                            app_toast(msg, 3);
                        }
                        free(u);
                    }
                }
            }
            DragFinish(d);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(NULL, IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_CLOSE:
        app_shutdown();
        DestroyWindow(h);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* 未处理异常兜底，写日志并提示，避免静默退出 */
static LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep)
{
    unsigned long code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
    pb_log("unhandled exception code=0x%08lX", code);
    MessageBoxW(NULL, L"PluginBox 遇到异常即将退出，日志位于 %APPDATA%\\PluginBox\\logs\\app.log",
                L"PluginBox", MB_OK | MB_ICONERROR);
    return EXCEPTION_EXECUTE_HANDLER;
}

static int pb_main(HINSTANCE hi, int show)
{
    WNDCLASSEXW wc;
    MSG msg;
    int w, h, sw, sh;
    setvbuf(stdout, NULL, _IONBF, 0);
    SetUnhandledExceptionFilter(crash_filter);
    s_events.mouse_x = -1000;
    s_events.mouse_y = -1000;
    s_events.mouse_down = 0;

    /* 不声明 DPI 感知，由系统统一缩放，保证各种缩放比例下布局一致 */
    OleInitialize(NULL);

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"PluginBoxWindow";
    if (!RegisterClassExW(&wc)) return 1;

    s_scale = 1.0f;
    w = (int)(1180 * s_scale);
    h = (int)(780 * s_scale);
    sw = GetSystemMetrics(SM_CXSCREEN);
    sh = GetSystemMetrics(SM_CYSCREEN);
    if (w > sw - 40) w = sw - 40;
    if (h > sh - 60) h = sh - 60;

    g_hwnd = CreateWindowExW(0, L"PluginBoxWindow", L"PluginBox",
                             WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
                             (sw - w) / 2, (sh - h) / 2, w, h,
                             NULL, NULL, hi, NULL);
    if (!g_hwnd) return 1;

    DragAcceptFiles(g_hwnd, TRUE);
    http_global_init();
    init_draw();
    s_view_w = (float)(w) / s_scale;
    s_view_h = (float)(h) / s_scale;
    {
        RECT cr;
        GetClientRect(g_hwnd, &cr);
        if (cr.right > 0) {
            s_view_w = (float)cr.right / s_scale;
            s_view_h = (float)cr.bottom / s_scale;
        }
    }
    app_init();
    apply_frame(g_hwnd);
    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);
    s_timer_interval = 16;
    SetTimer(g_hwnd, 1, 16, NULL);
    s_inited = 1;

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (s_ui) ui_destroy(s_ui);
    if (s_gfx) gfx_destroy(s_gfx);
    http_global_shutdown();
    (void)s_inited;
    OleUninitialize();
    return 0;
}

/* 入口：异常由 crash_filter 兜底 */
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)prev;
    (void)cmd;
    return pb_main(hi, show);
}
