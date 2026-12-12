/* 即时模式控件层实现：所有绘制走 gfx.h，颜色取全局主题 th */
#include "common.h"     /* 先展开 WIN32_LEAN_AND_MEAN / NOMINMAX */
#include <windows.h>
#include <math.h>

#include "gfx.h"
#include "theme.h"
#include "str.h"
#include "widget.h"

/* 系统光标资源号：显式走 W 版宏，避免未定义 UNICODE 时拿到 char* */
#define UI_CUR_ARROW  32512
#define UI_CUR_IBEAM  32513
#define UI_CUR_SIZEWE 32644
#define UI_CUR_HAND   32649

#define UI_MAX_STATE  512
#define UI_MAX_ANIM   512
#define UI_ANIM_EPS   0.002f
#define UI_CARET_HALF 0.53        /* 光标亮/暗各 530ms */
#define UI_DROP_ITEM  28.f
#define UI_DROP_PAD   4.f
#define UI_DROP_MAX   8

/* 每 key 的状态槽，key 存字符串副本，哈希冲突时按字符串比较 */
typedef struct {
    uint32_t hash;
    char*    key;
    int      frame;      /* 最近使用帧号，用于淘汰 */
    int      hover;      /* 本帧是否 hover */
    int      flag;       /* 控件私有标记 */
    float    val;        /* 控件私有数值 */
} UiState;

typedef struct {
    uint32_t hash;
    char*    key;
    int      frame;
    int      init;
    float    val;
} UiAnim;

/* 单例文本编辑状态：同时只有一个输入框在编辑 */
typedef struct {
    uint32_t hash;
    char*    key;
    int      editing;
    int      cursor;     /* 字节偏移 */
    int      anchor;     /* 选择起点字节偏移 */
    float    scroll;     /* 横向滚动像素 */
    double   blink;      /* 光标闪烁计时起点 */
} UiEdit;

/* 下拉弹出：绘制延后到 ui_frame_end，避免被后续控件覆盖 */
typedef struct {
    int      valid;
    uint32_t hash;
    char*    key;
    Rect     field;
    Rect     list;       /* 上一帧实际绘制区域，用于点击判定 */
    const char* const* items;
    int      count;
    int*     sel;
    float    scroll;
    int      frame;      /* 本帧是否被控件刷新 */
} UiDrop;

struct Ui {
    Gfx*     g;
    UiInput  in;         /* 当前帧输入 */
    UiInput  prev;       /* 上一帧输入 */
    double   now;
    float    dt;
    int      frame_no;

    uint32_t hover_key;
    uint32_t active_key;
    int      blocked;    /* 模态遮挡：此后的控件不响应输入前为 1 */

    UiState  state[UI_MAX_STATE];
    int      nstate;
    UiAnim   anim[UI_MAX_ANIM];
    int      nanim;

    UiEdit   edit;
    UiDrop   drop;
    int      modal_depth;
    int      modal_seen;   /* 上一帧调用过 ui_begin_modal */
    int      wheel_used;   /* 本帧滚轮已被某个控件消费 */

    char     tip[PB_MAX_PATH];
    int      tip_on;
    float    tip_x, tip_y;

    Rect     last;
    int      cursor_req;
    int      cursor_last;
};

/* 基础工具 */

static float fs_unit(void)
{
    float s = th.font_scale;
    if (s < 0.6f || s > 3.0f) s = 1.0f;
    return s;
}

static const char* ui_key(const char* s)
{
    return s ? s : "";
}

static uint32_t ui_hash(const char* s)
{
    return str_hash(ui_key(s));
}

static int clampi(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int col_ch(uint32_t c, int sh)
{
    return (int)((c >> sh) & 0xFFu);
}

static uint32_t col_alpha(uint32_t c, float a)
{
    int v = (int)(clampf(a, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (c & 0x00FFFFFFu) | ((uint32_t)v << 24);
}

static uint32_t col_amul(uint32_t c, float k)
{
    int a = (int)((float)col_ch(c, 24) * k + 0.5f);
    return (c & 0x00FFFFFFu) | ((uint32_t)clampi(a, 0, 255) << 24);
}

static uint32_t col_mix(uint32_t a, uint32_t b, float t)
{
    int ca[4], cb[4], co[4];
    int i;
    t = clampf(t, 0.0f, 1.0f);
    ca[0] = col_ch(a, 24); ca[1] = col_ch(a, 16); ca[2] = col_ch(a, 8); ca[3] = col_ch(a, 0);
    cb[0] = col_ch(b, 24); cb[1] = col_ch(b, 16); cb[2] = col_ch(b, 8); cb[3] = col_ch(b, 0);
    for (i = 0; i < 4; i++) co[i] = clampi((int)((float)ca[i] + ((float)cb[i] - (float)ca[i]) * t + 0.5f), 0, 255);
    return ((uint32_t)co[0] << 24) | ((uint32_t)co[1] << 16) | ((uint32_t)co[2] << 8) | (uint32_t)co[3];
}

/* 动画表使用的短键：标签 + 8 位哈希，避免长键截断 */
static void ui_akey(char* out, char tag, uint32_t h)
{
    static const char hex[] = "0123456789abcdef";
    int i;
    out[0] = tag;
    for (i = 0; i < 8; i++) out[1 + i] = hex[(h >> (28 - i * 4)) & 0xFu];
    out[9] = 0;
}

/* 状态表 */

static UiState* ui_state_find(Ui* u, const char* key)
{
    const char* k = ui_key(key);
    uint32_t h = ui_hash(k);
    int i;
    for (i = 0; i < u->nstate; i++) {
        if (u->state[i].hash == h && strcmp(u->state[i].key, k) == 0) return &u->state[i];
    }
    return NULL;
}

static UiState* ui_state(Ui* u, const char* key)
{
    const char* k = ui_key(key);
    uint32_t h = ui_hash(k);
    UiState* s = ui_state_find(u, k);
    if (s) {
        s->frame = u->frame_no;
        return s;
    }
    if (u->nstate < UI_MAX_STATE) {
        s = &u->state[u->nstate++];
    } else {
        int i, old = 0;
        for (i = 1; i < UI_MAX_STATE; i++) {
            if (u->state[i].frame < u->state[old].frame) old = i;
        }
        s = &u->state[old];
        free(s->key);
    }
    memset(s, 0, sizeof(*s));
    s->hash = h;
    s->key = xstrdup(k);
    s->frame = u->frame_no;
    return s;
}

static float ui_anim_impl(Ui* u, const char* key, float target, float speed)
{
    const char* k = ui_key(key);
    uint32_t h = ui_hash(k);
    UiAnim* a = NULL;
    int i;
    for (i = 0; i < u->nanim; i++) {
        if (u->anim[i].hash == h && strcmp(u->anim[i].key, k) == 0) {
            a = &u->anim[i];
            break;
        }
    }
    if (!a) {
        if (u->nanim < UI_MAX_ANIM) {
            a = &u->anim[u->nanim++];
        } else {
            int old = 0;
            for (i = 1; i < UI_MAX_ANIM; i++) {
                if (u->anim[i].frame < u->anim[old].frame) old = i;
            }
            a = &u->anim[old];
            free(a->key);
        }
        memset(a, 0, sizeof(*a));
        a->hash = h;
        a->key = xstrdup(k);
        a->init = 0;
    }
    a->frame = u->frame_no;
    if (!a->init) {
        a->init = 1;
        a->val = target;
        return a->val;
    }
    {
        float f = speed * u->dt;
        if (f < 0.0f) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
        a->val += (target - a->val) * f;
        if (fabsf(target - a->val) < UI_ANIM_EPS) a->val = target;
    }
    return a->val;
}

/* 命中与交互 */

static int ui_can(Ui* u)
{
    return u->blocked ? 0 : 1;
}

static int ui_mouse_in(Rect r, Ui* u)
{
    return rect_hit(r, u->in.mouse_x, u->in.mouse_y);
}

/* 只取 hover，不参与点击 */
static int ui_hover_only(Ui* u, const char* key, Rect r)
{
    UiState* s;
    if (!ui_can(u) || !ui_mouse_in(r, u)) return 0;
    s = ui_state(u, key);
    if (s) s->hover = 1;
    u->hover_key = ui_hash(key);
    return 1;
}

/*
 * 统一交互：按住的控件独占输入；按下在别处会清掉 active。
 * hov 指针在控件内，held 表示本帧处于按下态，clicked 表示按下与抬起都在控件内。
 */
static void ui_probe(Ui* u, const char* key, Rect r, int* hov, int* held, int* clicked)
{
    uint32_t h = ui_hash(key);
    int on;

    *hov = 0;
    *held = 0;
    *clicked = 0;
    if (!ui_can(u)) return;

    on = ui_mouse_in(r, u);
    if (u->active_key != 0 && u->active_key != h) {
        /* 其它控件被按住时，在其外按下即清除 */
        if (on && u->in.mouse_pressed) u->active_key = 0;
        return;
    }
    if (on) {
        UiState* s = ui_state(u, key);
        if (s) s->hover = 1;
        u->hover_key = h;
        *hov = 1;
        if (u->in.mouse_pressed) u->active_key = h;
    }
    if (u->active_key == h) {
        *held = 1;
        if (u->in.mouse_released) {
            if (on) *clicked = 1;
            u->active_key = 0;
        }
    }
}

/* 按钮底衬，返回文字/图标颜色 */
static uint32_t ui_btn_frame(Ui* u, const char* key, Rect r, int hov, int held, int style, Rect* body)
{
    Gfx* g = u->g;
    int base = style & 7;
    int disabled = (style & BTN_DISABLED) != 0;
    uint32_t tc = th.text;
    uint32_t bg;
    char ak[16];
    float t;
    Rect d = r;

    ui_akey(ak, 'b', ui_hash(key));
    t = ui_anim_impl(u, ak, (hov && !disabled) ? 1.0f : 0.0f, 12.0f);
    if (held && !disabled) d = rect_shift(r, 0.0f, 1.0f);
    if (body) *body = d;

    if (disabled) {
        gfx_fill(g, d, col_amul(th.card, 0.5f), th.radius_btn);
        gfx_stroke(g, d, col_amul(th.border, 0.6f), th.radius_btn, 1.0f);
        return col_amul(th.text, 0.4f);
    }

    switch (base) {
    case BTN_PRIMARY:
        if (th.shadow_blur > 0.0f) {
            gfx_shadow(g, d, th.radius_btn, th.shadow_blur * 0.7f, col_amul(th.shadow, 0.7f));
        }
        bg = col_mix(th.accent, th.accent_hover, t);
        if (held) bg = col_mix(bg, 0xFF000000u, 0.12f);
        gfx_fill(g, d, bg, th.radius_btn);
        tc = th.accent_text;
        break;

    case BTN_GHOST:
        if (t > 0.001f) gfx_fill(g, d, col_alpha(th.accent, 0.08f * t), th.radius_btn);
        tc = col_mix(th.text, th.accent, t * 0.9f);
        break;

    case BTN_DANGER:
        if (t > 0.001f) gfx_fill(g, d, col_alpha(th.danger, 0.08f * t), th.radius_btn);
        gfx_stroke(g, d, th.danger, th.radius_btn, 1.0f);
        tc = th.danger;
        break;

    case BTN_SOFT:
        bg = th.accent_soft;
        gfx_fill(g, d, bg, th.radius_btn);
        if (t > 0.001f) gfx_fill(g, d, col_alpha(th.accent, 0.10f * t), th.radius_btn);
        tc = th.accent;
        break;

    default:
        bg = col_mix(th.card, th.card_hover, t);
        if (held) bg = col_mix(bg, 0xFF000000u, 0.10f);
        gfx_fill(g, d, bg, th.radius_btn);
        gfx_stroke(g, d, th.border, th.radius_btn, 1.0f);
        tc = th.text;
        break;
    }
    return tc;
}

/* UTF-8 工具 */

static int u8_seq(unsigned char c)
{
    if (c < 0x80u) return 1;
    if ((c & 0xE0u) == 0xC0u) return 2;
    if ((c & 0xF0u) == 0xE0u) return 3;
    if ((c & 0xF8u) == 0xF0u) return 4;
    return 1;
}

static uint32_t u8_decode(const char* s, int n, int* used)
{
    const unsigned char* p = (const unsigned char*)s;
    uint32_t cp;
    int len, i;

    *used = 0;
    if (n <= 0) return 0;
    len = u8_seq(p[0]);
    if (len > n) len = 1;
    for (i = 1; i < len; i++) {
        if ((p[i] & 0xC0u) != 0x80u) {
            len = 1;
            break;
        }
    }
    switch (len) {
    case 2:
        cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu);
        break;
    case 3:
        cp = ((uint32_t)(p[0] & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) | (uint32_t)(p[2] & 0x3Fu);
        break;
    case 4:
        cp = ((uint32_t)(p[0] & 0x07u) << 18) | ((uint32_t)(p[1] & 0x3Fu) << 12)
           | ((uint32_t)(p[2] & 0x3Fu) << 6) | (uint32_t)(p[3] & 0x3Fu);
        break;
    default:
        cp = (uint32_t)p[0];
        break;
    }
    *used = len;
    return cp;
}

static int u8_put(uint32_t cp, char* out)
{
    if (cp < 0x80u) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = (char)(0xF0u | (cp >> 18));
        out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = (char)(0x80u | (cp & 0x3Fu));
        return 4;
    }
    return 0;
}

static int u8_prev(const char* s, int pos)
{
    int i;
    if (pos <= 0) return 0;
    i = pos - 1;
    while (i > 0 && ((unsigned char)s[i] & 0xC0u) == 0x80u) i--;
    return i;
}

static int u8_next(const char* s, int len, int pos)
{
    int i;
    if (pos >= len) return len;
    i = pos + 1;
    while (i < len && ((unsigned char)s[i] & 0xC0u) == 0x80u) i++;
    return i;
}

/* 字符宽度估算：ASCII 半角，CJK/全角/emoji 全角 */
static float ui_char_w(uint32_t cp, float size)
{
    if (cp < 0x20u) return 0.0f;
    if (cp < 0x7Fu) return size * (cp == (uint32_t)' ' ? 0.32f : 0.56f);
    if (cp < 0xA0u) return size * 0.5f;
    if (cp >= 0x1100u && (cp <= 0x115Fu
        || (cp >= 0x2E80u && cp <= 0xA4CFu)
        || (cp >= 0xAC00u && cp <= 0xD7A3u)
        || (cp >= 0xF900u && cp <= 0xFAFFu)
        || (cp >= 0xFE30u && cp <= 0xFE6Fu)
        || (cp >= 0xFF00u && cp <= 0xFF60u)
        || (cp >= 0xFFE0u && cp <= 0xFFE6u)
        || (cp >= 0x1F300u && cp <= 0x1FAFFu))) {
        return size;
    }
    return size * 0.62f;
}

static float ui_str_w(const char* s, int n, float size)
{
    float w = 0.0f;
    int i = 0;
    if (!s) return 0.0f;
    while (i < n) {
        int used = 0;
        uint32_t cp = u8_decode(s + i, n - i, &used);
        if (used <= 0) break;
        w += ui_char_w(cp, size);
        i += used;
    }
    return w;
}

/* 文本缓冲编辑 */

static int sf_insert(char* buf, int cap, int* cur, const char* ins, int n)
{
    int len = (int)strlen(buf);
    if (!ins || n <= 0 || cap <= 1) return 0;
    if (len + n + 1 > cap) {
        n = cap - 1 - len;
        if (n <= 0) return 0;
        /* 截断时退到 UTF-8 字符边界 */
        while (n > 0 && ((unsigned char)ins[n] & 0xC0u) == 0x80u) n--;
        if (n <= 0) return 0;
    }
    if (*cur < 0) *cur = 0;
    if (*cur > len) *cur = len;
    memmove(buf + *cur + n, buf + *cur, (size_t)(len - *cur) + 1u);
    memcpy(buf + *cur, ins, (size_t)n);
    *cur += n;
    return 1;
}

static void sf_erase(char* buf, int from, int to)
{
    int len = (int)strlen(buf);
    if (from < 0) from = 0;
    if (to > len) to = len;
    if (to <= from) return;
    memmove(buf + from, buf + to, (size_t)(len - to) + 1u);
}

/* 由点击横坐标估算最近字符边界 */
static int ui_pos_from_x(const char* s, int len, float x0, float mx, float scroll, float size)
{
    float target = mx - x0 + scroll;
    float acc = 0.0f;
    int i = 0;
    while (i < len) {
        int used = 0;
        uint32_t cp = u8_decode(s + i, len - i, &used);
        float w = ui_char_w(cp, size);
        if (acc + w * 0.5f >= target) return i;
        acc += w;
        i += used;
    }
    return len;
}

/* 编辑状态 */

static int ui_edit_is(Ui* u, const char* key)
{
    if (!u->edit.editing || !u->edit.key) return 0;
    return u->edit.hash == ui_hash(key) && strcmp(u->edit.key, ui_key(key)) == 0;
}

static void ui_edit_start(Ui* u, const char* key)
{
    const char* k = ui_key(key);
    if (!u->edit.key || strcmp(u->edit.key, k) != 0) {
        char* nk = xstrdup(k);
        free(u->edit.key);
        u->edit.key = nk;
    }
    u->edit.hash = ui_hash(k);
    u->edit.editing = 1;
    u->edit.cursor = 0;
    u->edit.anchor = 0;
    u->edit.scroll = 0.0f;
    u->edit.blink = u->now;
}

static int ui_caret_on(Ui* u)
{
    double t = u->now - u->edit.blink;
    double m;
    if (t < 0.0) t = 0.0;
    m = fmod(t, UI_CARET_HALF * 2.0);
    return (m < UI_CARET_HALF) ? 1 : 0;
}

/* 生命周期 */

Ui* ui_create(Gfx* g)
{
    Ui* u = (Ui*)xcalloc(1, sizeof(Ui));
    if (!u) return NULL;
    u->g = g;
    u->cursor_last = -1;
    u->dt = 0.016f;
    return u;
}

void ui_destroy(Ui* u)
{
    int i;
    if (!u) return;
    for (i = 0; i < u->nstate; i++) free(u->state[i].key);
    for (i = 0; i < u->nanim; i++) free(u->anim[i].key);
    free(u->edit.key);
    free(u->drop.key);
    free(u);
}

void ui_frame_begin(Ui* u, const UiInput* in, double now)
{
    double d;
    int i;
    if (!u) return;

    u->prev = u->in;
    if (in) u->in = *in;
    else memset(&u->in, 0, sizeof(UiInput));

    d = now - u->now;
    if (d < 0.0) d = 0.0;
    if (d > 0.1) d = 0.1;
    u->dt = (d > 0.0) ? (float)d : 0.016f;
    u->now = now;
    u->frame_no++;

    for (i = 0; i < u->nstate; i++) u->state[i].hover = 0;
    u->hover_key = 0;
    u->tip_on = 0;
    u->cursor_req = 0;
    /* 上一帧开着模态时，本帧 begin_modal 之前的控件一律不响应 */
    u->blocked = (u->modal_seen || u->modal_depth > 0) ? 1 : 0;
    u->modal_seen = 0;
    u->wheel_used = 0;
    /* active 只在帧末清理：释放那一帧 mouse_down 已为 0，此处不能提前清 */
}

static void ui_apply_cursor(int c)
{
    int id = UI_CUR_ARROW;
    HCURSOR hc;
    switch (c) {
    case 1: id = UI_CUR_HAND; break;
    case 2: id = UI_CUR_IBEAM; break;
    case 3: id = UI_CUR_SIZEWE; break;
    default: id = UI_CUR_ARROW; break;
    }
    hc = LoadCursorW(NULL, MAKEINTRESOURCEW(id));
    if (hc) SetCursor(hc);
}

/* 下拉弹出绘制，必须在帧末统一做 */
static void ui_draw_drop(Ui* u)
{
    UiDrop* d = &u->drop;
    Gfx* g = u->g;
    Rect list, inner;
    float bh, total, maxs, ih;
    int winh, vis, i, hover_idx = -1, first, last;

    if (!d->valid) return;
    if (d->frame != u->frame_no) {   /* 本帧未刷新，自动收起 */
        d->valid = 0;
        return;
    }
    if (!d->items || d->count <= 0 || !d->key) {
        d->valid = 0;
        return;
    }

    winh = gfx_height(g);
    vis = d->count > UI_DROP_MAX ? UI_DROP_MAX : d->count;
    ih = UI_DROP_ITEM * fs_unit();
    bh = ih * (float)vis + UI_DROP_PAD * 2.0f;
    total = ih * (float)d->count + UI_DROP_PAD * 2.0f;
    maxs = total - bh;
    if (maxs < 0.0f) maxs = 0.0f;
    d->scroll = clampf(d->scroll, 0.0f, maxs);

    list = rect(d->field.x, d->field.y + d->field.h + 4.0f, d->field.w, bh);
    if (list.y + list.h > (float)winh - 8.0f) {
        float above = d->field.y - 4.0f - list.h;
        list.y = (above > 8.0f) ? above : (float)winh - 8.0f - list.h;
    }
    if (list.y < 8.0f) list.y = 8.0f;
    d->list = list;

    /* 滚轮滚动（本帧未被其它容器消费时接管） */
    if (!u->wheel_used && ui_mouse_in(list, u) && u->in.wheel != 0.0f && maxs > 0.0f) {
        d->scroll = clampf(d->scroll - u->in.wheel * 40.0f, 0.0f, maxs);
        u->wheel_used = 1;
    }
    if (ui_mouse_in(list, u)) {
        int k = (int)((u->in.mouse_y - list.y - UI_DROP_PAD + d->scroll) / ih);
        if (k >= 0 && k < d->count) hover_idx = k;
        ui_set_cursor(u, 1);
    }

    if (th.shadow_blur > 0.0f) {
        gfx_shadow(g, list, th.radius_card, th.shadow_blur, col_amul(th.shadow, 0.9f));
    }
    gfx_fill(g, list, th.card, th.radius_card);
    gfx_stroke(g, list, th.border, th.radius_card, 1.0f);

    inner = rect_inset(list, 2.0f);
    gfx_push_clip(g, inner);

    first = (int)(d->scroll / ih);
    if (first < 0) first = 0;
    last = first + vis + 2;
    if (last > d->count) last = d->count;

    for (i = first; i < last; i++) {
        float y = list.y + UI_DROP_PAD - d->scroll + ih * (float)i;
        Rect row = rect(list.x + 4.0f, y, list.w - 8.0f, ih);
        Rect tr;
        uint32_t tc = th.text;
        int is_cur = (d->sel && *d->sel == i);

        if (is_cur) {
            gfx_fill(g, rect(row.x, row.y + 1.0f, row.w, row.h - 2.0f), th.accent_soft, 4.0f);
            tc = th.accent;
        } else if (i == hover_idx) {
            gfx_fill(g, rect(row.x, row.y + 1.0f, row.w, row.h - 2.0f), col_alpha(th.accent, 0.08f), 4.0f);
        }
        tr = rect_inset4(row, 8.0f, 0.0f, 10.0f, 0.0f);
        if (d->items[i]) {
            gfx_text_ellipsis(g, tr, d->items[i], tc, 13.0f * fs_unit(), is_cur ? 600 : 400, ALIGN_LEFT);
        }
    }
    gfx_pop_clip(g);

    /* 溢出时的细滚动条 */
    if (maxs > 0.0f) {
        Rect sb = rect(list.x + list.w - 6.0f, list.y + UI_DROP_PAD, 3.0f, list.h - UI_DROP_PAD * 2.0f);
        float thh = sb.h * (bh / total);
        float ty;
        if (thh < 16.0f) thh = 16.0f;
        ty = sb.y + (sb.h - thh) * (d->scroll / maxs);
        gfx_fill(g, sb, col_amul(th.text, 0.10f), 1.5f);
        gfx_fill(g, rect(sb.x, ty, sb.w, thh), col_amul(th.text, 0.35f), 1.5f);
    }

    if (u->in.mouse_released && hover_idx >= 0) {
        if (d->sel) *d->sel = hover_idx;
        d->valid = 0;
        ui_state(u, d->key)->flag = 1;    /* 下一帧返回 1 */
        u->active_key = 0;
    }
}

static void ui_draw_tip(Ui* u)
{
    Gfx* g = u->g;
    float w, h, padx = 8.0f, pady = 5.0f, x, y, maxw, fs;
    Rect b;
    int winw, winh;

    if (!u->tip_on || !u->tip[0]) return;

    fs = 12.0f * fs_unit();
    winw = gfx_width(g);
    winh = gfx_height(g);
    maxw = (float)winw - 24.0f;
    if (maxw < 80.0f) maxw = 80.0f;
    w = gfx_text_width(g, u->tip, fs, 400) + padx * 2.0f;
    if (w > maxw) w = maxw;
    h = gfx_text_height(g, fs) + pady * 2.0f;

    x = u->tip_x + 14.0f;
    y = u->tip_y + 18.0f;
    if (x + w > (float)winw - 8.0f) x = u->tip_x - w - 10.0f;
    if (x < 8.0f) x = 8.0f;
    if (y + h > (float)winh - 8.0f) y = u->tip_y - h - 10.0f;
    if (y < 8.0f) y = 8.0f;

    b = rect(x, y, w, h);
    if (th.shadow_blur > 0.0f) gfx_shadow(g, b, 6.0f, th.shadow_blur * 0.8f, col_amul(th.shadow, 0.8f));
    gfx_fill(g, b, 0xF01C1C20u, 6.0f);
    gfx_text_ellipsis(g, b, u->tip, 0xFFFFFFFFu, fs, 400, ALIGN_CENTER);
}

void ui_frame_end(Ui* u)
{
    if (!u) return;
    ui_draw_drop(u);
    ui_draw_tip(u);
    if (u->cursor_req != u->cursor_last) {
        ui_apply_cursor(u->cursor_req);
        u->cursor_last = u->cursor_req;
    }
    if (!u->in.mouse_down) u->active_key = 0;
}

/* 基础信息 */

double ui_time(Ui* u)
{
    return u ? u->now : 0.0;
}

float ui_anim(Ui* u, const char* key, float target, float speed)
{
    if (!u) return target;
    return ui_anim_impl(u, key, target, (speed > 0.0f) ? speed : 12.0f);
}

Rect ui_last_rect(Ui* u)
{
    if (!u) return rect(0.0f, 0.0f, 0.0f, 0.0f);
    return u->last;
}

int ui_hovered(Ui* u, const char* key)
{
    UiState* s;
    if (!u || u->blocked) return 0;
    s = ui_state_find(u, key);
    return (s && s->hover) ? 1 : 0;
}

void ui_set_cursor(Ui* u, int cursor)
{
    if (!u) return;
    u->cursor_req = clampi(cursor, 0, 3);
}

int ui_mouse_inside(Ui* u, Rect area)
{
    if (!u) return 0;
    return rect_hit(area, u->in.mouse_x, u->in.mouse_y);
}

Gfx* ui_gfx(Ui* u)
{
    return u ? u->g : NULL;
}

/* 无背景点击区：只做命中与点击，不绘制 */
int ui_click_outside(Ui* u, Rect area)
{
    if (!u || !u->g) return 0;
    if (!u->in.mouse_pressed) return 0;
    return !ui_mouse_in(area, u);
}

int ui_invisible_button(Ui* u, const char* key, Rect r)
{
    int hov, held, clk;

    if (!u) return 0;
    ui_probe(u, key, r, &hov, &held, &clk);
    if (hov) ui_set_cursor(u, 1);
    u->last = r;
    (void)held;
    return clk;
}

/* 鼠标在 area 内时取走本帧滚轮，先命中的容器独占 */
float ui_wheel_delta(Ui* u, Rect area)
{
    if (!u || u->wheel_used) return 0.0f;
    if (u->blocked) return 0.0f;
    if (u->in.wheel == 0.0f) return 0.0f;
    if (!rect_hit(area, u->in.mouse_x, u->in.mouse_y)) return 0.0f;
    u->wheel_used = 1;
    return u->in.wheel;
}

/* 按钮 */

int ui_button(Ui* u, const char* key, Rect r, const char* text, int style)
{
    int hov, held, clk, disabled;
    Rect body;
    uint32_t tc;
    float fs;

    if (!u) return 0;
    disabled = (style & BTN_DISABLED) != 0;
    ui_probe(u, key, r, &hov, &held, &clk);
    if (disabled) { hov = 0; held = 0; clk = 0; }
    if (hov) ui_set_cursor(u, 1);

    tc = ui_btn_frame(u, key, r, hov, held, style, &body);
    fs = (body.h < 34.0f) ? 13.0f : 14.0f;
    gfx_text_ellipsis(u->g, rect_inset4(body, 9.0f, 0.0f, 9.0f, 0.0f),
                      text ? text : "", tc, fs * fs_unit(), 600, ALIGN_CENTER);
    u->last = r;
    return disabled ? 0 : clk;
}

int ui_icon_button(Ui* u, const char* key, Rect r, int icon, int style)
{
    int hov, held, clk, disabled;
    Rect body, box;
    uint32_t tc;
    float s;

    if (!u) return 0;
    disabled = (style & BTN_DISABLED) != 0;
    ui_probe(u, key, r, &hov, &held, &clk);
    if (disabled) { hov = 0; held = 0; clk = 0; }
    if (hov) ui_set_cursor(u, 1);

    tc = ui_btn_frame(u, key, r, hov, held, style, &body);
    s = fminf(body.w, body.h) * 0.46f;
    box = rect(body.x + (body.w - s) * 0.5f, body.y + (body.h - s) * 0.5f, s, s);
    if (icon > ICON_NONE && icon < ICON_COUNT) gfx_icon(u->g, icon, box, tc);
    u->last = r;
    return disabled ? 0 : clk;
}

/* 卡片 */

int ui_card(Ui* u, const char* key, Rect r)
{
    char ak[16];
    float t;
    uint32_t bg;
    int hov;

    if (!u) return 0;
    hov = ui_hover_only(u, key, r);
    ui_akey(ak, 'c', ui_hash(key));
    t = ui_anim_impl(u, ak, hov ? 1.0f : 0.0f, 12.0f);
    bg = col_mix(th.card, th.card_hover, t);
    if (th.shadow_blur > 0.0f) {
        gfx_shadow(u->g, r, th.radius_card, th.shadow_blur, col_amul(th.shadow, 0.8f));
    }
    gfx_fill(u->g, r, bg, th.radius_card);
    gfx_stroke(u->g, r, th.border, th.radius_card, 1.0f);
    u->last = r;
    return hov;
}

/* 复选 */

int ui_checkbox(Ui* u, const char* key, Rect r, const char* text, int* value)
{
    int hov, held, clk, ch = 0, v = 0;
    float box = 20.0f, t, sx, sy, lw;
    Rect b, tr;
    uint32_t bg, bd, c;
    char ak[16];

    if (!u) return 0;
    if (value) v = *value;

    ui_probe(u, key, r, &hov, &held, &clk);
    if (hov) ui_set_cursor(u, 1);
    if (clk && value) {
        *value = *value ? 0 : 1;
        v = *value;
        ch = 1;
    }

    b = rect(r.x, r.y + (r.h - box) * 0.5f, box, box);
    ui_akey(ak, 'k', ui_hash(key));
    t = ui_anim_impl(u, ak, v ? 1.0f : 0.0f, 18.0f);
    bg = col_mix(th.input_bg, th.accent, t);
    bd = col_mix(th.input_border, th.accent, t);
    gfx_fill(u->g, b, bg, 5.0f);
    gfx_stroke(u->g, b, bd, 5.0f, 1.0f);
    if (t > 0.02f) {
        c = col_alpha(th.accent_text, t);
        lw = fmaxf(2.0f, box * 0.10f);
        sx = b.x + box * 0.26f;
        sy = b.y + box * 0.52f;
        gfx_line(u->g, sx, sy, b.x + box * 0.44f, b.y + box * 0.71f, c, lw);
        gfx_line(u->g, b.x + box * 0.44f, b.y + box * 0.71f, b.x + box * 0.75f, b.y + box * 0.31f, c, lw);
    }

    tr = rect(b.x + box + 10.0f, r.y, r.w - box - 10.0f, r.h);
    gfx_text(u->g, tr, text ? text : "", th.text, 14.0f * fs_unit(), 400, ALIGN_LEFT, VALIGN_MIDDLE);
    u->last = r;
    return ch;
}

/* 开关 */

int ui_toggle(Ui* u, const char* key, Rect r, int* value)
{
    int hov, held, clk, ch = 0, v = 0;
    float t, rad, kr, cx;
    char ak[16];
    uint32_t tc, kc;

    if (!u) return 0;
    if (value) v = *value;

    ui_probe(u, key, r, &hov, &held, &clk);
    if (hov) ui_set_cursor(u, 1);
    if (clk && value) {
        *value = *value ? 0 : 1;
        v = *value;
        ch = 1;
    }

    ui_akey(ak, 't', ui_hash(key));
    t = ui_anim_impl(u, ak, v ? 1.0f : 0.0f, 18.0f);
    rad = r.h * 0.5f;
    tc = col_mix(th.input_bg, th.accent, t);
    gfx_fill(u->g, r, tc, rad);
    if (t < 0.995f) gfx_stroke(u->g, r, col_mix(th.border, th.accent, t), rad, 1.0f);

    kr = rad - 3.0f;
    if (kr < 3.0f) kr = 3.0f;
    cx = r.x + rad + (r.w - rad * 2.0f) * t;
    kc = col_mix(th.text_faint, th.accent_text, t);
    gfx_circle(u->g, cx, r.y + rad, kr + 1.0f, col_alpha(0xFF000000u, 0.10f * (1.0f - t)));
    gfx_circle(u->g, cx, r.y + rad, kr, kc);
    u->last = r;
    return ch;
}

/* 输入框：返回 1 表示本帧被 Enter 提交；编辑中固定返回 0 */
int ui_textfield(Ui* u, const char* key, Rect r, const char* placeholder, char* buf, int cap)
{
    Gfx* g;
    int inside, focused, submit = 0, len;
    float fs, scroll, caret_x, tw;
    Rect inner;
    uint32_t bd;

    if (!u || !buf || cap <= 1) return 0;
    g = u->g;
    len = (int)strlen(buf);
    fs = (r.h < 34.0f) ? 13.0f : 14.0f;
    fs *= fs_unit();
    inner = rect_inset4(r, 10.0f, 0.0f, 10.0f, 0.0f);

    inside = ui_can(u) && ui_mouse_in(r, u);
    focused = ui_edit_is(u, key);
    if (inside || focused) ui_set_cursor(u, 2);

    if (u->in.mouse_pressed) {
        if (inside) {
            if (!focused) {
                ui_edit_start(u, key);
                focused = 1;
            }
            u->edit.cursor = ui_pos_from_x(buf, len, inner.x, u->in.mouse_x, u->edit.scroll, fs);
            u->edit.anchor = u->edit.cursor;
            u->edit.blink = u->now;
        } else if (focused) {
            u->edit.editing = 0;
            focused = 0;
        }
    }

    if (focused) {
        int cur = clampi(u->edit.cursor, 0, len);
        int dirty = 0;

        if (u->in.key_esc) {
            u->edit.editing = 0;
            focused = 0;
        } else if (u->in.key_enter) {
            submit = 1;
            u->edit.editing = 0;
            focused = 0;
        } else {
            if (u->in.key_left) { cur = u8_prev(buf, cur); dirty = 1; }
            if (u->in.key_right) { cur = u8_next(buf, (int)strlen(buf), cur); dirty = 1; }
            if (u->in.key_home) { cur = 0; dirty = 1; }
            if (u->in.key_end) { cur = (int)strlen(buf); dirty = 1; }
            if (u->in.key_backspace && cur > 0) {
                int p = u8_prev(buf, cur);
                sf_erase(buf, p, cur);
                cur = p;
                dirty = 1;
            }
            if (u->in.key_delete && cur < (int)strlen(buf)) {
                int n = u8_next(buf, (int)strlen(buf), cur);
                sf_erase(buf, cur, n);
                dirty = 1;
            }
            if (u->in.has_text_clip && u->in.text_clip[0]) {
                if (sf_insert(buf, cap, &cur, u->in.text_clip, (int)strlen(u->in.text_clip))) dirty = 1;
                u->in.has_text_clip = 0;   /* 消费掉，避免重复粘贴 */
            }
            if (u->in.key_char_n > 0) {
                int k, n = u->in.key_char_n;
                if (n > 32) n = 32;
                for (k = 0; k < n; k++) {
                    uint32_t cp = (uint32_t)u->in.key_char[k];
                    char enc[4];
                    int nb;
                    if (cp >= 0xD800u && cp <= 0xDBFFu && k + 1 < n) {
                        uint32_t lo = (uint32_t)u->in.key_char[k + 1];
                        if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                            k++;
                        }
                    }
                    if (cp < 0x20u || cp == 0x7Fu) continue;
                    nb = u8_put(cp, enc);
                    if (nb <= 0) continue;
                    if (sf_insert(buf, cap, &cur, enc, nb)) dirty = 1;
                }
            }
            if (dirty) u->edit.blink = u->now;
            u->edit.cursor = cur;
            u->edit.anchor = cur;
        }
    }

    len = (int)strlen(buf);
    scroll = focused ? u->edit.scroll : 0.0f;
    if (focused) {
        /* 横向滚动，保证光标可见 */
        caret_x = ui_str_w(buf, clampi(u->edit.cursor, 0, len), fs);
        if (caret_x - u->edit.scroll > inner.w - 2.0f) u->edit.scroll = caret_x - inner.w + 2.0f;
        if (caret_x - u->edit.scroll < 0.0f) u->edit.scroll = caret_x;
        if (u->edit.scroll < 0.0f) u->edit.scroll = 0.0f;
        scroll = u->edit.scroll;
    }

    /* 背景与边框 */
    gfx_fill(g, r, th.input_bg, th.radius_input);
    if (focused) bd = th.accent;
    else if (inside) bd = col_mix(th.input_border, th.accent, 0.35f);
    else bd = th.input_border;
    gfx_stroke(g, r, bd, th.radius_input, focused ? 1.5f : 1.0f);

    /* 文本、占位符与光标 */
    gfx_push_clip(g, rect(r.x + 2.0f, r.y + 1.0f, r.w - 4.0f, r.h - 2.0f));
    if (len == 0) {
        gfx_text(g, inner, placeholder ? placeholder : "", th.text_faint, fs, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    } else if (focused) {
        tw = ui_str_w(buf, len, fs);
        gfx_text(g, rect(inner.x - scroll, inner.y, tw + 8.0f, inner.h), buf, th.text, fs, 400, ALIGN_LEFT, VALIGN_MIDDLE);
    } else {
        gfx_text_ellipsis(g, inner, buf, th.text, fs, 400, ALIGN_LEFT);
    }
    if (focused && ui_caret_on(u)) {
        caret_x = inner.x - scroll + ui_str_w(buf, clampi(u->edit.cursor, 0, len), fs);
        gfx_fill(g, rect(caret_x, r.y + r.h * 0.24f, 1.4f, r.h * 0.52f), th.text, 0.7f);
    }
    gfx_pop_clip(g);

    u->last = r;
    return submit;
}

/* 下拉 */

int ui_dropdown(Ui* u, const char* key, Rect r, const char* const* items, int count, int* sel)
{
    UiDrop* d;
    UiState* st;
    int hov, held, clk, is_open, in_list, inside_field, ret = 0;
    const char* label = NULL;
    uint32_t bc;

    if (!u) return 0;
    d = &u->drop;

    ui_probe(u, key, r, &hov, &held, &clk);
    inside_field = hov;
    is_open = (d->valid && d->key && strcmp(d->key, ui_key(key)) == 0);
    in_list = (is_open && d->list.w > 0.5f && rect_hit(d->list, u->in.mouse_x, u->in.mouse_y));

    st = ui_state_find(u, key);
    if (st && st->flag) {
        st->flag = 0;
        ret = 1;
    }

    if (is_open && u->in.mouse_pressed && !inside_field && !in_list && ui_can(u)) {
        d->valid = 0;
        is_open = 0;
    }
    if (clk && ui_can(u) && count > 0 && items) {
        if (is_open) {
            d->valid = 0;
            is_open = 0;
        } else {
            if (!d->key || strcmp(d->key, ui_key(key)) != 0) {
                char* nk = xstrdup(ui_key(key));
                free(d->key);
                d->key = nk;
            }
            d->hash = ui_hash(key);
            d->valid = 1;
            d->scroll = 0.0f;
            d->list = rect(0.0f, 0.0f, 0.0f, 0.0f);
            is_open = 1;
        }
    }

    if (is_open) {
        d->field = r;
        d->items = items;
        d->count = count;
        d->sel = sel;
        d->frame = u->frame_no;
    }
    if (hov || is_open) ui_set_cursor(u, 1);

    gfx_fill(u->g, r, th.input_bg, th.radius_input);
    bc = is_open ? th.accent : (hov ? col_mix(th.input_border, th.text_faint, 0.6f) : th.input_border);
    gfx_stroke(u->g, r, bc, th.radius_input, is_open ? 1.5f : 1.0f);

    if (sel && items && *sel >= 0 && *sel < count) label = items[*sel];
    gfx_text_ellipsis(u->g, rect_inset4(r, 10.0f, 0.0f, 30.0f, 0.0f),
                      label ? label : "", th.text, 14.0f * fs_unit(), 400, ALIGN_LEFT);
    gfx_icon(u->g, ICON_CHEVRON_DOWN,
             rect(r.x + r.w - 26.0f, r.y + (r.h - 14.0f) * 0.5f, 14.0f, 14.0f),
             hov ? th.text : th.text_dim);

    u->last = r;
    return ret;
}

/* 分段控件 */

int ui_segment(Ui* u, const char* key, Rect r, const char* const* items, int count, int* sel)
{
    int hov, held, clk, changed = 0, cur, hov_idx = -1, i;
    float cw, rad, fs;
    Rect selr;

    if (!u || count <= 0) return 0;
    ui_probe(u, key, r, &hov, &held, &clk);
    if (hov || held) ui_set_cursor(u, 1);

    cw = r.w / (float)count;
    fs = (r.h < 32.0f) ? 12.5f : 13.5f;
    fs *= fs_unit();
    cur = sel ? clampi(*sel, 0, count - 1) : 0;

    if (hov && cw > 0.0f) {
        int k = (int)((u->in.mouse_x - r.x) / cw);
        if (k >= 0 && k < count) hov_idx = k;
    }
    if (clk && sel) {
        int k = (int)((u->in.mouse_x - r.x) / cw);
        k = clampi(k, 0, count - 1);
        if (k != *sel) {
            *sel = k;
            changed = 1;
        }
        cur = *sel;
    }

    rad = r.h * 0.5f;
    gfx_fill(u->g, r, th.input_bg, rad);
    gfx_stroke(u->g, r, th.input_border, rad, 1.0f);
    if (hov_idx >= 0 && hov_idx != cur) {
        gfx_fill(u->g, rect(r.x + cw * (float)hov_idx + 2.0f, r.y + 2.0f, cw - 4.0f, r.h - 4.0f),
                 col_alpha(th.accent, 0.07f), rad - 2.0f);
    }
    selr = rect(r.x + cw * (float)cur + 2.0f, r.y + 2.0f, cw - 4.0f, r.h - 4.0f);
    gfx_fill(u->g, selr, th.accent_soft, rad - 2.0f);
    for (i = 0; i < count; i++) {
        Rect cell = rect(r.x + cw * (float)i, r.y, cw, r.h);
        if (items && items[i]) {
            gfx_text_ellipsis(u->g, rect_inset4(cell, 5.0f, 0.0f, 5.0f, 0.0f), items[i],
                              (i == cur) ? th.accent : th.text_dim, fs, (i == cur) ? 600 : 400, ALIGN_CENTER);
        }
    }
    u->last = r;
    return changed;
}

/* 滑块 */

int ui_slider(Ui* u, const char* key, Rect r, float* value, float minv, float maxv)
{
    int hov, held, clk, changed = 0;
    float rad = 7.0f, x0, x1, ty, range, v, t, nv, cx, kr;
    Rect track;

    if (!u || !value) return 0;
    ui_probe(u, key, r, &hov, &held, &clk);
    (void)clk;
    if (hov || held) ui_set_cursor(u, 3);

    x0 = r.x + rad;
    x1 = r.x + r.w - rad;
    if (x1 <= x0) x1 = x0 + 1.0f;
    ty = r.y + r.h * 0.5f;
    range = maxv - minv;
    if (range < 1e-6f) range = 1e-6f;
    v = *value;
    t = clampf((v - minv) / range, 0.0f, 1.0f);

    if (held) {
        t = clampf((u->in.mouse_x - x0) / (x1 - x0), 0.0f, 1.0f);
        nv = minv + t * range;
        if (nv < minv) nv = minv;
        if (nv > maxv) nv = maxv;
        if (fabsf(nv - *value) > 1e-6f) {
            *value = nv;
            changed = 1;
        }
    }

    track = rect(x0, ty - 2.0f, x1 - x0, 4.0f);
    gfx_fill(u->g, track, th.divider, 2.0f);
    if (t > 0.001f) {
        gfx_fill(u->g, rect(track.x, track.y, track.w * t, track.h), th.accent, 2.0f);
    }
    cx = x0 + (x1 - x0) * t;
    kr = held ? 9.0f : (hov ? 8.0f : 7.0f);
    if (held || hov) gfx_circle(u->g, cx, ty, kr + 3.0f, col_alpha(th.accent, 0.16f));
    gfx_circle(u->g, cx, ty, kr, th.accent_text);
    gfx_ring(u->g, cx, ty, kr, 2.0f, th.accent);

    u->last = r;
    return changed;
}

/* 进度条 */

void ui_progress(Ui* u, Rect r, float progress, uint32_t color)
{
    float p, rad, w;
    uint32_t c;
    if (!u) return;
    p = clampf(progress, 0.0f, 1.0f);
    rad = (r.h < 8.0f) ? r.h * 0.5f : fminf(r.h * 0.5f, 4.0f);
    c = color ? color : th.accent;
    gfx_fill(u->g, r, th.divider, rad);
    if (p > 0.0f) {
        w = r.w * p;
        if (w < r.h) w = r.h;
        if (w > r.w) w = r.w;
        gfx_fill(u->g, rect(r.x, r.y, w, r.h), c, rad);
    }
    u->last = r;
}

/* 竖向滚动条：返回调用者应保存的新 scroll */
float ui_scrollbar(Ui* u, const char* key, Rect track, float content_h, float view_h, float scroll)
{
    UiState* s;
    int hov, held, clk;
    float maxs, rh, free, ty, w, bw, alpha;
    Rect bar;

    if (!u) return scroll;
    if (content_h <= view_h + 0.5f || content_h <= 0.0f || view_h <= 0.0f) return 0.0f;

    maxs = content_h - view_h;
    scroll = clampf(scroll, 0.0f, maxs);
    rh = track.h * (view_h / content_h);
    if (rh < 18.0f) rh = 18.0f;
    if (rh > track.h) rh = track.h;
    free = track.h - rh;

    ui_probe(u, key, track, &hov, &held, &clk);
    (void)clk;
    s = ui_state(u, key);
    ty = track.y + (maxs > 0.0f ? (scroll / maxs) * free : 0.0f);

    if (hov && u->in.mouse_pressed) {
        /* 落在滑块上则按比例拖，落空则把滑块中心挪到点击处 */
        s->val = (u->in.mouse_y >= ty && u->in.mouse_y <= ty + rh) ? (u->in.mouse_y - ty) : (rh * 0.5f);
    }
    if (held && free > 0.5f) {
        float t = clampf((u->in.mouse_y - track.y - s->val) / free, 0.0f, 1.0f);
        scroll = t * maxs;
        ty = track.y + t * free;
    }

    w = (hov || held) ? 9.0f : 6.0f;
    bw = fminf(w, track.w);
    bar = rect(track.x + (track.w - bw) * 0.5f, ty, bw, rh);
    alpha = held ? 0.85f : (hov ? 0.55f : 0.26f);
    gfx_fill(u->g, bar, col_alpha(held ? th.accent : th.text, alpha), bw * 0.5f);
    if (hov || held) ui_set_cursor(u, 1);

    u->last = track;
    return scroll;
}

/* 提示气泡与模态 */

void ui_tooltip(Ui* u, const char* text)
{
    if (!u || !text || !text[0]) return;
    snprintf(u->tip, sizeof(u->tip), "%s", text);
    u->tip_on = 1;
    u->tip_x = u->in.mouse_x;
    u->tip_y = u->in.mouse_y;
}

void ui_begin_modal(Ui* u, Rect full)
{
    if (!u) return;
    if (full.w <= 0.0f || full.h <= 0.0f) {
        full = rect(0.0f, 0.0f, (float)gfx_width(u->g), (float)gfx_height(u->g));
    }
    u->modal_depth++;
    u->modal_seen = 1;
    u->blocked = 0;                 /* 其后的面板可交互 */
    gfx_fill(u->g, full, th.scrim, 0.0f);
}

void ui_end_modal(Ui* u)
{
    if (!u) return;
    if (u->modal_depth > 0) u->modal_depth--;
    u->blocked = (u->modal_depth > 0) ? 1 : 0;
}
