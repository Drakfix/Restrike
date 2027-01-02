/*
 * rsx_ui_overlay.c -- in-game system-dialog overlay (cellMsgDialog) for the D3D12 backend.
 *
 * Replaces the blocking Win32 MessageBox with a prompt drawn into the game's own frame, the
 * way the PS3 system software overlays its dialogs: the title keeps running, the dialog owns
 * the controller until it is answered, and the answer reaches the title through the normal
 * sysutil callback (cellMsgDialog_tick).
 *
 * Look: the title's own HUD typeface (font_main_latin) and controller glyphs (font_icons),
 * extracted from the game data by infamous-recomp/tools/extract_ui_font.py into
 * assets/ui_font.bin -- see that script for the format. No asset -> uiov_dialog_available()
 * is 0 and cellMsgDialog keeps its MessageBox fallback.
 *
 * Threads: cellMsgDialog (PPU thread) opens/polls/closes; the render thread draws and reads
 * input (uiov_render, once per presented frame); cellPadGetData asks uiov_pad_gate() whether
 * the title may see the pad. All shared state is behind s_cs.
 *
 * Input: Cross = XInput A / Enter / Space / Z, Circle = XInput B / Esc / Backspace / X / C,
 * left/right = d-pad / left stick / arrow keys / A,D / Tab; the mouse hovers and clicks buttons.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

#include "rsx_ui_trainer.h"
#include "rsx_ui_saves.h"
#include "rsx_ui_trophies.h"
/* rsx_ui_trainer.h: the title's trainer page (F10); NULL = no trainer. */
const uiov_trainer_api* volatile g_uiov_trainer = 0;
/* rsx_ui_trophies.h: the title's trophies for the menu's Trophies page; NULL = none. */
const uiov_trophies_api* volatile g_uiov_trophies = 0;

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d12.h>
#include "rsx_d3d12_abi.h"   /* struct-returning D3D12 calls for every Windows SDK */
#include <d3dcompiler.h>
#include <xinput.h>
#ifdef PS3RECOMP_SDL3
#include "../input/pad_sdl3.h"
#endif
#include <math.h>
#include <limits.h>

#define UIOV_VW_H      720.0f     /* virtual layout height; width follows the backbuffer aspect */
#define UIOV_MAX_VERTS 24000
#define UIOV_FRAMES    3

typedef struct { float x, y, u, v, r, g, b, a; } UVert;
typedef struct { unsigned code; short x, y, w, h, xo, yo, adv, pad; } UGlyph;

/* ---------------- font asset ---------------- */
static volatile int s_font_state;        /* 0 untried, 1 ok, -1 failed */
static unsigned s_aw, s_ah, s_nt, s_tline, s_ni, s_iline, s_wx, s_wy;
static UGlyph*  s_gl;                    /* s_nt text glyphs then s_ni icon glyphs */
static unsigned char* s_pix;             /* RGBA8 atlas (freed after upload) */

static void font_cyrillic(const char* font);
static int font_try(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    char magic[8]; unsigned h[8];
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "IFUIFNT1", 8) || fread(h, 4, 8, f) != 8) { fclose(f); return 0; }
    s_aw = h[0]; s_ah = h[1]; s_nt = h[2]; s_tline = h[3]; s_ni = h[4]; s_iline = h[5]; s_wx = h[6]; s_wy = h[7];
    if (s_aw != 1024 || s_ah != 1024 || !s_nt || s_nt + s_ni > 4096) { fclose(f); return 0; }
    s_gl = (UGlyph*)calloc(s_nt + s_ni, sizeof(UGlyph));
    s_pix = (unsigned char*)malloc((size_t)s_aw * s_ah * 4);
    int ok = s_gl && s_pix;
    for (unsigned i = 0; ok && i < s_nt + s_ni; i++) {
        unsigned char r[20];
        if (fread(r, 1, 20, f) != 20) { ok = 0; break; }
        memcpy(&s_gl[i].code, r, 4); memcpy(&s_gl[i].x, r + 4, 16);
    }
    if (ok && fread(s_pix, 1, (size_t)s_aw * s_ah * 4, f) != (size_t)s_aw * s_ah * 4) ok = 0;
    fclose(f);
    if (!ok) { free(s_gl); free(s_pix); s_gl = NULL; s_pix = NULL; return 0; }
    fprintf(stderr, "[uiov] dialog font loaded: %s (%u text + %u icon glyphs)\n", path, s_nt, s_ni);
    font_cyrillic(path);
    return 1;
}

/* The Cyrillic letters (assets/ui_font_cyrillic.bin, issue 34; made by extract_ui_font.py russian) go into the empty part of the
 * atlas. Without the file they stay blank, as before. */
static UGlyph s_cy[128]; static unsigned s_ncy;
static void font_cyrillic(const char* font)
{
    char path[MAX_PATH + 80]; unsigned char magic[8]; unsigned h[4]; const size_t n = strlen(font);
    if (n < 4 || n + 16 > sizeof path) return;
    snprintf(path, sizeof path, "%.*s_cyrillic.bin", (int)(n - 4), font);
    FILE* f = fopen(path, "rb"); if (!f) return;
    int ok = fread(magic, 1, 8, f) == 8 && !memcmp(magic, "IFUIFNC1", 8) && fread(h, 4, 4, f) == 4 && h[0] <= 128 && h[1] == 512 && h[2] == 496 && h[3] == s_tline;
    for (unsigned i = 0; ok && i < h[0]; i++) {
        unsigned char r[20]; UGlyph* g = &s_cy[i]; ok = fread(r, 1, 20, f) == 20; if (!ok) break;
        memcpy(&g->code, r, 4); memcpy(&g->x, r + 4, 16);
        ok = g->x >= 512 && g->y >= 512 && g->w >= 0 && g->h >= 0 && g->x + g->w <= 1024 && g->y + g->h <= 1008;
    }
    unsigned char* a = ok ? (unsigned char*)malloc(512 * 496) : NULL;
    ok = a && fread(a, 1, 512 * 496, f) == 512 * 496; fclose(f);
    if (ok) {
        for (int y = 0; y < 496; y++) for (int x = 0; x < 512; x++) if (a[y * 512 + x]) {
            unsigned char* p = s_pix + ((size_t)(y + 512) * s_aw + x + 512) * 4; p[0] = p[1] = p[2] = 255; p[3] = a[y * 512 + x]; }
        s_ncy = h[0];
    }
    free(a); fprintf(stderr, "[uiov] Cyrillic letters: %u%s\n", s_ncy, ok ? "" : " (the file is damaged)");
}

static int font_find(void)
{
    const char* e = getenv("UI_FONT");
    if (e && *e && font_try(e)) return 1;
    char exe[MAX_PATH]; DWORD n = GetModuleFileNameA(NULL, exe, MAX_PATH);
    if (n && n < MAX_PATH) {
        char* sl = strrchr(exe, '\\'); if (sl) *sl = 0;
        static const char* rel[] = { "\\assets\\ui_font.bin", "\\..\\assets\\ui_font.bin", "\\..\\..\\assets\\ui_font.bin" };
        for (int i = 0; i < 3; i++) {
            char p[MAX_PATH + 64]; snprintf(p, sizeof p, "%s%s", exe, rel[i]);
            if (font_try(p)) return 1;
        }
    }
    fprintf(stderr, "[uiov] no assets\\ui_font.bin (run infamous-recomp\\tools\\extract_ui_font.py) -> MessageBox dialogs\n");
    return 0;
}
/* local: the render thread and the game's thread (cellMsgDialogOpen2) can ask for the font at the same moment at startup. The
 * second one waits; it used to be told there was none, and the notice came up as a Windows message box. */
static int font_load(void)
{
    static SRWLOCK l = SRWLOCK_INIT;
    if (!s_font_state) {
        AcquireSRWLockExclusive(&l);
        if (!s_font_state) { const int ok = font_find(); MemoryBarrier(); s_font_state = ok ? 1 : -1; }
        ReleaseSRWLockExclusive(&l);
    }
    return s_font_state > 0;
}

static const UGlyph* glyph(unsigned code, int icon)
{
    unsigned a = icon ? s_nt : 0, b = icon ? s_nt + s_ni : s_nt;
    for (unsigned i = a; i < b; i++) if (s_gl[i].code == code) return &s_gl[i];
    if (!icon && code >= 0x400 && s_ncy) {
        /* the game's font has none of these three: E and e without the dots, as the game writes them, and the small hard sign */
        code = code == 0x401 ? 0x415 : code == 0x451 ? 0x435 : code == 0x42A ? 0x44A : code;
        for (unsigned i = 0; i < s_ncy; i++) if (s_cy[i].code == code) return &s_cy[i];
    }
    return NULL;
}

/* ---------------- dialog state ---------------- */
static CRITICAL_SECTION s_cs;
static volatile LONG s_cs_ready;
static void lock(void)
{
    if (s_cs_ready != 2) {
        if (InterlockedCompareExchange(&s_cs_ready, 1, 0) == 0) { InitializeCriticalSection(&s_cs); s_cs_ready = 2; }
        else while (s_cs_ready != 2) Sleep(0);
    }
    EnterCriticalSection(&s_cs);
}
static void unlock(void) { LeaveCriticalSection(&s_cs); }

static struct {
    int active;               /* dialog on screen and owning input */
    int kind;                 /* 1 = OK, 2 = YES/NO */
    int sel;                  /* 0 = first button (OK/Yes), 1 = No */
    int result;               /* 0 pending, 1 OK/YES, 2 NO -- read by the PPU side */
    char msg[2048];
    ULONGLONG t_open, t_close;
    int need_clear;           /* pad latch must be dropped once after the dialog */
    int held;                 /* a dialog key is still held after the answer */
    unsigned prev;            /* input bits last frame (edge detection) */
    float fade_close;         /* alpha the dialog had when it was answered (fade-out) */
    int last_kind, last_sel; char last_msg[2048];
} D;
static volatile ULONGLONG s_last_draw_ms;

int uiov_dialog_available(void)
{
    /* local: also before the first frame and after a long one. The dialog waits for the next frame then; cellMsgDialog_tick
     * takes the MessageBox only when no frame comes for DIALOG_IDLE_MS. (NPUA80480 asks for the autosave notice around its first
     * frame: about one start in eight showed a Windows message box in front of the game.) */
    return font_load();
}

unsigned long long uiov_last_draw_ms(void) { return s_last_draw_ms; }

void uiov_dialog_open(const char* msg, int kind, int default_no)
{
    lock();
    memset(D.msg, 0, sizeof D.msg);
    strncpy(D.msg, msg ? msg : "", sizeof D.msg - 1);
    D.kind = kind; D.sel = (kind == 2 && default_no) ? 1 : 0; D.result = 0;
    D.t_open = GetTickCount64(); D.active = 1; D.prev = 0xFFFFFFFFu;   /* keys already down at open are ignored */
    unlock();
    fprintf(stderr, "[uiov] dialog open (%s): %s\n", kind == 2 ? "yes/no" : "ok", msg ? msg : "");
}

int uiov_dialog_result(void)
{
    lock(); int r = D.result; unlock();
    return r;
}

void uiov_dialog_close(void)
{
    lock();
    if (D.active) { D.active = 0; D.t_close = GetTickCount64(); D.need_clear = 1; D.fade_close = 1.0f;
                    memcpy(D.last_msg, D.msg, sizeof D.msg); D.last_kind = D.kind; D.last_sel = D.sel; }
    D.result = 0;
    unlock();
}

/* 1 = hide the pad from the title, 2 = drop the press latch once then deliver, 0 = normal. */
static volatile int s_menu_open = 0;            /* v194 settings menu (render thread owns it) */
static volatile ULONGLONG s_menu_close_ms = 0;
static volatile int s_menu_need_clear = 0;
volatile int g_uiov_menu_open = 0;              /* read by cellPad.c (free the mouse, no Esc toggle) */
static volatile int s_tr_open = 0;              /* F10 trainer page (render thread owns it) */
static volatile ULONGLONG s_tr_close_ms = 0;
static volatile int s_tr_need_clear = 0;
static volatile int s_sv_open = 0;              /* Save/Load list (rsx_ui_saves.h) */
static volatile ULONGLONG s_sv_close_ms = 0;
static volatile int s_sv_need_clear = 0;
static volatile HWND s_uiov_hwnd = NULL;
volatile HWND g_rsx_view_hwnd = NULL;           /* where the picture is inside the game window (rsx_d3d12_backend.c) */
static HWND view_of(HWND hwnd) { const HWND v = g_rsx_view_hwnd; return v ? v : hwnd; }
static volatile int s_uiov_closing = 0;
static volatile LONG s_uiov_wheel = 0;
static WNDPROC s_uiov_orig_wndproc = NULL;
static LRESULT CALLBACK uiov_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MOUSEWHEEL) {
        InterlockedExchangeAdd(&s_uiov_wheel, (LONG)(SHORT)HIWORD(wp));
    } else if (msg == WM_CLOSE || msg == WM_DESTROY) {
        s_uiov_closing = 1;
    }
    return CallWindowProcA(s_uiov_orig_wndproc, hwnd, msg, wp, lp);
}
static void uiov_attach_hwnd(HWND hwnd)
{
    if (!hwnd) return;
    s_uiov_hwnd = hwnd;
    if (!s_uiov_orig_wndproc && GetWindowThreadProcessId(hwnd, NULL) == GetCurrentThreadId()) {
        WNDPROC prev = (WNDPROC)SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)uiov_wndproc);
        if (prev && prev != uiov_wndproc) s_uiov_orig_wndproc = prev;
    }
}
int uiov_is_closing(void)
{
    if (s_uiov_closing) return 1;
    HWND h = s_uiov_hwnd;
    if (h && !IsWindow(h)) return 1;
    return 0;
}
static int photo_gate(void);   /* rsx_ui_photo.h */
int uiov_pad_gate(void)
{
    { const int g = photo_gate(); if (g) return g; }
    if (s_sv_open) return 1;                     /* Save/Load list owns the pad */
    if (s_sv_close_ms && GetTickCount64() - s_sv_close_ms < 250) return 1;
    if (s_sv_need_clear) { s_sv_need_clear = 0; return 2; }
    if (s_menu_open) return 1;                   /* v194: the settings menu owns the pad */
    if (s_tr_open) return 1;                     /* F10 trainer page owns the pad */
    if (s_tr_close_ms && GetTickCount64() - s_tr_close_ms < 250) return 1;
    if (s_tr_need_clear) { s_tr_need_clear = 0; return 2; }
    if (s_menu_close_ms && GetTickCount64() - s_menu_close_ms < 250) return 1;
    if (s_menu_need_clear) { s_menu_need_clear = 0; return 2; }
    if (s_cs_ready != 2) return 0;
    lock();
    int g = 0;
    ULONGLONG now = GetTickCount64();
    if (D.active || (D.held && now - D.t_close < 3000) || (D.t_close && now - D.t_close < 300)) g = 1;
    else if (D.need_clear) { D.need_clear = 0; g = 2; }
    unlock();
    return g;
}

/* ---------------- input ---------------- */
enum { IN_OK = 1, IN_BACK = 2, IN_LEFT = 4, IN_RIGHT = 8, IN_TAB = 16, IN_UP = 32, IN_DOWN = 64, IN_SELECT = 128,
       IN_TABL = 256, IN_TABR = 512, IN_RESET = 1024, IN_SIDE = 2048 };   /* local: settings tabs, L1 / R1, Q / E */
static int s_in_pad = 0;   /* the last input came from a controller */
/* the same for every prompt here: what the game's own prompts go by (cellPad.c), and the keys only the menus read */
static int ui_pad(void)
{
    extern volatile int g_input_kbm; static int last = -1; const int k = g_input_kbm;
    if (k != last) { last = k; if (k >= 0) s_in_pad = k == 0; }
    return s_in_pad;
}
/* controller shortcuts of this frame (pad_chord.h): settings, cheats, frame rate, View alone */
enum { CH_MENU = 1, CH_CHEATS = 2, CH_FPS = 4, CH_TAP = 8, CH_PHOTO = 16 };
static unsigned s_chord;
static void chord_take(void)
{
    extern volatile long g_pad_chord; extern volatile int g_uiov_show_fps;
    s_chord = g_pad_chord ? (unsigned)InterlockedExchange(&g_pad_chord, 0) : 0u;
    if (!s_chord) return;
    s_in_pad = 1;
    if (s_chord & CH_FPS) g_uiov_show_fps = (g_uiov_show_fps + 1) % 3;
    fprintf(stderr, "[pad] shortcut%s%s%s%s%c", s_chord & CH_MENU ? " settings" : "", s_chord & CH_CHEATS ? " cheats" : "", s_chord & CH_FPS ? " frame rate" : "", s_chord & CH_PHOTO ? " photo mode" : s_chord & CH_TAP ? " (View alone)" : "", 10);
}
static unsigned read_input(HWND hwnd)
{
    unsigned b = 0;
    for (DWORD i = 0; i < 4; i++) {
        XINPUT_STATE st; memset(&st, 0, sizeof st);
        if (XInputGetState(i, &st) != ERROR_SUCCESS) continue;
        WORD w = st.Gamepad.wButtons;
        if (w & XINPUT_GAMEPAD_A) b |= IN_OK;
        if (w & XINPUT_GAMEPAD_B) b |= IN_BACK;
        if ((w & XINPUT_GAMEPAD_DPAD_LEFT) || st.Gamepad.sThumbLX < -16000) b |= IN_LEFT;
        if ((w & XINPUT_GAMEPAD_DPAD_RIGHT) || st.Gamepad.sThumbLX > 16000) b |= IN_RIGHT;
        if ((w & XINPUT_GAMEPAD_DPAD_UP) || st.Gamepad.sThumbLY > 16000) b |= IN_UP;
        if ((w & XINPUT_GAMEPAD_DPAD_DOWN) || st.Gamepad.sThumbLY < -16000) b |= IN_DOWN;
        if (w & XINPUT_GAMEPAD_Y) b |= IN_RESET;
        if (w & XINPUT_GAMEPAD_X) b |= IN_SIDE;
        if (w & XINPUT_GAMEPAD_BACK) b |= IN_SELECT;
        if (w & XINPUT_GAMEPAD_LEFT_SHOULDER) b |= IN_TABL;
        if (w & XINPUT_GAMEPAD_RIGHT_SHOULDER) b |= IN_TABR;
    }
    { extern volatile unsigned g_pad_file_held;   /* v219: PAD_FILE (unattended bench driver), PS3 button mask */
      const unsigned m = g_pad_file_held;
      if (m & 0x4000) b |= IN_OK;     if (m & 0x2000) b |= IN_BACK;
      if (m & 0x0080) b |= IN_LEFT;   if (m & 0x0020) b |= IN_RIGHT;
      if (m & 0x0010) b |= IN_UP;     if (m & 0x0040) b |= IN_DOWN;
      if (m & 0x0001) b |= IN_SELECT; if (m & 0x1000) b |= IN_RESET; if (m & 0x8000) b |= IN_SIDE;
      if (m & 0x0400) b |= IN_TABL;   if (m & 0x0800) b |= IN_TABR; }
#ifdef PS3RECOMP_SDL3
    {   /* local: PlayStation / Steam pads read through SDL3 (pad_sdl3.c) -- a DualShock 4's Cross must confirm these
         * dialogs too; this read only saw XInput pads and the keyboard (Enter), so "Press X" needed Enter. */
        PadSdlPad sp[4];
        const int ns = pad_sdl3_get(sp, 4);
        for (int i = 0; i < ns; i++) {
            if (!sp[i].connected) continue;
            const unsigned m = sp[i].buttons;
            if (m & 0x4000) b |= IN_OK;     if (m & 0x2000) b |= IN_BACK;
            if ((m & 0x0080) || sp[i].lx < 64)  b |= IN_LEFT;
            if ((m & 0x0020) || sp[i].lx > 192) b |= IN_RIGHT;
            if ((m & 0x0010) || sp[i].ly < 64)  b |= IN_UP;
            if ((m & 0x0040) || sp[i].ly > 192) b |= IN_DOWN;
            if (m & 0x0001) b |= IN_SELECT; if (m & 0x1000) b |= IN_RESET; if (m & 0x8000) b |= IN_SIDE;
            if (m & 0x0400) b |= IN_TABL;   if (m & 0x0800) b |= IN_TABR;
        }
    }
#endif
    { const unsigned f = IN_OK | IN_BACK | IN_RESET; static unsigned hide;   /* View is held: these are for a shortcut, until they are let go */
      hide = (b & IN_SELECT) ? f : hide & b; b &= ~hide; }
    ui_pad(); if (b) s_in_pad = 1;
    const unsigned pad = b; b = 0;
    if (hwnd && GetForegroundWindow() == hwnd) {
        #define K(vk) (GetAsyncKeyState(vk) & 0x8000)
        if (K(VK_RETURN) || K(VK_SPACE) || K('Z')) b |= IN_OK;
        if (K(VK_ESCAPE) || K(VK_BACK) || K('X') || K('C')) b |= IN_BACK;
        if (K(VK_LEFT) || K('A')) b |= IN_LEFT;
        if (K(VK_RIGHT) || K('D')) b |= IN_RIGHT;
        if (K(VK_TAB)) b |= IN_TAB;
        if (K('Q')) b |= IN_TABL;
        if (K('E')) b |= IN_TABR;
        if (K('R')) b |= IN_RESET;
        if (K(VK_UP) || K('W')) b |= IN_UP;
        if (K(VK_DOWN) || K('S')) b |= IN_DOWN;
        #undef K
    }
    if (b) s_in_pad = 0;
    return b | pad;
}

/* ---------------- geometry ---------------- */
static UVert* s_v; static unsigned s_nv;
static float s_dx = 0.0f;                  /* everything is moved this far to the right (a menu sliding in) */
static float s_k, s_vw;                    /* backbuffer px per virtual px, virtual width */

static void quad_uv(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                    const float c0[4], const float c1[4], int horiz)
{
    if (s_nv + 6 > UIOV_MAX_VERTS) return;
    x0 += s_dx; x1 += s_dx;
    /* c0 at top/left, c1 at bottom/right */
    const float* tl = c0; const float* tr = horiz ? c1 : c0; const float* bl = horiz ? c0 : c1; const float* br = c1;
    UVert q[4] = {
        { x0, y0, u0, v0, tl[0], tl[1], tl[2], tl[3] }, { x1, y0, u1, v0, tr[0], tr[1], tr[2], tr[3] },
        { x0, y1, u0, v1, bl[0], bl[1], bl[2], bl[3] }, { x1, y1, u1, v1, br[0], br[1], br[2], br[3] } };
    UVert* o = s_v + s_nv;
    o[0] = q[0]; o[1] = q[1]; o[2] = q[2]; o[3] = q[2]; o[4] = q[1]; o[5] = q[3];
    s_nv += 6;
}
static void rect(float x0, float y0, float x1, float y1, const float c0[4], const float c1[4], int horiz)
{
    float u = (s_wx + 0.5f) / s_aw, v = (s_wy + 0.5f) / s_ah;
    quad_uv(x0, y0, x1, y1, u, v, u, v, c0, c1, horiz);
}
static void rgba(float o[4], float r, float g, float b, float a) { o[0] = r; o[1] = g; o[2] = b; o[3] = a; }
/* a line through n points (x, y, colour each), w thick, with soft edges one pixel wide */
typedef struct { float x, y, c[4]; } LPt;
static void line_strip(const LPt* p, int n, float w)
{
    const float u = (s_wx + 0.5f) / s_aw, v = (s_wy + 0.5f) / s_ah, in = w * 0.5f, out = in + 1.0f / s_k; float ox = 0, oy = 0, px = 0, py = 0;
    for (int i = 0; i < n; i++) {
        /* at a bend both pieces share the direction in between; it reaches a little further there, at most double */
        float ax = 0, ay = 0, bx = 0, by = 0;
        if (i > 0) { const float dx = p[i].x - p[i - 1].x, dy = p[i].y - p[i - 1].y, k = 1.0f / sqrtf(dx * dx + dy * dy + 1e-12f); ax = -dy * k; ay = dx * k; }
        if (i < n - 1) { const float dx = p[i + 1].x - p[i].x, dy = p[i + 1].y - p[i].y, k = 1.0f / sqrtf(dx * dx + dy * dy + 1e-12f); bx = -dy * k; by = dx * k; }
        if (!i) { ax = bx; ay = by; } if (i == n - 1) { bx = ax; by = ay; }
        ox = ax + bx; oy = ay + by; { const float l = ox * ox + oy * oy, k = l > 1.0f ? 2.0f / l : 2.0f / (sqrtf(l) + 1e-6f); ox *= k; oy *= k; }
        if (i && s_nv + 18 <= UIOV_MAX_VERTS) {
            static const float side[4] = { -1, -1, 1, 1 }, a[4] = { 0, 1, 1, 0 }; const LPt* q[2] = { &p[i - 1], &p[i] }; const float nx[2] = { px, ox }, ny[2] = { py, oy };
            UVert e[2][4];
            for (int j = 0; j < 2; j++) for (int k = 0; k < 4; k++) { const float d = side[k] * (a[k] ? in : out); const UVert t = { q[j]->x + nx[j] * d, q[j]->y + ny[j] * d, u, v, q[j]->c[0], q[j]->c[1], q[j]->c[2], q[j]->c[3] * a[k] }; e[j][k] = t; }
            for (int k = 0; k < 3; k++) { UVert* o = s_v + s_nv; o[0] = e[0][k]; o[1] = e[1][k]; o[2] = e[0][k + 1]; o[3] = e[0][k + 1]; o[4] = e[1][k]; o[5] = e[1][k + 1]; s_nv += 6; }
        }
        px = ox; py = oy;
    }
}

static unsigned utf8_next(const unsigned char** p)
{
    const unsigned char* s = *p; unsigned c = *s++;
    if (c >= 0xC0 && c < 0xE0 && (*s & 0xC0) == 0x80) { c = ((c & 0x1F) << 6) | (*s++ & 0x3F); }
    else if (c >= 0xE0 && c < 0xF0 && (s[0] & 0xC0) == 0x80 && (s[1] & 0xC0) == 0x80) { c = ((c & 0x0F) << 12) | ((s[0] & 0x3F) << 6) | (s[1] & 0x3F); s += 2; }
    else if (c >= 0x80) c = '?';
    *p = s; return c;
}
static unsigned map_char(unsigned c)
{
    if (c == 0x2018 || c == 0x2019) return '\'';
    if (c == 0x201C || c == 0x201D) return '"';
    if (c == 0x2013 || c == 0x2014) return '-';
    return c;
}
static float text_width(const char* s, int n, float size)
{
    float w = 0; const unsigned char* p = (const unsigned char*)s; const unsigned char* e = p + n;
    while (p < e && *p) { unsigned c = map_char(utf8_next(&p)); const UGlyph* g = glyph(c, 0); if (!g) g = glyph(' ', 0); if (g) w += g->adv; }
    return w * size / s_tline;
}
static void text_draw(const char* s, int n, float x, float y, float size, const float col[4])
{
    float sc = size / s_tline, pen = x; const unsigned char* p = (const unsigned char*)s; const unsigned char* e = p + n;
    while (p < e && *p) {
        unsigned c = map_char(utf8_next(&p)); const UGlyph* g = glyph(c, 0);
        if (!g) g = glyph(' ', 0);
        if (!g) continue;
        if (g->w > 2 && g->h > 2) {
            float x0 = pen + g->xo * sc, y0 = y + g->yo * sc;
            quad_uv(x0, y0, x0 + g->w * sc, y0 + g->h * sc,
                    (float)g->x / s_aw, (float)g->y / s_ah, (float)(g->x + g->w) / s_aw, (float)(g->y + g->h) / s_ah, col, col, 0);
        }
        pen += g->adv * sc;
    }
}
static float icon_draw(unsigned code, float x, float y, float size, float alpha)
{
    const UGlyph* g = glyph(code, 1); if (!g) return 0;
    float sc = size / s_iline, c[4]; rgba(c, 1, 1, 1, alpha);
    quad_uv(x, y, x + g->w * sc, y + g->h * sc, (float)g->x / s_aw, (float)g->y / s_ah,
            (float)(g->x + g->w) / s_aw, (float)(g->y + g->h) / s_ah, c, c, 0);
    return g->adv * sc;
}

#include "rsx_ui_art.h"
#include "rsx_ui_icons.h"

/* word-wrap into at most 12 lines: (start, len) pairs */
static int wrap(const char* msg, float size, float maxw, int st[12], int ln[12])
{
    int n = 0, len = (int)strlen(msg), i = 0;
    while (i < len && n < 12) {
        while (i < len && msg[i] == ' ') i++;
        int start = i, last_ok = -1, j = i;
        while (j <= len) {
            if (j == len || msg[j] == ' ' || msg[j] == '\n') {
                if (last_ok >= 0 && text_width(msg + start, j - start, size) > maxw) break;
                last_ok = j;
                if (j == len || msg[j] == '\n') break;
            }
            j++;
        }
        if (last_ok < 0) last_ok = j;
        st[n] = start; ln[n] = last_ok - start; n++;
        i = last_ok + ((last_ok < len && (msg[last_ok] == '\n' || msg[last_ok] == ' ')) ? 1 : 0);
    }
    return n;
}

typedef struct { float x0, y0, x1, y1; } BtnRect;
static BtnRect s_br[2];          /* last drawn button rects (mouse hit test), render thread only */
static int s_nb;

/* Builds the dialog; returns the button hit rectangles (virtual px). */
static int build_dialog(const char* msg, int kind, int sel, float alpha, float grow, BtnRect* br)
{
    const float cx = s_vw * 0.5f, cy = UIOV_VW_H * 0.5f;
    float c0[4], c1[4];
    static const float BLUE[3] = { 0.36f, 0.72f, 1.0f };
    /* dim the scene */
    rgba(c0, 0, 0, 0, 0.45f * alpha); rect(0, 0, s_vw, UIOV_VW_H, c0, c0, 0);
    float size = 30.0f, lh = 40.0f; int st[12], ln[12];
    int nl = wrap(msg, size, 720.0f, st, ln);
    if (nl > 5) { size = 25.0f; lh = 33.0f; nl = wrap(msg, size, 760.0f, st, ln); }
    float bh = (nl * lh + 110.0f) * grow, y0 = cy - bh * 0.5f, y1 = cy + bh * 0.5f, fade = 36.0f;
    /* the band, with soft top/bottom edges */
    rgba(c0, 0, 0, 0, 0); rgba(c1, 0, 0, 0, 0.80f * alpha);
    rect(0, y0 - fade, s_vw, y0, c0, c1, 0);
    rect(0, y0, s_vw, y1, c1, c1, 0);
    rect(0, y1, s_vw, y1 + fade, c1, c0, 0);
    /* electric edge lines: glow + core, fading out toward the ends */
    float lx0 = cx - 500.0f, lx1 = cx + 500.0f, ys[2] = { y0, y1 - 2.0f };
    for (int i = 0; i < 2; i++) {
        float y = ys[i];
        rgba(c0, BLUE[0], BLUE[1], BLUE[2], 0); rgba(c1, BLUE[0], BLUE[1], BLUE[2], 0.13f * alpha);
        rect(lx0, y - 3, cx, y + 5, c0, c1, 1); rect(cx, y - 3, lx1, y + 5, c1, c0, 1);
        rgba(c1, BLUE[0], BLUE[1], BLUE[2], 0.95f * alpha);
        rect(lx0, y, cx, y + 2, c0, c1, 1); rect(cx, y, lx1, y + 2, c1, c0, 1);
    }
    if (grow < 0.999f) return 0;
    /* message */
    float ty = y0 + 28.0f; float white[4]; rgba(white, 0.96f, 0.96f, 0.96f, alpha);
    for (int i = 0; i < nl; i++) {
        float w = text_width(msg + st[i], ln[i], size);
        text_draw(msg + st[i], ln[i], cx - w * 0.5f, ty - size * 0.18f, size, white);
        ty += lh;
    }
    /* buttons */
    const float isz = 30.0f, gap = 60.0f, lsz = 26.0f;
    int nb = kind == 2 ? 2 : 1;
    const char* lab[2] = { kind == 2 ? "Yes" : "OK", "No" };
    static const char* const key[2] = { "Enter", "Esc" }; const int bt[2] = { BT_BOTTOM, BT_RIGHT };
    float bw[2], pw[2], tot = 0;
    for (int i = 0; i < nb; i++) { pw[i] = prompt_draw(bt[i], key[i], -1, 0, isz, 0); bw[i] = pw[i] + 10.0f + text_width(lab[i], (int)strlen(lab[i]), lsz); tot += bw[i]; }
    tot += gap * (nb - 1);
    float x = cx - tot * 0.5f, by = y1 - 62.0f;
    for (int i = 0; i < nb; i++) {
        int on = (i == sel);
        if (on && nb > 1) { rgba(c0, BLUE[0], BLUE[1], BLUE[2], 0.9f * alpha); rect(x - 14, by + isz + 8, x + bw[i] + 14, by + isz + 10, c0, c0, 0); }
        prompt_draw(bt[i], key[i], x, by + isz * 0.5f, isz, alpha);
        float col[4]; if (on || nb == 1) rgba(col, 1, 1, 1, alpha); else rgba(col, 0.62f, 0.62f, 0.62f, alpha);
        text_draw(lab[i], (int)strlen(lab[i]), x + pw[i] + 10.0f, by + isz * 0.5f - lsz * 0.5f - lsz * 0.12f, lsz, col);
        if (br) { br[i].x0 = x - 14; br[i].y0 = by - 6; br[i].x1 = x + bw[i] + 14; br[i].y1 = by + isz + 12; }
        x += bw[i] + gap;
    }
    return nb;
}

/* ---------------- D3D12 ---------------- */
static int s_gfx_state;                     /* 0 untried, 1 ok, -1 failed */
static ID3D12RootSignature* s_rs;
static ID3D12PipelineState* s_pso;
static ID3D12DescriptorHeap* s_heap;
static ID3D12Resource* s_tex;
static ID3D12Resource* s_tex_up;
static int s_tex_uploaded;
static ID3D12Resource* s_vb[UIOV_FRAMES];
static UVert* s_vbmap[UIOV_FRAMES];
static unsigned s_vbi;

static ID3D12Device* s_dev; static UINT s_srv_inc;
static int gfx_init(ID3D12Device* dev, DXGI_FORMAT rtfmt)
{
    if (s_gfx_state) return s_gfx_state > 0;
    s_gfx_state = -1;
    HRESULT hr;
    /* root signature: 4 VS constants (scale/offset), one SRV table, static linear-clamp sampler */
    D3D12_DESCRIPTOR_RANGE rg = {0};
    rg.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg.NumDescriptors = 3;   /* the game's font, our pictures, the trophies' icons */
    rg.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp);
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 4;
    rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp[1].DescriptorTable.NumDescriptorRanges = 1; rp[1].DescriptorTable.pDescriptorRanges = &rg;
    rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sd = {0};
    sd.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sd.MaxLOD = D3D12_FLOAT32_MAX; sd.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd = {0};
    rd.NumParameters = 2; rd.pParameters = rp; rd.NumStaticSamplers = 1; rd.pStaticSamplers = &sd;
    rd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ID3DBlob *sig = NULL, *err = NULL;
    hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (FAILED(hr)) { fprintf(stderr, "[uiov] root signature serialize failed\n"); if (err) err->lpVtbl->Release(err); return 0; }
    hr = dev->lpVtbl->CreateRootSignature(dev, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
                                         &IID_ID3D12RootSignature, (void**)&s_rs);
    sig->lpVtbl->Release(sig);
    if (FAILED(hr)) { fprintf(stderr, "[uiov] root signature failed 0x%08lX\n", hr); return 0; }

    static const char vs[] =
        "cbuffer c : register(b0) { float4 so; };\n"
        "struct I { float2 p:POSITION; float2 t:TEXCOORD; float4 c:COLOR; };\n"
        "struct O { float4 p:SV_POSITION; float2 t:TEXCOORD; float4 c:COLOR; };\n"
        "O main(I i) { O o; o.p = float4(i.p.x * so.x - 1.0, 1.0 - i.p.y * so.y, 0, 1); o.t = i.t; o.c = i.c; return o; }\n";
    static const char ps[] =
        "Texture2D tx : register(t0); Texture2D ar : register(t1); Texture2D ic : register(t2); SamplerState sm : register(s0);\n"
        "struct O { float4 p:SV_POSITION; float2 t:TEXCOORD; float4 c:COLOR; };\n"
        "float4 main(O i) : SV_TARGET { float4 a = tx.Sample(sm, i.t), b = ar.Sample(sm, i.t - float2(2, 0)), d = ic.Sample(sm, i.t - float2(i.t.x >= 7.5 ? 8 : 4, 0));\n"
        " if (i.t.x >= 7.5) d.rgb = dot(d.rgb, float3(0.299, 0.587, 0.114)).xxx;\n"
        " return (i.t.x >= 3.5 ? d : i.t.x >= 1.5 ? b : a) * i.c; }\n";
    ID3DBlob *vb = NULL, *pb = NULL;
    hr = D3DCompile(vs, sizeof vs - 1, "uiov_vs", NULL, NULL, "main", "vs_5_0", 0, 0, &vb, &err);
    if (SUCCEEDED(hr)) hr = D3DCompile(ps, sizeof ps - 1, "uiov_ps", NULL, NULL, "main", "ps_5_0", 0, 0, &pb, &err);
    if (FAILED(hr)) { fprintf(stderr, "[uiov] shader compile failed: %s\n", err ? (const char*)err->lpVtbl->GetBufferPointer(err) : "?"); return 0; }
    D3D12_INPUT_ELEMENT_DESC il[3] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 } };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
    pd.pRootSignature = s_rs;
    pd.VS.pShaderBytecode = vb->lpVtbl->GetBufferPointer(vb); pd.VS.BytecodeLength = vb->lpVtbl->GetBufferSize(vb);
    pd.PS.pShaderBytecode = pb->lpVtbl->GetBufferPointer(pb); pd.PS.BytecodeLength = pb->lpVtbl->GetBufferSize(pb);
    pd.InputLayout.pInputElementDescs = il; pd.InputLayout.NumElements = 3;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = TRUE;
    D3D12_RENDER_TARGET_BLEND_DESC* bd = &pd.BlendState.RenderTarget[0];
    bd->BlendEnable = TRUE; bd->SrcBlend = D3D12_BLEND_SRC_ALPHA; bd->DestBlend = D3D12_BLEND_INV_SRC_ALPHA; bd->BlendOp = D3D12_BLEND_OP_ADD;
    bd->SrcBlendAlpha = D3D12_BLEND_ONE; bd->DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA; bd->BlendOpAlpha = D3D12_BLEND_OP_ADD;
    bd->LogicOp = D3D12_LOGIC_OP_NOOP; bd->RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = UINT_MAX; pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1; pd.RTVFormats[0] = rtfmt; pd.SampleDesc.Count = 1;
    hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void**)&s_pso);
    vb->lpVtbl->Release(vb); pb->lpVtbl->Release(pb);
    if (FAILED(hr)) { fprintf(stderr, "[uiov] PSO failed 0x%08lX\n", hr); return 0; }

    D3D12_DESCRIPTOR_HEAP_DESC hd = {0};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 12; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(dev->lpVtbl->CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_heap))) { fprintf(stderr, "[uiov] heap failed\n"); return 0; }

    D3D12_HEAP_PROPERTIES hpd = {0}, hpu = {0}; hpd.Type = D3D12_HEAP_TYPE_DEFAULT; hpu.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC td = {0};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width = s_aw; td.Height = s_ah; td.DepthOrArraySize = 1; td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hpd, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, NULL,
                                                    &IID_ID3D12Resource, (void**)&s_tex))) { fprintf(stderr, "[uiov] texture failed\n"); return 0; }
    D3D12_RESOURCE_DESC bdsc = {0};
    bdsc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bdsc.Width = (UINT64)s_aw * s_ah * 4; bdsc.Height = 1; bdsc.DepthOrArraySize = 1;
    bdsc.MipLevels = 1; bdsc.SampleDesc.Count = 1; bdsc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hpu, D3D12_HEAP_FLAG_NONE, &bdsc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
                                                    &IID_ID3D12Resource, (void**)&s_tex_up))) { fprintf(stderr, "[uiov] upload failed\n"); return 0; }
    void* m = NULL; D3D12_RANGE nr = { 0, 0 };
    if (FAILED(s_tex_up->lpVtbl->Map(s_tex_up, 0, &nr, &m))) return 0;
    memcpy(m, s_pix, (size_t)s_aw * s_ah * 4);     /* 1024 * 4 = 4096-byte rows: already 256-aligned */
    s_tex_up->lpVtbl->Unmap(s_tex_up, 0, NULL);
    free(s_pix); s_pix = NULL;

    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {0};
    sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE ch; RSX_D3D12_CPU_HEAP_START(s_heap)(s_heap, &ch);
    /* four sets of three (font, pictures, icons): with nothing else, with the pictures, with the icons, with both. What is not there
     * yet is empty, and a new view only goes into sets that were not used before: a view in use must not change */
    s_dev = dev; s_srv_inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    for (int i = 0; i < 12; i++) { D3D12_CPU_DESCRIPTOR_HANDLE h = ch; h.ptr += (SIZE_T)i * s_srv_inc; dev->lpVtbl->CreateShaderResourceView(dev, i % 3 ? NULL : s_tex, &sv, h); }

    bdsc.Width = (UINT64)UIOV_MAX_VERTS * sizeof(UVert);
    for (int i = 0; i < UIOV_FRAMES; i++) {
        if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hpu, D3D12_HEAP_FLAG_NONE, &bdsc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
                                                        &IID_ID3D12Resource, (void**)&s_vb[i]))) { fprintf(stderr, "[uiov] vb failed\n"); return 0; }
        if (FAILED(s_vb[i]->lpVtbl->Map(s_vb[i], 0, &nr, (void**)&s_vbmap[i]))) return 0;
    }
    s_gfx_state = 1;
    fprintf(stderr, "[uiov] in-game dialog renderer ready\n");
    return 1;
}

/* Called by the D3D12 backend once per presented frame, with the backbuffer bound-able as RTV
 * and in RENDER_TARGET state. Leaves the command list with our root signature/heap bound;
 * the backend only copies/transitions afterwards and re-binds everything next frame. */

/* ===========================================================================
 * v194 SETTINGS MENU (port overlay).
 * Open: F12 any time, or Settings in the game's pause menu. Look: rsx_ui_art.h and rsx_ui_panel.h. Up/Down select, Left/Right (or click / right click) change, Enter/A on a row, Esc/B close.
 * Values live in settings.ini (current directory = infamous-recomp\ for every launcher); main.cpp loads it into the
 * environment at startup (it overrides the launcher). Live settings apply at once through the g_* hooks below;
 * the ones marked "restart" are read once at startup.
 * =========================================================================*/
/* local: hold Cross to skip a comic (infamous-recomp/cutscene_skip.cpp sets these, skip_tick draws them) */
/* COMIC_SKIP_TEST: does not work yet, so only builds with this define have it (whatever settings.ini says) */
#ifdef COMIC_SKIP_TEST
volatile int g_ui_comic_skip = 1, g_skip_state = 0;
#else
volatile int g_ui_comic_skip = 0, g_skip_state = 0;
#endif
volatile unsigned long long g_skip_t = 0, g_skip_seen = 0, g_skip_hint_t = 0;
volatile float g_skip_hold = 0.0f;
extern volatile float g_audio_fade;   /* cellAudio.c */
extern volatile int g_ui_uw_hud;   /* rsx_ultrawide.h: -1 = env, 0 stretched, 1 in the middle, 2 screen edges */
extern volatile int g_ui_audio_volume;   /* cellAudio.c: master volume 0..100, -1 = env */
volatile int g_ui_fps_cap = -2;      /* -2 not set (launcher F7 behaviour), 0 off, 1 auto (v209), else fps -- infamous_clock_probe.h */
volatile int g_ui_kbm_glyphs = -1;   /* -1 env, 0 controller, 1 auto, 2 keyboard/mouse -- rsx_d3d12_backend.c */
volatile int g_ui_run_default = -1;  /* -1 env, 0 walk, 1 run without Shift -- cellPad.c */
volatile int g_ui_pad_icons = -1;    /* local: -1 env, 0 automatic, 1 the game's own, 2.. a set -- rsx_padicons.h */
volatile int g_ui_map_icons = -1;    /* local: -1 env, 0 the game's small map symbols, 1 ours (above 720p) -- rsx_padicons.h */
volatile int g_ui_aim_dot = -1;      /* local: -1 env, 0 the game's circle while aiming, 1 a small dot -- rsx_padicons.h */
volatile int g_ui_pad_cross = -1;    /* local: -1 env, 0 hide the black cross behind the HUD's four buttons, 1 keep it */
extern volatile int g_ui_pad_swap;   /* cellPad.c: -1 env, 0 L1/R1 (original), 1 L2/R2 (triggers) */
const char* rsx_pi_auto(void); const char* rsx_pi_mod(void);
extern volatile int g_ui_mouse_native, g_ui_mouse_invert_y, g_ui_mouse_follow;   /* cellPad.c */
volatile int g_ui_mouse_look = 0, g_ui_mouse_aim = 0;   /* mouse speed in per cent, 0 = the environment's -- cellPad.c, mouse_look.h */
volatile int g_set_vsync = -1;       /* -1 env, 0/1 -- rsx_d3d12_backend.c present_sync_interval */
int rsx_back_buffers(void);            /* rsx_d3d12_backend.c: picture buffers in use */
/* local: detail distances, live (0 / -1 = as started): rsx_d3d12_backend.c lodtab_tick; lodx_v231.h; car_v233.h; infamous_clock_probe.h; stubs.cpp */
volatile int g_set_roll_smooth = -1; /* -1 env, 0/1 -- infamous-recomp/roll_smooth.h */
volatile float g_set_lod_class = 0.0f, g_set_car_park = 0.0f;
volatile int g_set_lod_shadow = -1, g_set_adapt_lod = -1, g_set_anim_lod = -1;
volatile int g_set_jump_hz = -1;   /* infamous-recomp/main_native.cpp func_00155448_air */
void rsx_grow_settings(void); int rsx_mem_of(const char* key, const char* v, int* upto); void rsx_mem_line(char* t, size_t cap);   /* rsx_grow.h: storage for drawing */
void rsx_gfxset(const char* key, const char* v, int boot);   /* rsx_gfxset.h: graphics settings while the game runs */
int rsx_gfxset_fixed(void);
extern volatile int g_win_fullscreen;   /* rsx_d3d12_backend.c window proc (F11) */
extern volatile int g_ui_tv_pip;   /* rsx_tvpip.h */
extern volatile int g_fs_cutscene_open; /* runtime/ppu/ppu_fs.cpp: story-cutscene movies open right now */
int (*volatile g_uiov_paused_fn)(void) = 0;
volatile unsigned long long g_pause_menu_built_ms = 0;   /* infamous-recomp/stubs.cpp: last time the pause menu was built */
/* v195: set by the native pause-menu entries (stubs.cpp, script natives on the PPU thread): 1 = Settings, 2 = Quit Game */
volatile int g_uiov_request = 0;
volatile int g_uiov_pause_more = 0;   /* the title: our entries its pause list has no row for, as buttons beside Trophies (1 Quit Game, 2 Settings) */
int (*volatile g_uiov_pause_root_fn)(void) = NULL;   /* the title: 1 = the first page of its pause menu is on screen, the Trophies button goes there */
/* v243K: val/name 8 -> 12 (Language has 12 choices) */
/* local: 16 -> 24 (the stick rows have 21 steps) */
#define MI_MAXV 24
typedef struct { const char* key; const char* label; int restart; int n; const char* val[MI_MAXV]; const char* name[MI_MAXV]; int cur, saved; } MItem;
/* local: controller stick rows, read by cellPad.c (-1 = not set here) */
extern volatile int g_ui_pad_port_dz, g_ui_pad_dz_l, g_ui_pad_dz_r, g_ui_pad_cam_accel;
void ps3_pad_set_rumble(int on);   /* cellPad.c */
/* older autosaves kept (cellSaveData.c, -1 = not set here) */
extern volatile int g_ui_autosaves;
/* the keys F2 to F9 for testing (-1 = not set here, then TEST_KEYS, off when that is missing too) */
volatile int g_ui_test_keys = -1;
/* the keys F12, F10 and F1 shown for a moment when the game starts (-1 = not set here, then START_HINT, on when that is missing too) */
volatile int g_ui_start_hint = -1;
/* the cheats menu (-1 = not set here, then CHEATS, off when that is missing too) */
static volatile int s_ui_cheats = -1;
static int cheats_on(void)
{
    static int env = -1; if (env < 0) { const char* e = getenv("CHEATS"); env = e && *e == '1'; }
    return g_uiov_trainer && (s_ui_cheats >= 0 ? s_ui_cheats : env);
}
int ps3_test_keys(void)
{
    static int env = -1; if (env < 0) { const char* e = getenv("TEST_KEYS"); env = e && *e == '1'; }
    return g_ui_test_keys >= 0 ? g_ui_test_keys : env;
}
/* colour correction (rsx_colorfix.h, -1 = not set here) */
extern volatile int g_ui_color_bright, g_ui_color_contrast, g_ui_color_sat;
#define PCT21(a, b) { "0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100" }, \
    { a, "5%", "10%", "15%", "20%", "25%", "30%", "35%" b, "40%", "45%", "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100%" }
#define MOUSE24 { "10", "15", "20", "25", "30", "40", "50", "60", "70", "80", "90", "100", "110", "125", "150", "175", "200", "250", "300", "400", "500", "600", "800", "1000" }, \
                { "10%", "15%", "20%", "25%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%", "110%", "125%", "150%", "175%", "200%", "250%", "300%", "400%", "500%", "600%", "800%", "1000%" }
#define COLOR21 { "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100", "105", "110", "115", "120", "125", "130", "135", "140", "145", "150" }, \
    { "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100% (original)", "105%", "110%", "115%", "120%", "125%", "130%", "135%", "140%", "145%", "150%" }
static MItem s_mi[] = {
    { "FULLSCREEN",      "Display Mode",       0, 2, { "0", "1" }, { "Windowed", "Fullscreen" } },
    { "RES_SCALE",       "Resolution",         0, 5, { "1", "1.5", "2", "2.5", "3" }, { "720p", "1080p", "1440p", "1800p", "2160p (4K)" } },
    { "ASPECT_RATIO",    "Aspect Ratio (experimental)",       1, 7, { "5:4", "4:3", "3:2", "16:10", "16:9", "21:9", "32:9" }, { "5:4", "4:3", "3:2", "16:10", "16:9 (original)", "21:9", "32:9" } },
    { "UW_HUD",          "HUD Position",       0, 3, { "1", "2", "0" }, { "Centered", "Screen Edges", "Stretched" } },
    /* Anti-aliasing (FXAA / SMAA, built in) + separate NVIDIA DLSS and AMD FSR 3 rows (when built with those SDKs). */
    { "AA_MODE",         "Anti-Aliasing",      0, 5, { "off", "fxaa", "smaa_medium", "smaa_high", "smaa_ultra" },
                                                     { "Off", "FXAA", "SMAA Medium", "SMAA High", "SMAA Ultra" } },
#ifdef PS3RECOMP_NGX
    { "DLSS_UP",         "NVIDIA DLSS",        0, 5, { "off", "dlaa", "quality", "balanced", "performance" },
                                                     { "Off", "DLAA", "Quality", "Balanced", "Performance" } },
#else   /* issue 40: say where it is. The launcher finds the real row by its label (launch.rs), so this one must not end in the same words */
    { "DLSS_ADD",        "NVIDIA DLSS / DLAA", 0, 1, { "" }, { "Not installed" } },
#endif
#ifdef PS3RECOMP_FFX
    { "FSR_UP",          "AMD FSR 3 / 4",      0, 5, { "off", "native", "quality", "balanced", "performance" },
                                                     { "Off", "Native AA", "Quality", "Balanced", "Performance" } },
#else
    { "FSR_ADD",         "AMD FSR",            0, 1, { "" }, { "Not installed" } },
#endif
    { "PRESENT_VSYNC",   "VSync",              0, 2, { "0", "1" }, { "Off", "On" } },
    { "BACK_BUFFERS",    "Buffering",          0, 2, { "3", "2" }, { "Triple", "Double" } },
    { "UI_FPS_CAP",      "Frame Rate Limit",   0, 16, { "0", "240", "200", "180", "165", "144", "120", "100", "90", "82", "72", "60", "50", "45", "40", "30" },
                                                     { "Off", "240 FPS", "200 FPS", "180 FPS", "165 FPS", "144 FPS", "120 FPS", "100 FPS", "90 FPS", "82 FPS", "72 FPS", "60 FPS", "50 FPS", "45 FPS", "40 FPS", "30 FPS" } },   /* v209b: Auto removed; local: 72..240 added, stays a < > row (mi_slider) */
    { "COLOR_BRIGHT",    "Brightness",         0, 21, COLOR21 },
    { "COLOR_CONTRAST",  "Contrast",           0, 21, COLOR21 },
    { "COLOR_SAT",       "Saturation",         0, 21, COLOR21 },
    { "LOW_LATENCY",     "Low Latency",        0, 4, { "0", "1", "2", "3" }, { "Off", "On", "On + NVIDIA Reflex", "On + Reflex Boost" } },   /* rsx_reflex.h; the last two only where the driver has Reflex (menu_open) */
    { "MEM_FULL",        "Graphics Memory",    0, 2, { "0", "1" }, { "As Needed", "Reserved" } },   /* rsx_grow.h */
    { "KBM_GLYPHS",      "Button Prompts",     0, 3, { "1", "0", "2" }, { "Automatic", "Controller", "Keyboard & Mouse" } },
    /* local: our own button icons (rsx_padicons.h, tools/make_pad_icons.py), order = PAD_KIND_* in pad_sdl3.h */
    { "PAD_ICONS",       "Controller Icons",   0, 9, { "auto", "original", "ds3", "ds4", "ds5", "x360", "xone", "xser", "swpro" },
                                                     { "Automatic", "Original (PS3)", "DualShock 3", "DualShock 4", "DualSense", "Xbox 360", "Xbox One", "Xbox Series", "Switch Pro" } },
    { "PAD_CROSS",       "Black Cross Behind Buttons", 0, 2, { "0", "1" }, { "Hidden", "Shown (original)" } },
    { "PAD_SWAP_TRIGGERS", "Aim and Shoot",    0, 2, { "0", "1" }, { "L1 / R1 (original)", "L2 / R2 (triggers)" } },
    { "PAD_MOUSE_NATIVE", "Mouse Look",        0, 2, { "1", "0" }, { "Native", "Stick" } },
    { "PAD_MOUSE_LOOK",  "Mouse Speed",        0, 24, MOUSE24 },
    { "PAD_MOUSE_AIM",   "Aim Mouse Speed",    0, 24, MOUSE24 },
    { "PAD_MOUSE_INVERT_Y", "Invert Mouse Y",   0, 2, { "0", "1" }, { "Off", "On" } },
    { "PAD_MOUSE_FOLLOW", "Camera Follows Cole", 0, 2, { "1", "0" }, { "On (original)", "Off" } },
    { "AIM_DOT",         "Aiming Circle",      0, 2, { "0", "1" }, { "Circle (original)", "Small Dot" } },   /* rsx_padicons.h */
    { "PAD_RUN_DEFAULT", "Default Movement (Keyboard)", 0, 2, { "0", "1" }, { "Walk (Shift: Run)", "Run (Shift: Walk)" } },
    /* local: controller sticks (cellPad.c): the port's extra dead zone, the game's own dead zone per stick, camera turn acceleration */
    { "PAD_PORT_DZ",     "Extra Stick Dead Zone (port)", 0, 2, { "0", "1" }, { "Off", "On (24%)" } },
    { "PAD_DZ_RIGHT",    "Camera Stick Dead Zone", 0, 21, PCT21("0% (none)", " (original)") },
    { "PAD_DZ_LEFT",     "Move Stick Dead Zone",   0, 21, PCT21("0% (none)", " (original)") },
    { "PAD_CAM_ACCEL",   "Camera Acceleration",    0, 21, { "0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100" },
                                                           { "Off", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%", "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100% (original)" } },
    { "PAD_RUMBLE",      "Vibration",          0, 2, { "1", "0" }, { "On", "Off" } },
    { "SHADOWS",         "Shadows",            0, 2, { "1", "0" }, { "On", "Off" } },
    { "SHADOW_RES",      "Shadow Quality",     0, 3, { "1024", "2048", "4096" }, { "Original", "High", "Very High" } },
    { "SHADOW_DIST",     "Shadow Distance",    0, 4, { "1", "1.5", "2", "3" }, { "Original", "1.5x", "2x", "3x" } },
    { "AMBIENT_OCC",     "Ambient Occlusion",  0, 4, { "off", "low", "medium", "high" }, { "Off (original)", "Low", "Medium", "High" } },
    { "BOUNCE_LIGHT",    "Bounced Light",      0, 4, { "off", "low", "medium", "high" }, { "Off (original)", "Low", "Medium", "High" } },
    { "SUN_GLOW",        "Sun Glow",           0, 3, { "off", "low", "high" }, { "Off (original)", "Low", "High" } },
    { "DIST_BLUR",       "Distance Blur",      0, 3, { "game", "nohaze", "off" }, { "Original", "No Haze", "Off" } },
    { "DIST_FOG",        "Distance Fog",       0, 2, { "1", "0" }, { "On (original)", "Off" } },
    { "COLOR_FILTER",    "Colour Filter",      0, 2, { "1", "0" }, { "On (original)", "Off" } },
    { "FIRE_RES",        "Fire and Smoke",     0, 3, { "0", "1", "2" }, { "Original", "High", "Very High" } },
    { "BLOOM",           "Bloom",              0, 2, { "1", "0" }, { "On (original)", "Off" } },
    { "CUTSCENE_BARS",   "Cutscene Black Bars", 0, 2, { "1", "0" }, { "On (original)", "Off" } },
    { "TEX_ANISO",       "Texture Filtering",  0, 5, { "-1", "0", "4", "8", "16" }, { "Game Default", "Bilinear", "4x Anisotropic", "8x Anisotropic", "16x Anisotropic" } },
    { "TEX_MIPS",        "Mipmaps",            0, 2, { "1", "0" }, { "On", "Off" } },
    /* the port's detail distances, so far only launcher variables */
    { "LOD_CLASS_SCALE", "Detail Distance",    0, 6, { "1", "1.25", "1.5", "2", "2.5", "3" }, { "Original", "1.25x", "1.5x (default)", "2x", "2.5x", "3x" } },
    { "BLOCK_SLOTS",     "Detailed City Blocks", 0, 4, { "8", "10", "12", "16" }, { "8 (original)", "10", "12", "16" } },
#ifdef PS3RECOMP_DLSS
    { "MAP_ICONS",       "Map Icons",          0, 2, { "1", "0" }, { "Redrawn", "Original" } },   /* rsx_padicons.h */
    { "TV_PIP",          "TV Broadcasts",      0, 2, { "1", "0" }, { "Top Right Corner", "Only on TVs (original)" } },   /* rsx_tvpip.h */
    { "HIDE_LAST",       "Skip Covered Scenery", 0, 2, { "1", "0" }, { "On", "Off (original)" } },   /* ps3_hide.h */
#endif
    { "LOD_SHADOW_ORIG", "Detail Distance in Shadows", 0, 2, { "1", "0" }, { "Original", "Same as Picture" } },
    { "CAR_PARK_SCALE",  "Parked Car Distance", 0, 4, { "1", "1.5", "2", "3" }, { "Original", "1.5x", "2x", "3x" } },
    { "ANIM_LOD",        "Crowd Animation",    0, 2, { "0", "1" }, { "Every Frame", "Every 2nd Frame" } },
    { "ADAPT_LOD",       "Dynamic Detail",     0, 2, { "0", "1" }, { "Off", "Below 60 FPS" } },
#ifdef COMIC_SKIP_TEST
    { "CUTSCENE_SKIP",   "Skip Comics",        0, 2, { "1", "0" }, { "Hold Cross", "Off" } },   /* local: cutscene_skip.cpp */
#endif
    { "ROLL_SMOOTH",     "Forward Roll",       0, 2, { "1", "0" }, { "Smoothed", "Original" } },
    /* local: how often the game looks for something to grab or land on while Cole is in the air (main_native.cpp) */
    { "JUMP_HZ",         "Parkour Grab Search", 0, 6, { "0", "30", "45", "60", "90", "120" }, { "Every Frame", "30 per Second", "45 per Second", "60 per Second", "90 per Second", "120 per Second" } },
    /* local: skip the startup logo movie and the autosave notice (ppu_fs.cpp, cellMsgDialog.c; read at the next start) */
    { "SKIP_INTRO",      "Skip Intro Logos and Notice", 0, 2, { "0", "1" }, { "Off", "On" } },
    { "AUTOSAVES",       "Autosaves Kept",     0, 5, { "10", "0", "5", "25", "50" }, { "10", "Newest Only", "5", "25", "50" } },
    { "AUDIO_VOLUME",    "Master Volume",      0, 21, { "0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100" },
                                                      { "Muted", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%", "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100%" } },
    { "AUDIO_STEADY",    "Steady Sound",       0, 2, { "1", "0" }, { "On", "Off" } },   /* cellAudio.c audio_stretch_on */
    { "PHOTO_KEY",       "Photo Mode",         0, 6, { "F2", "F3", "F4", "F5", "F9", "off" }, { "F2", "F3", "F4", "F5", "F9", "Off" } },   /* rsx_ui_photo.h */
    { "CHEATS",          "Cheats",             0, 2, { "0", "1" }, { "Off", "On" } },   /* cheats_on */
    { "START_HINT",      "Key Hints at Start", 0, 2, { "1", "0" }, { "On", "Off" } },   /* hint_tick */
    { "TEST_KEYS",       "Test Keys (F2 to F9)", 0, 2, { "0", "1" }, { "Off", "On" } },
    /* v243K (from PR #25): game language (dialogue, subtitles, HUD); cellSysutil.c + infamous_lang.h read PS3_LANG */
    { "PS3_LANG",        "Language",           1, 12, { "english", "british", "french", "german", "italian", "spanish", "dutch", "polish", "portuguese", "russian", "korean", "chinese_t" },
                                                      { "English (US)", "English (UK)", "French", "German", "Italian", "Spanish", "Dutch", "Polish", "Portuguese", "Russian", "Korean (text)", "Chinese (text)" } },
    /* local: the Mods tab, filled by menu_init from the mods folder (rsx_picmods.h) */
#define MOD_ROW { "", "", 0, 2, { "1", "0" }, { "On", "Off" } }
#define MOD_ROW16 MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW
    MOD_ROW16, MOD_ROW16, MOD_ROW16, MOD_ROW16
};
#define MI_N ((int)(sizeof s_mi / sizeof s_mi[0]))
#define MOD_N 64                  /* PM_UNITS in rsx_picmods.h */
#define MOD_0 (MI_N - MOD_N)      /* first row of the Mods tab */
int rsx_pm_count(void); const char* rsx_pm_name(int i); const char* rsx_pm_envkey(int i); void rsx_pm_set(int i, int on);
int rsx_pm_info(int i, int* total, int* found, int* other); const char* rsx_pm_above(int i, int* n);
#define TP_MAX 128                /* the Trophies page: rows of trophies come after the settings' and Quit */
enum { MR_QUIT = MI_N, MR_TROPHY = MI_N + 1, MR_N = MR_TROPHY + TP_MAX };
static int s_menu_inited, s_menu_sel, s_menu_confirm, s_menu_csel, s_restart_note;
static ULONGLONG s_menu_t_open;
static unsigned s_menu_prev;
static float s_row_y0[MR_N], s_row_y1[MR_N], s_row_x0, s_row_x1, s_hint_r[4];
static int s_hint_on, s_menu_quitonly, s_menu_top, s_menu_follow; static ULONGLONG s_reset_ask;
static int s_pause_on;   /* the game's own pause menu is up: the cheat line stays off it */
static float s_cbtn[2][4];   /* v195: confirm buttons (mouse) */
/* The pages and what is on them, in order; a name starting with # is a heading. The order in s_mi[] is that of settings.ini. */
static const char* const s_tab_name[] = { "Display", "Graphics", "Controls", "Game", "Mods", "Trophies" };
#define TAB_N 5       /* the settings' tabs; Trophies is a page by itself, opened from the pause menu */
#define PAGE_N 6
enum { TAB_DISPLAY, TAB_GRAPHICS, TAB_CONTROLS, TAB_GAME, TAB_MODS, TAB_TROPHIES };
#define PAGE_ROWS 28
static const char* const s_page[PAGE_N][PAGE_ROWS] = {
    { "#Picture", "FULLSCREEN", "RES_SCALE", "ASPECT_RATIO", "UW_HUD", "AA_MODE", "DLSS_UP", "DLSS_ADD", "FSR_UP", "FSR_ADD",
      "#Speed", "UI_FPS_CAP", "PRESENT_VSYNC", "LOW_LATENCY", "BACK_BUFFERS", "MEM_FULL",
      "#Colour", "COLOR_BRIGHT", "COLOR_CONTRAST", "COLOR_SAT" },
    { "#Light and shadow", "SHADOWS", "SHADOW_RES", "SHADOW_DIST", "AMBIENT_OCC", "BOUNCE_LIGHT", "SUN_GLOW",
      "#City", "LOD_CLASS_SCALE", "BLOCK_SLOTS", "LOD_SHADOW_ORIG", "CAR_PARK_SCALE", "ANIM_LOD", "ADAPT_LOD", "HIDE_LAST",
      "#Textures", "TEX_ANISO", "TEX_MIPS", "MAP_ICONS",
      "#Effects", "FIRE_RES", "DIST_FOG", "DIST_BLUR", "BLOOM", "COLOR_FILTER", "CUTSCENE_BARS" },
    { "#Camera and aiming", "PAD_MOUSE_FOLLOW", "AIM_DOT",
      "#Controller", "PAD_ICONS", "PAD_CROSS", "PAD_SWAP_TRIGGERS", "PAD_RUMBLE", "PAD_DZ_RIGHT", "PAD_DZ_LEFT", "PAD_PORT_DZ", "PAD_CAM_ACCEL",
      "#Keyboard and mouse", "KBM_GLYPHS", "PAD_MOUSE_NATIVE", "PAD_MOUSE_LOOK", "PAD_MOUSE_AIM", "PAD_MOUSE_INVERT_Y", "PAD_RUN_DEFAULT" },
    { "#Game", "PS3_LANG", "AUDIO_VOLUME", "AUDIO_STEADY", "CUTSCENE_SKIP", "SKIP_INTRO", "AUTOSAVES", "TV_PIP", "ROLL_SMOOTH", "JUMP_HZ", "PHOTO_KEY", "CHEATS",
      "#Keys", "START_HINT", "TEST_KEYS", "#Leave" },
    { "#Picture mods" },
    { NULL },   /* trophies: menu_list */
};
static int s_menu_tab, s_tab_before; static int s_tp_on, s_pk_on; static float s_tp_r[4], s_pk_r[2][4];   /* s_pk_on: Quit Game / Settings beside it (g_uiov_pause_more), at s_pk_r */   /* s_tp_on: the pause menu shows the Trophies button, at s_tp_r */
static float s_tab_r[TAB_N][4];
static float s_trk_x0[MR_N], s_trk_x1[MR_N];   /* slider tracks of the last layout (0 = not a slider) */
static int mi_live_gfx(const char* k)   /* the graphics settings rsx_gfxset.h switches while the game runs */
{
    static const char* const g[] = { "RES_SCALE", "AA_MODE", "DLSS_UP", "FSR_UP", "SHADOWS", "SHADOW_RES", "SHADOW_DIST", "AMBIENT_OCC", "BOUNCE_LIGHT", "SUN_GLOW", "DIST_BLUR", "DIST_FOG", "COLOR_FILTER", "FIRE_RES", "BLOOM", "CUTSCENE_BARS", "TEX_ANISO", "TEX_MIPS", "BACK_BUFFERS" };
    for (int i = 0; i < (int)(sizeof g / sizeof g[0]); i++) if (!strcmp(k, g[i])) return 1;
    return 0;
}
static int mi_key_cur(const char* k)
{
    for (int i = 0; i < MOD_0; i++) if (!strcmp(s_mi[i].key, k)) return s_mi[i].cur;
    return 0;
}
static int mi_absent(const char* k) { return !strcmp(k, "DLSS_ADD") || !strcmp(k, "FSR_ADD"); }   /* only tells how to get it, no setting */
static int mi_disabled(int i)
{
    if (i < 0 || i >= MI_N) return 0;
    const char* k = s_mi[i].key;
    if (mi_absent(k)) return 1;
    if (!strcmp(k, "DLSS_UP")) return mi_key_cur("FSR_UP") != 0;
    if (!strcmp(k, "FSR_UP"))  return mi_key_cur("DLSS_UP") != 0;
    if (!strcmp(k, "AA_MODE")) return mi_key_cur("DLSS_UP") != 0 || mi_key_cur("FSR_UP") != 0;
    return 0;
}
int rsx_reflex_available(void); extern volatile int g_set_reflex;
static int mi_tab(int i)
{
    static signed char tab[MI_N]; static int done = 0;
    if (i >= MOD_0) return *s_mi[i].key ? TAB_MODS : -1;
    if (!done) {
        for (int k = 0; k < MOD_0; k++) { tab[k] = TAB_GAME;   /* a row nobody put on a page is not lost: see menu_list */
            for (int t = 0; t < TAB_N; t++) for (int r = 0; r < PAGE_ROWS && s_page[t][r]; r++) if (!strcmp(s_page[t][r], s_mi[k].key)) tab[k] = (signed char)t; }
        done = 1; }
    return tab[i];
}
static int mi_restart(int i)   /* resolution and upscaler wait for the next start while FSR frame generation runs */
{
    return s_mi[i].restart || ((!strcmp(s_mi[i].key, "RES_SCALE") || !strcmp(s_mi[i].key, "DLSS_UP") || !strcmp(s_mi[i].key, "FSR_UP") || !strcmp(s_mi[i].key, "BACK_BUFFERS")) && rsx_gfxset_fixed());
}
/* ---- the Trophies page: what is unlocked (newest first), then what is still to get. Nothing to change here ---- */
static int s_tp_got, s_tp_n; static char s_tp_head[2][40];
static int tp_get(int row, uiov_trophy* t)   /* row: MR_TROPHY + place in the title's list */
{
    const uiov_trophies_api* const a = g_uiov_trophies; memset(t, 0, sizeof *t);
    return a && row >= MR_TROPHY && row < MR_N && a->get(row - MR_TROPHY, t) && t->name && t->detail;
}
static void tp_date(const uiov_trophy* t, char* o, size_t cap, int clock)
{
    static const char* const mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    const time_t w = (time_t)t->when; const struct tm* const d = t->when ? localtime(&w) : NULL;
    if (!d) snprintf(o, cap, "Unlocked");
    else if (clock) snprintf(o, cap, "%d %s %d, %02d:%02d", d->tm_mday, mon[d->tm_mon], d->tm_year + 1900, d->tm_hour, d->tm_min);
    else snprintf(o, cap, "%d %s %d", d->tm_mday, mon[d->tm_mon], d->tm_year + 1900);
}
static const char* tp_grade(char g) { return g == 'G' ? "Gold" : g == 'S' ? "Silver" : "Bronze"; }
static const char* tp_help(int row)
{
    static char o[420]; uiov_trophy t;
    if (!tp_get(row, &t)) return "This game has no trophies here.";
    snprintf(o, sizeof o, "%s", t.hidden && !t.unlocked ? "A secret trophy. What it is for shows once you have it." : t.detail); return o;
}
/* a few lines under the list, for the selected row */
static const char* mi_help(int i)
{
    static const char* const h[][2] = {
        { "FULLSCREEN",      "F11 switches this too." },
        { "PS3_LANG",        "Speech, subtitles and menus. Changes the next time you start the game." },
        { "SKIP_INTRO",      "Goes straight to the title screen, from the next start on." },
        { "ROLL_SMOOTH",     "Smoothed: Cole no longer snaps upright at the end of a roll." },
        { "AUDIO_STEADY",    "When a big fight is too much for the processor, the sound plays a little slower instead of breaking up into a buzz. Nothing changes at other times." },
        { "PHOTO_KEY",       "Stops the world and lets you fly the camera, without the HUD, with filters and frames. This key opens it, or View + A on a controller (Select + Cross). Trophies stay on." },
        { "CHEATS",          "Adds the cheats menu: F10, or View + X on a controller (Select + Square). Off also ends the cheats that are on. Using a cheat turns trophies off until the next start." },
        { "START_HINT",      "Shows the keys or buttons for the menus for a few seconds when you start playing." },
        { "PAD_DZ_RIGHT",    "How far the camera stick has to move before it does something." },
        { "PAD_DZ_LEFT",     "How far the move stick has to move before it does something." },
        { "PAD_PORT_DZ",     "A second dead zone on top, for sticks that drift." },
        { "PAD_RUMBLE",      "Off stops the controller from vibrating at once." },
        { "PAD_CAM_ACCEL",   "How much the camera speeds up while you hold the stick to one side." },
        { "PAD_MOUSE_LOOK", "How far the view turns when you move the mouse." },
        { "PAD_RUN_DEFAULT", "What Cole does while you hold a direction key without Shift." },
        { "RES_SCALE",       "Output size of the picture. Costs GPU time only." },
        { "ASPECT_RATIO",    "Some scenes may look wrong. Wider shows more at the sides, higher more above and below." },
        { "UW_HUD",          "Where health, map and texts go when Aspect Ratio is not 16:9." },
        { "AA_MODE",         "Post-process anti-aliasing for any GPU. FXAA is fastest; SMAA is sharper with no ghosting." },
        { "DLSS_UP",         "DLAA or upscaling for NVIDIA RTX cards. Locks Anti-Aliasing and FSR while active." },
        { "FSR_UP",          "Native AA or upscaling for any modern GPU. Locks Anti-Aliasing and DLSS while active." },
        { "PRESENT_VSYNC",   "Waits for the screen: no torn pictures, but never faster than its refresh rate." },
        { "BACK_BUFFERS",    "Double can be a little more responsive with VSync on; triple is usually smoother." },
        { "UI_FPS_CAP",      "Highest frame rate. A limit saves power and heat." },
        { "LOW_LATENCY",     "Starts each frame as late as possible, so the picture follows the controller sooner. Helps most without a frame rate limit when the GPU is the bottleneck." },
        { "MEM_FULL",        "As Needed takes memory when a scene needs it; the first time in a heavy place that can stutter for a moment. Reserved takes enough for the heaviest places at once and keeps it." },
        { "COLOR_BRIGHT",    "Makes midtones brighter or darker while keeping black and white in place." },
        { "COLOR_CONTRAST",  "Strengthens or softens the difference between dark and bright areas." },
        { "COLOR_SAT",       "Makes colours stronger or more muted." },
        { "SHADOWS",         "Off puts everything in full light. Only for comparing or very weak GPUs." },
        { "SHADOW_RES",      "Finer shadows: thin things like power lines keep theirs. Costs GPU time." },
        { "SHADOW_DIST",     "Sharper shadows reach further out. The nearer ones get coarser by the same factor, so raise Shadow Quality too. Costs CPU time." },
        { "AMBIENT_OCC",     "Soft shade in corners and where things touch. High is finest and costs the most graphics card time." },
        { "BOUNCE_LIGHT",    "Lit things and signs cast their colour on what is near them. Looks best with Ambient Occlusion. Costs graphics card time." },
        { "SUN_GLOW",        "The sky shines past the edges of buildings when you look towards the sun. Costs a little graphics card time." },
        { "DIST_BLUR",       "No Haze keeps the far blur but not the glow it puts around nearer things. Off shows the distance sharp, objects popping in too." },
        { "DIST_FOG",        "Off shows the far city clearly. You also see where it ends: objects popping in and a hard line on the water." },
        { "COLOR_FILTER",    "Off keeps full colour instead of the washed-out look, which grows stronger with distance." },
        { "FIRE_RES",        "How finely fire, smoke and explosions are drawn. Original looks blocky above 720p. Very High costs graphics card time close to big fires." },
        { "BLOOM",           "Off removes the glow around lamps, signs and other bright things. The night looks cleaner, above all on OLED screens." },
        { "CUTSCENE_BARS",   "Off removes the black strips at the top and bottom of cutscenes. You may see things that were meant to be hidden." },
        { "TEX_ANISO",       "Sharper ground and walls seen at a flat angle." },
        { "TEX_MIPS",        "Off = distant surfaces shimmer. Only for comparing." },
        { "LOD_CLASS_SCALE", "How far away things keep their full detail, within the city blocks loaded in detail (see Detailed City Blocks). Costs CPU time." },
        { "BLOCK_SLOTS",     "How many city blocks around you are loaded in full. The others are blurry stand-ins. Best with Detail Distance 2x or more. Costs CPU time, most of all high up." },
        { "MAP_ICONS",       "The symbols on the map and minimap. Redrawn: sharper above 720p, the same look. At 720p the game's own are always used." },
        { "TV_PIP",          "Story broadcasts (news and TV Jacker) play in the top right corner with normal sound while they run on a TV nearby. Ads and cartoons stay on the TVs." },
        { "HIDE_LAST",       "Scenery that stands fully behind buildings is not drawn. Saves CPU time." },
        { "LOD_SHADOW_ORIG", "Same as Picture: shadows are cast by the detailed models as far out as you see them. Costs CPU time." },
        { "CAR_PARK_SCALE",  "How far away parked cars appear and vanish." },
        { "ANIM_LOD",        "Every 2nd Frame: simple characters move at half the frame rate. Saves CPU time." },
        { "KBM_GLYPHS",      "Which buttons the game's prompts show. Automatic follows what you used last." },
        { "PAD_ICONS",       "The look of the controller buttons. Automatic follows the controller in use. Drawn for this version, not official icons. Button mods (Mods tab) are prioritized." },
        { "PAD_CROSS",       "The faint black cross behind the four buttons while you play. Always shown with the Original (PS3) icons." },
        { "PAD_SWAP_TRIGGERS", "Triggers aim and shoot; what they did moves to L1 and R1. The button pictures follow. Controller only." },
        { "PAD_MOUSE_NATIVE", "Native: the view follows your hand exactly. Stick: the mouse works like a controller stick." },
        { "PAD_MOUSE_AIM", "The same while you aim." },
        { "PAD_MOUSE_INVERT_Y", "Move the mouse up to look down." },
        { "PAD_MOUSE_FOLLOW", "The view turns back by itself while Cole moves and after aiming. Off: it stays where you left it. Mouse: needs Native mouse look." },
        { "AIM_DOT",         "What you see in the middle while you aim." },
        { "JUMP_HZ",         "How often the game looks for something to grab or land on while Cole is in the air. Fewer searches save CPU time in jumps. The PS3 did it about 30 times a second." },
        { "ADAPT_LOD",       "Brings the detail distance down towards the original while the game runs below 60 FPS." },
        { "TEST_KEYS",       "Extra keys for finding problems in the game. Leave this off to play." },
        { "AUTOSAVES",       "How many older autosaves you can go back to in Load Game." },
        { "AUDIO_VOLUME",    "Overall game volume." },
    };
    if (s_menu_tab == TAB_MODS && (i < MOD_0 || i >= MI_N))
        return *s_mi[MOD_0].key ? "" : "No picture mods found. Put a mod's folder into the mods folder of your game and start it again.";
    if (s_menu_tab == TAB_TROPHIES) return tp_help(i);
    if (i == MR_QUIT) return "Closes the game. Asks first.";
    if (i < 0 || i >= MI_N) return "";
    if (i >= MOD_0) {
        static char t[320]; int n = 0, f = 0, o = 0, c = 0;
        if (!rsx_pm_info(i - MOD_0, &n, &f, &o)) return "Looking for the pictures this mod replaces ...";
        n -= o;   /* for files this version of the game does not have */
        const char* up = rsx_pm_above(i - MOD_0, &c);
        if (up) snprintf(t, sizeof t, "%s hidden by \"%s\", which is higher in the list and also on.", f == 1 ? "Its picture is" : c >= f ? "All its pictures are" : "Some of its pictures are", up);
        else if (f >= n) snprintf(t, sizeof t, "Replaces %d picture%s. With two mods for the same picture the upper one counts.", f, f == 1 ? "" : "s");
        else snprintf(t, sizeof t, "Replaces %d of the mod's %d pictures; the others were not recognised.", f, n);
        return t;
    }
    if (mi_disabled(i)) {
        if (!strcmp(s_mi[i].key, "DLSS_ADD")) return "For NVIDIA RTX cards. Add it in the Restrike launcher under Settings > Display, or tick it in RecompLauncher's setup.";
        if (!strcmp(s_mi[i].key, "FSR_ADD"))  return "For any modern card. Add it in the Restrike launcher under Settings > Display, or tick it in RecompLauncher's setup.";
        if (!strcmp(s_mi[i].key, "DLSS_UP")) return "Turn off AMD FSR to enable NVIDIA DLSS.";
        if (!strcmp(s_mi[i].key, "FSR_UP"))  return "Turn off NVIDIA DLSS to enable AMD FSR.";
        return "Disabled while DLSS or FSR is on (they include their own anti-aliasing).";
    }
    for (int k = 0; k < (int)(sizeof h / sizeof h[0]); k++) if (!strcmp(s_mi[i].key, h[k][0])) return h[k][1];
    return "";
}
/* the text of the row's value: Automatic also says which controller it found; a button mod that is on is named, because it counts first */
static const char* mi_shown(int i)
{
    const MItem* m = &s_mi[i]; static char t[64]; const char* a;
    if (strcmp(m->key, "PAD_ICONS")) return m->name[m->cur];
    if (rsx_pi_mod()) { snprintf(t, sizeof t, "%s (mod in use)", m->name[m->cur]); return t; }
    if (m->cur != 0 || !(a = rsx_pi_auto())) return m->name[m->cur];
    snprintf(t, sizeof t, "Automatic (%s)", a); return t;
}
static int mi_slider(int i) { return i >= 0 && i < MI_N && s_mi[i].n >= 11 && strcmp(s_mi[i].key, "UI_FPS_CAP") && strcmp(s_mi[i].key, "PS3_LANG"); }
/* the current page: rows, and headings (r = -1) */
typedef struct { int r; const char* head; } MRow;
#define MR_MAX (MI_N + 8 + TP_MAX)
static int mi_find(const char* k) { for (int i = 0; i < MOD_0; i++) if (!strcmp(s_mi[i].key, k)) return i; return -1; }
static int tp_list(MRow* o)
{
    const uiov_trophies_api* const a = g_uiov_trophies; int all = a ? a->count() : 0; if (all > TP_MAX) all = TP_MAX;
    int got[TP_MAX], ng = 0, n = 0; unsigned long long at[TP_MAX]; char open[TP_MAX]; uiov_trophy t; s_tp_n = 0;
    for (int i = 0; i < all; i++) {
        open[i] = 0; if (!tp_get(MR_TROPHY + i, &t)) continue;
        s_tp_n++; if (!t.unlocked) { open[i] = 1; continue; }
        int k = ng++; while (k > 0 && at[k - 1] < t.when) { at[k] = at[k - 1]; got[k] = got[k - 1]; k--; }
        at[k] = t.when; got[k] = i;
    }
    s_tp_got = ng;
    snprintf(s_tp_head[0], sizeof s_tp_head[0], "Unlocked (%d of %d)", ng, s_tp_n); snprintf(s_tp_head[1], sizeof s_tp_head[1], "Still to get (%d)", s_tp_n - ng);
    if (ng) { o[n].r = -1; o[n++].head = s_tp_head[0]; for (int i = 0; i < ng; i++) { o[n].r = MR_TROPHY + got[i]; o[n++].head = NULL; } }
    if (ng < s_tp_n) { o[n].r = -1; o[n++].head = s_tp_head[1]; for (int i = 0; i < all; i++) if (open[i]) { o[n].r = MR_TROPHY + i; o[n++].head = NULL; } }
    return n;
}
static int menu_list(MRow* o)
{
    int n = 0; char seen[MI_N]; memset(seen, 0, sizeof seen);
    const char* const* pg = s_page[s_menu_tab];
    for (int k = 0; k < PAGE_ROWS && pg[k]; k++) {
        if (*pg[k] == '#') {
            if (!strcmp(pg[k], "#Leave")) for (int i = 0; i < MOD_0; i++) if (mi_tab(i) == TAB_GAME && !seen[i]) { o[n].r = i; o[n++].head = NULL; }   /* on no page */
            o[n].r = -1; o[n++].head = pg[k] + 1; if (!strcmp(pg[k], "#Leave")) { o[n].r = MR_QUIT; o[n++].head = NULL; }
        } else { const int i = mi_find(pg[k]); if (i >= 0) { seen[i] = 1; o[n].r = i; o[n++].head = NULL; } }
    }
    if (s_menu_tab == TAB_MODS) for (int i = MOD_0; i < MI_N; i++) if (*s_mi[i].key) { o[n].r = i; o[n++].head = NULL; }
    if (s_menu_tab == TAB_TROPHIES) n = tp_list(o);
    return n;
}
static int menu_rows(int* out) { MRow l[MR_MAX]; const int m = menu_list(l); int n = 0; for (int i = 0; i < m; i++) if (l[i].r >= 0) out[n++] = l[i].r; return n; }
static void menu_set_tab(int t)
{
    s_menu_tab = t == TAB_TROPHIES ? t : (t + TAB_N) % TAB_N; s_menu_top = 0; s_menu_follow = 1; s_reset_ask = 0;
    int rows[MR_N]; s_menu_sel = menu_rows(rows) ? rows[0] : -1;
}
static int mi_match(const MItem* m, const char* v)
{
    if (!v || !*v) return -1;
    for (int i = 0; i < m->n; i++) {
        if (!strcmp(m->val[i], v)) return i;
        if ((strstr(m->key, "_SCALE") || !strcmp(m->key, "SHADOW_DIST")) && fabs(atof(m->val[i]) - atof(v)) < 0.01) return i;
    }
    return -1;
}
static void menu_apply(int i, HWND hwnd)
{
    const MItem* m = &s_mi[i]; const char* v = m->val[m->cur];
    if (!*m->key) return;
    _putenv_s(m->key, v);
    if (i >= MOD_0) { rsx_pm_set(i - MOD_0, atoi(v)); return; }
    if (!strcmp(m->key, "FULLSCREEN")) {
        /* local: never for the hidden bench window (PS3_WINDOW_HIDDEN): F11 shows the window */
        const char* hid = getenv("PS3_WINDOW_HIDDEN");
        if (hwnd && !(hid && *hid && *hid != '0') && (atoi(v) != 0) != (g_win_fullscreen != 0)) PostMessageA(hwnd, WM_KEYDOWN, VK_F11, 0);
    }
    else if (!strcmp(m->key, "PRESENT_VSYNC")) g_set_vsync = atoi(v);
    else if (!strcmp(m->key, "UI_FPS_CAP")) g_ui_fps_cap = atoi(v);
    else if (!strcmp(m->key, "UW_HUD")) g_ui_uw_hud = atoi(v);
    else if (!strcmp(m->key, "LOW_LATENCY")) g_set_reflex = atoi(v) > 0 ? atoi(v) + 3 : 0;   /* 4 ours, 5 + Reflex, 6 + boost */
    else if (!strcmp(m->key, "CUTSCENE_SKIP")) g_ui_comic_skip = atoi(v);
    else if (!strcmp(m->key, "KBM_GLYPHS")) g_ui_kbm_glyphs = atoi(v);
    else if (!strcmp(m->key, "PAD_ICONS")) g_ui_pad_icons = m->cur;
    else if (!strcmp(m->key, "PAD_CROSS")) g_ui_pad_cross = atoi(v);
    else if (!strcmp(m->key, "PAD_SWAP_TRIGGERS")) g_ui_pad_swap = atoi(v);
    else if (!strcmp(m->key, "PAD_MOUSE_NATIVE")) g_ui_mouse_native = atoi(v);
    else if (!strcmp(m->key, "AIM_DOT")) g_ui_aim_dot = atoi(v);
    else if (!strcmp(m->key, "MAP_ICONS")) g_ui_map_icons = atoi(v);
    else if (!strcmp(m->key, "TV_PIP")) g_ui_tv_pip = atoi(v);
    else if (!strcmp(m->key, "PAD_MOUSE_LOOK")) g_ui_mouse_look = atoi(v);
    else if (!strcmp(m->key, "PAD_MOUSE_AIM")) g_ui_mouse_aim = atoi(v);
    else if (!strcmp(m->key, "PAD_MOUSE_INVERT_Y")) g_ui_mouse_invert_y = atoi(v);
    else if (!strcmp(m->key, "PAD_MOUSE_FOLLOW")) g_ui_mouse_follow = atoi(v);
    else if (!strcmp(m->key, "PAD_RUN_DEFAULT")) g_ui_run_default = atoi(v);
    else if (!strcmp(m->key, "PAD_PORT_DZ")) g_ui_pad_port_dz = atoi(v);
    else if (!strcmp(m->key, "PAD_DZ_RIGHT")) g_ui_pad_dz_r = atoi(v);
    else if (!strcmp(m->key, "PAD_DZ_LEFT")) g_ui_pad_dz_l = atoi(v);
    else if (!strcmp(m->key, "PAD_CAM_ACCEL")) g_ui_pad_cam_accel = atoi(v);
    else if (!strcmp(m->key, "PAD_RUMBLE")) ps3_pad_set_rumble(atoi(v));
    else if (!strcmp(m->key, "ROLL_SMOOTH")) g_set_roll_smooth = atoi(v);
    else if (!strcmp(m->key, "LOD_CLASS_SCALE")) { g_set_lod_class = (float)atof(v); rsx_grow_settings(); }
    else if (!strcmp(m->key, "BLOCK_SLOTS")) { extern int blocks_set(int n); blocks_set(atoi(v)); rsx_grow_settings(); }   /* infamous-recomp/main_blocks.h */
    else if (!strcmp(m->key, "MEM_FULL")) rsx_grow_settings();
#ifdef PS3RECOMP_DLSS
    else if (!strcmp(m->key, "HIDE_LAST")) { extern void ps3_hide_set(int on); ps3_hide_set(atoi(v)); }
#endif
    else if (!strcmp(m->key, "LOD_SHADOW_ORIG")) g_set_lod_shadow = atoi(v);
    else if (!strcmp(m->key, "CAR_PARK_SCALE")) g_set_car_park = (float)atof(v);
    else if (!strcmp(m->key, "ANIM_LOD")) g_set_anim_lod = atoi(v);
    else if (!strcmp(m->key, "JUMP_HZ")) g_set_jump_hz = atoi(v);
    else if (!strcmp(m->key, "ADAPT_LOD")) g_set_adapt_lod = atoi(v);
    else if (!strcmp(m->key, "AUTOSAVES")) g_ui_autosaves = atoi(v);
    else if (!strcmp(m->key, "CHEATS")) { const int on = atoi(v), was = cheats_on(); s_ui_cheats = on; if (was && !on && g_uiov_trainer->reset) g_uiov_trainer->reset(); }
    else if (!strcmp(m->key, "PHOTO_KEY")) { extern volatile int g_photo_key_set; g_photo_key_set = m->cur + 1; }
    else if (!strcmp(m->key, "START_HINT")) g_ui_start_hint = atoi(v);
    else if (!strcmp(m->key, "TEST_KEYS")) g_ui_test_keys = atoi(v);
    else if (!strcmp(m->key, "AUDIO_VOLUME")) g_ui_audio_volume = atoi(v);
    else if (!strcmp(m->key, "AUDIO_STEADY")) { extern volatile int g_ui_audio_steady; g_ui_audio_steady = atoi(v); }
    else if (!strcmp(m->key, "COLOR_BRIGHT")) g_ui_color_bright = atoi(v);
    else if (!strcmp(m->key, "COLOR_CONTRAST")) g_ui_color_contrast = atoi(v);
    else if (!strcmp(m->key, "COLOR_SAT")) g_ui_color_sat = atoi(v);
    else if (mi_live_gfx(m->key)) { rsx_gfxset(m->key, v, 0); if (!strcmp(m->key, "SHADOW_DIST")) rsx_grow_settings(); }
}
static unsigned char s_mi_own[MI_N];   /* set to something the list does not have: shown as the default, left alone until changed */
static const char* settings_path(void) { const char* e = getenv("SETTINGS_FILE"); return e && *e ? e : "settings.ini"; }   /* SETTINGS_FILE: benches */
static void menu_save(void)
{
    FILE* f = fopen(settings_path(), "w");
    if (!f) { fprintf(stderr, "[settings] could not write settings.ini\n"); return; }
    fprintf(f, "; inFamous recomp settings (written by the in-game Settings menu, pause menu > Settings). Loaded at startup; overrides the launcher.\n");
    for (int i = 0; i < MI_N; i++) { if (!*s_mi[i].key || mi_absent(s_mi[i].key)) continue;
        const char* own = s_mi_own[i] ? getenv(s_mi[i].key) : NULL;
        fprintf(f, "%s=%s\n", s_mi[i].key, own && *own ? own : s_mi[i].val[s_mi[i].cur]); }
    fclose(f);
    fprintf(stderr, "[settings] saved settings.ini\n");
}
static int mi_default(int i)   /* the built-in default's index */
{
    const char* k = s_mi[i].key;
    if (!strcmp(k, "PAD_MOUSE_LOOK") || !strcmp(k, "PAD_MOUSE_AIM")) return 11;   /* 100% */
    if (!strcmp(k, "FULLSCREEN")) return 1;   /* local: fullscreen by default */
    if (!strcmp(k, "PAD_DZ_RIGHT") || !strcmp(k, "PAD_DZ_LEFT")) return 7;   /* 35 %, the game's own */
    if (!strcmp(k, "ASPECT_RATIO")) return 4;   /* 16:9 */
    if (!strcmp(k, "FIRE_RES")) return 1;   /* High */
    if (!strcmp(k, "LOD_CLASS_SCALE")) return 2;   /* 1.5x, as the launcher sets it */
    if (!strcmp(k, "AUDIO_VOLUME")) return 20;   /* 100% by default */
    if (!strcmp(k, "COLOR_BRIGHT") || !strcmp(k, "COLOR_CONTRAST") || !strcmp(k, "COLOR_SAT")) return 10;   /* 100% (original); by name: COLOR_FILTER is On / Off */
    return 0;
}
static void menu_init(HWND hwnd)
{
    s_menu_inited = 1;
    for (int i = 0, n = rsx_pm_count(); i < n && i < MOD_N; i++) { s_mi[MOD_0 + i].key = rsx_pm_envkey(i); s_mi[MOD_0 + i].label = rsx_pm_name(i); }
    for (int i = 0; i < MI_N; i++) {
        MItem* m = &s_mi[i];
        if (!*m->key) continue;
        const char* const ev = getenv(m->key);
        int k = mi_match(m, ev);
        s_mi_own[i] = k < 0 && ((ev && *ev) || mi_live_gfx(m->key) || mi_tab(i) == TAB_GRAPHICS);   /* also: not set at all -- the graphics start as they are */
        if (k < 0) k = mi_default(i);   /* not set: show the built-in default */
        if (k >= m->n) k = 0;   /* a default the row does not have must never be drawn (there is no name for it) */
        m->cur = m->saved = k;
    }
    /* live settings from settings.ini take effect now (restart ones were read at startup) */
    { FILE* f = fopen(settings_path(), "r");
      if (f) { fclose(f);
          for (int i = 0; i < MI_N; i++) if (!s_mi[i].restart && !(s_mi_own[i] && (mi_live_gfx(s_mi[i].key) || mi_tab(i) == TAB_GRAPHICS))) menu_apply(i, hwnd); }
      else for (int i = 0; i < MI_N; i++) if (!strcmp(s_mi[i].key, "FULLSCREEN")) menu_apply(i, hwnd); }   /* local: the default applies too */
}
volatile char g_menu_cmd[96]; volatile int g_menu_cmd_req = 0;   /* MEMCMD "menu open|close|tab <n>|<KEY>=<value>" (cellPad.c): benches */
static void menu_open(void)
{
    if (!rsx_reflex_available()) for (int i = 0; i < MI_N; i++) if (!strcmp(s_mi[i].key, "LOW_LATENCY")) { s_mi[i].n = 2; if (s_mi[i].cur > 1) s_mi[i].cur = 1; }
    s_menu_open = 1; g_uiov_menu_open = 1; menu_set_tab(s_menu_tab); s_menu_confirm = 0; s_menu_t_open = GetTickCount64();
    s_menu_prev = 0xFFFFFFFFu;
    fprintf(stderr, "[settings] menu open\n");
}
static void menu_open_trophies(void) { s_tab_before = s_menu_tab; s_menu_tab = TAB_TROPHIES; menu_open(); }
static void menu_close(void)
{
    if (s_menu_tab == TAB_TROPHIES) menu_set_tab(s_tab_before);
    s_menu_open = 0; g_uiov_menu_open = 0; s_menu_close_ms = GetTickCount64(); s_menu_need_clear = 1; s_menu_quitonly = 0; s_reset_ask = 0;
    int dirty = 0; for (int i = 0; i < MI_N; i++) if (s_mi[i].cur != s_mi[i].saved) dirty = 1;
    if (dirty) { menu_save(); for (int i = 0; i < MI_N; i++) s_mi[i].saved = s_mi[i].cur; }
    fprintf(stderr, "[settings] menu closed\n");
}
static void menu_change(int i, int d, HWND hwnd);
/* local: Reset to Defaults -- the current tab's settings go back to their built-in defaults */
static void menu_reset_tab(HWND hwnd)
{
    for (int i = MI_N - 1; i >= 0; i--) if (mi_tab(i) == s_menu_tab) {
        const int k = mi_default(i);
        if (s_mi[i].cur != k) menu_change(i, k - s_mi[i].cur, hwnd);
    }
    fprintf(stderr, "[settings] %s tab reset to defaults\n", s_tab_name[s_menu_tab]);
}
static void menu_change(int i, int d, HWND hwnd)
{
    if (mi_disabled(i)) return;
    MItem* m = &s_mi[i];
    const int was = m->cur;
    if (mi_slider(i)) { m->cur += d; if (m->cur < 0) m->cur = 0; if (m->cur >= m->n) m->cur = m->n - 1; }   /* local: sliders stop at the ends */
    else m->cur = (m->cur + d + m->n) % m->n;
    if (m->cur == was) return;
    s_mi_own[i] = 0;
    menu_apply(i, hwnd);
    if (mi_restart(i)) s_restart_note = 1;
    fprintf(stderr, "[settings] %s = %s%s\n", m->key, m->val[m->cur], mi_restart(i) ? " (after restart)" : "");
}
/* R, twice: this page back to the defaults */
static void menu_ask_reset(HWND hwnd)
{
    const ULONGLONG now = GetTickCount64(); int rows[MR_N];
    if (s_menu_tab == TAB_TROPHIES || !menu_rows(rows)) return;
    if (s_reset_ask && now - s_reset_ask < 4000) { menu_reset_tab(hwnd); s_reset_ask = 0; } else s_reset_ask = now;
}
/* virtual-px mouse position; 0 if the cursor is not over the game window */
static int mouse_virt(HWND hwnd, unsigned bbw, unsigned bbh, float* vx, float* vy)
{
    POINT pt; RECT rc;
    if (!hwnd || GetForegroundWindow() != hwnd || !GetCursorPos(&pt) || !ScreenToClient(view_of(hwnd), &pt) || !GetClientRect(view_of(hwnd), &rc) || rc.bottom <= 0) return 0;
    if (pt.x < 0 || pt.y < 0 || pt.x >= rc.right || pt.y >= rc.bottom) return 0;
    *vx = pt.x * (UIOV_VW_H / (float)rc.bottom) * ((float)rc.bottom / rc.right) * ((float)bbw / bbh);
    *vy = pt.y * (UIOV_VW_H / (float)rc.bottom);
    return 1;
}
#include "rsx_ui_panel.h"
/* returns 1 when the menu (or the hint) wants to draw this frame */
static int menu_tick(HWND hwnd, unsigned bbw, unsigned bbh)
{
    ULONGLONG now = GetTickCount64();
    if (!s_menu_inited) menu_init(hwnd);
    const int fg = hwnd && GetForegroundWindow() == hwnd;
    static int f10_was, sel_was, lb_was, rb_was;
    const int f10 = fg && (GetAsyncKeyState(VK_F12) & 0x8000);   /* local: F12 opens and closes it during play; otherwise from the pause menu (g_uiov_request). F10 = trainer page */
    if (g_menu_cmd_req) {   /* benches */
        char c[96]; memcpy(c, (const char*)g_menu_cmd, sizeof c); c[95] = 0; g_menu_cmd_req = 0;
        if (!strcmp(c, "open")) { if (!s_menu_open && !D.active) { s_menu_tab = TAB_GRAPHICS; menu_open(); } }
        else if (!strcmp(c, "pause")) g_uiov_request = 1;
        else if (!strcmp(c, "trophies")) { if (!s_menu_open && !D.active) menu_open_trophies(); }
        else if (!strcmp(c, "rec")) { extern volatile int g_rec_req; g_rec_req = 1; }
        else if (!strcmp(c, "close")) { if (s_menu_open) menu_close(); }
        else if (!strncmp(c, "tab ", 4)) menu_set_tab(atoi(c + 4));
        else if (!strncmp(c, "fps ", 4)) { extern volatile int g_uiov_show_fps; g_uiov_show_fps = atoi(c + 4) % 3; }
        else if (strchr(c, '=')) { char* v = strchr(c, '='); *v++ = 0;
            for (int i = 0; i < MI_N; i++) if (!strcmp(s_mi[i].key, c)) { const int k = mi_match(&s_mi[i], v);
                if (k >= 0) { s_menu_sel = i; s_menu_follow = 1; if (k != s_mi[i].cur) menu_change(i, k - s_mi[i].cur, hwnd); } } }
        fprintf(stderr, "[settings] bench: %s\n", c);
    }
    const int paused = g_uiov_paused_fn ? g_uiov_paused_fn() : 0;
    if (!s_menu_open) {
        if (f10 && !f10_was) s_in_pad = 0;
        int open = ((f10 && !f10_was) || (s_chord & CH_MENU)) && !s_tr_open;
        /* v195: the pause menu's own "Settings" / "Quit Game" entries (native, stubs.cpp) ask for us */
        const int req = g_uiov_request;
        if (req) { g_uiov_request = 0; if (!D.active) open = req; }
        /* v195: the old "F10 / Back" hint is gone (UI_PAUSE_HINT=1 brings it back) */
        static int hint_env = -1;
        if (hint_env < 0) { const char* e = getenv("UI_PAUSE_HINT"); hint_env = e && *e == '1'; }
        s_hint_on = hint_env && paused && !D.active;
        /* Is this the real pause menu? "paused" (world clock stopped) is also true
         * in cutscenes, so it only counts if the pause menu was built shortly before or during this pause. */
        { static int was_paused; static ULONGLONG t_pause;
          if (paused && !was_paused) t_pause = now;
          was_paused = paused;
          const ULONGLONG built = g_pause_menu_built_ms;
          s_pause_on = paused && built && built + 2000 >= t_pause && !D.active && !g_fs_cutscene_open; }
        {   /* the Trophies button of the pause menu: Triangle / Y, T, or a click. What was held when it appeared does not count */
            static int was = 1;
            s_tp_on = !open && paused && !D.active && !g_fs_cutscene_open && g_uiov_pause_root_fn && g_uiov_pause_root_fn() &&
                      g_uiov_trophies && g_uiov_trophies->count() > 0;
            if (!s_tp_on) was = 1;
            else {
                const int pad = (read_input(hwnd) & IN_RESET) && ui_pad(), key = fg && (GetAsyncKeyState('T') & 0x8000); float vx, vy;
                int now_ = pad || key;
                if (!now_ && fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) now_ = was || (mouse_virt(hwnd, bbw, bbh, &vx, &vy) &&
                    vx >= s_tp_r[0] && vx <= s_tp_r[2] && vy >= s_tp_r[1] && vy <= s_tp_r[3]) ? 1 : 0;
                if (now_ && !was) { if (key) s_in_pad = 0; was = 1; s_tp_on = 0; f10_was = f10; menu_open_trophies(); s_chord = 0; }
                was = now_;
            }
        }
        {   /* beside it, when the game's own entries fill the list: Quit Game (Square / X, Q, a click) and Settings (F12 above, View alone, a click) */
            static int qwas = 1, cwas = 1, vwas = 1, sc = -1;
            if (sc < 0) { const char* e = getenv("PAD_SHORTCUTS"); sc = !(e && *e == '0'); }   /* without the shortcuts nobody reports View alone */
            s_pk_on = !open && !s_menu_open && paused && !D.active && !g_fs_cutscene_open && g_uiov_pause_root_fn && g_uiov_pause_root_fn() ? g_uiov_pause_more : 0;
            if (!s_pk_on) qwas = cwas = vwas = 1;
            else {
                const unsigned in = read_input(hwnd); const int view = !sc && (in & IN_SELECT);
                const int pad = (in & IN_SIDE) && ui_pad(), key = fg && (GetAsyncKeyState('Q') & 0x8000), q = pad || key;
                const int click = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000); int hit = -1; float vx, vy;
                if (click && !cwas && mouse_virt(hwnd, bbw, bbh, &vx, &vy))
                    for (int i = 0; i < 2; i++) if ((s_pk_on & (1 << i)) && vx >= s_pk_r[i][0] && vx <= s_pk_r[i][2] && vy >= s_pk_r[i][1] && vy <= s_pk_r[i][3]) hit = i;
                if ((s_pk_on & 1) && ((q && !qwas) || hit == 0)) { if (key) s_in_pad = 0; open = 2; }
                else if ((s_pk_on & 2) && ((s_chord & CH_TAP) || (view && !vwas) || hit == 1)) open = 1;
                qwas = q; cwas = click; vwas = view;
                if (open) { s_tp_on = s_pk_on = 0; qwas = cwas = vwas = 1; }
            }
        }
        if (s_menu_open) { }
        else if (s_hint_on) {
            unsigned in = read_input(hwnd);   /* only polled while paused (XInput on empty slots is slow) */
            if ((in & IN_SELECT) && !sel_was) open = 1;
            sel_was = (in & IN_SELECT) != 0;
            const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
            float vx, vy;
            if (lb && !lb_was && mouse_virt(hwnd, bbw, bbh, &vx, &vy) &&
                vx >= s_hint_r[0] && vx <= s_hint_r[2] && vy >= s_hint_r[1] && vy <= s_hint_r[3]) open = 1;
            lb_was = lb;
        } else sel_was = 0;
        f10_was = f10;
        if (s_menu_open) { }
        else if (open && !D.active) {
            menu_open(); s_chord = 0;   /* this shortcut is used up, below it would close the menu again */
            if (open == 2) { s_menu_quitonly = 1; s_menu_confirm = 1; s_menu_csel = 1; }
        }
        else return s_hint_on || s_tp_on || s_pk_on;
    }
    /* ---- menu input ---- */
    unsigned in = read_input(hwnd);
    if (s_menu_prev == 0xFFFFFFFFu) s_menu_prev = in;   /* keys held at open are ignored */
    unsigned dn = in & ~s_menu_prev; s_menu_prev = in;
    if ((f10 && !f10_was) || (s_chord & (CH_MENU | CH_TAP))) { f10_was = f10; menu_close(); return 0; }
    f10_was = f10;
    if (now - s_menu_t_open < 150) dn = 0;
    if (s_menu_confirm) {
        if (dn & (IN_LEFT | IN_RIGHT | IN_UP | IN_DOWN | IN_TAB)) s_menu_csel ^= 1;
        if (dn & IN_BACK) { s_menu_confirm = 0; if (s_menu_quitonly) { menu_close(); return 0; } }
        { /* v195: mouse on the confirm buttons: hover selects, click activates */
          static int clb_was; float vx, vy;
          const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
          if (mouse_virt(hwnd, bbw, bbh, &vx, &vy))
              for (int i = 0; i < 2; i++)
                  if (vx >= s_cbtn[i][0] && vx <= s_cbtn[i][2] && vy >= s_cbtn[i][1] && vy <= s_cbtn[i][3]) {
                      s_menu_csel = i; if (lb && !clb_was) dn |= IN_OK; }
          clb_was = lb; }
        if (dn & IN_OK) {
            if (s_menu_csel == 0) {   /* Quit: the v189c window-close path ends the process */
                fprintf(stderr, "[settings] Quit Game\n");
                menu_close();
                if (hwnd) PostMessageA(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }
            s_menu_confirm = 0;
            if (s_menu_quitonly) { menu_close(); return 0; }
        }
    } else {
        if ((dn & (IN_TABL | IN_TABR)) && s_menu_tab != TAB_TROPHIES) menu_set_tab((s_menu_tab + (dn & IN_TABL ? TAB_N - 1 : 1)) % TAB_N);
        if (s_menu_tab == TAB_TROPHIES) {   /* a long list: holding up / down goes on */
            static ULONGLONG tp_t; static unsigned tp_k; const unsigned ud = in & (IN_UP | IN_DOWN);
            if (dn & (IN_UP | IN_DOWN)) { tp_k = dn & (IN_UP | IN_DOWN); tp_t = now + 350; }
            else if (tp_k && (ud & tp_k)) { if (now >= tp_t) { dn |= ud & tp_k; tp_t = now + 70; } }
            else tp_k = 0;
        }
        { int rows[MR_N]; const int nr = menu_rows(rows); int at = 0;
          for (int k = 0; k < nr; k++) if (rows[k] == s_menu_sel) at = k;
          const int wh = InterlockedExchange(&s_uiov_wheel, 0) / WHEEL_DELTA;   /* the mouse wheel stops at the ends */
          if (nr) {
              if (dn & IN_UP)   at = (at + nr - 1) % nr;
              if (dn & IN_DOWN) at = (at + 1) % nr;
              if (wh) { at -= wh; if (at < 0) at = 0; if (at >= nr) at = nr - 1; }
              s_menu_sel = rows[at]; } else s_menu_sel = -1;
          if (wh || (dn & (IN_UP | IN_DOWN))) { s_menu_follow = 1; s_reset_ask = 0; } }
        {   /* local: holding left / right on a slider repeats (after 350 ms, every 50 ms) */
            static ULONGLONG rep_t; static unsigned rep_k;
            if (dn & (IN_LEFT | IN_RIGHT)) { s_reset_ask = 0; rep_k = dn & (IN_LEFT | IN_RIGHT); rep_t = now + 350; }
            else if (rep_k && (in & rep_k) && s_menu_sel >= 0 && mi_slider(s_menu_sel) && now >= rep_t) { dn |= rep_k; rep_t = now + 50; }
            if (!(in & rep_k)) rep_k = 0;
        }
        if (s_menu_sel >= 0 && s_menu_sel < MI_N) {
            if (dn & IN_LEFT)  menu_change(s_menu_sel, -1, hwnd);
            if (dn & IN_RIGHT) menu_change(s_menu_sel, +1, hwnd);
            if ((dn & IN_OK) && !mi_slider(s_menu_sel)) menu_change(s_menu_sel, +1, hwnd);
        } else if (dn & IN_OK) {
            if (s_menu_sel == MR_QUIT) { s_menu_confirm = 1; s_menu_csel = 1; }
        }
        if (dn & IN_RESET) menu_ask_reset(hwnd);
        if (dn & IN_BACK) { menu_close(); return 0; }
    }
    /* mouse: hover selects, left click = next value / activate, right click = previous value */
    { float vx, vy; static POINT s_last;
      const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000), rb = fg && (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
      static int s_drag = -1;   /* local: the slider being dragged */
      if (!lb) s_drag = -1;
      if (!s_menu_confirm && mouse_virt(hwnd, bbw, bbh, &vx, &vy)) {   /* local: tabs */
          if (lb && !lb_was && s_menu_tab != TAB_TROPHIES) for (int t = 0; t < TAB_N; t++)
              if (vx >= s_tab_r[t][0] && vx <= s_tab_r[t][2] && vy >= s_tab_r[t][1] && vy <= s_tab_r[t][3]) { if (t != s_menu_tab) menu_set_tab(t); lb_was = lb; rb_was = rb; return 1; }
          if (lb && !lb_was) { const int h = foot_hit(vx, vy);
              if (h == PF_CLOSE) { lb_was = lb; rb_was = rb; menu_close(); return 0; }
              if (h == PF_RESET) menu_ask_reset(hwnd); }
          if (s_drag >= 0 && s_trk_x1[s_drag] > s_trk_x0[s_drag]) {
              MItem* m = &s_mi[s_drag]; float f = (vx - s_trk_x0[s_drag]) / (s_trk_x1[s_drag] - s_trk_x0[s_drag]);
              if (f < 0) f = 0; if (f > 1) f = 1;
              const int k = (int)(f * (m->n - 1) + 0.5f);
              if (k != m->cur) menu_change(s_drag, k - m->cur, hwnd);
          }
      }
      if (!s_menu_confirm && mouse_virt(hwnd, bbw, bbh, &vx, &vy) && vx >= s_row_x0 && vx <= s_row_x1) {
          POINT pt; GetCursorPos(&pt);
          for (int r = 0; r < MR_N; r++) if (vy >= s_row_y0[r] && vy <= s_row_y1[r]) {
              if (pt.x != s_last.x || pt.y != s_last.y) s_menu_sel = r;
              if ((lb && !lb_was) || (rb && !rb_was)) { s_menu_sel = r; s_reset_ask = 0; }
              if (lb && !lb_was && mi_slider(r) && vx >= s_trk_x0[r] - 16.0f && vx <= s_trk_x1[r] + 16.0f) {   /* local: grab the slider */
                  s_drag = r; MItem* m = &s_mi[r]; float f = (vx - s_trk_x0[r]) / (s_trk_x1[r] - s_trk_x0[r]);
                  if (f < 0) f = 0; if (f > 1) f = 1;
                  const int k = (int)(f * (m->n - 1) + 0.5f);
                  if (k != m->cur) menu_change(r, k - m->cur, hwnd);
              }
              else if (lb && !lb_was) { if (r < MI_N) menu_change(r, +1, hwnd);
                                   else if (r == MR_QUIT) { s_menu_confirm = 1; s_menu_csel = 1; } }
              if (rb && !rb_was && r < MI_N) menu_change(r, -1, hwnd);
          }
          s_last = pt;
      } else if (s_menu_confirm && lb && !lb_was) { s_menu_csel ^= 0; }
      lb_was = lb; rb_was = rb; }
    return 1;
}
/* the Trophies button, in the lower black bar of the pause menu, below what the game writes there */
static void build_tp_key(void)
{
    const float h = 26.0f, y = 694.0f, x = s_vw * 0.5f - 322.0f, w = prompt_draw(BT_TOP, "T", x, y, h, 1.0f) + 8.0f;
    art_text(ART_BOLD, "Trophies", x + w, y, 17.0f, C_BONE);
    s_tp_r[0] = x - 8.0f; s_tp_r[1] = y - 18.0f; s_tp_r[2] = x + w + art_width(ART_BOLD, "Trophies", 17.0f) + 8.0f; s_tp_r[3] = y + 18.0f;
}
/* Quit Game and Settings beside it, when the list has no row left for them */
static void build_pause_keys(void)
{
    static const char* const name[2] = { "Quit Game", "Settings" }; static const char* const key[2] = { "Q", "F12" }; static const int bt[2] = { BT_LEFT, BT_SELECT };
    float x = s_tp_on ? s_tp_r[2] + 20.0f : s_vw * 0.5f - 322.0f; const float y = 694.0f;
    for (int i = 0; i < 2; i++) {
        if (!(s_pk_on & (1 << i))) continue;
        const float w = prompt_draw(bt[i], key[i], x, y, 26.0f, 1.0f) + 8.0f, x1 = x + w + art_width(ART_BOLD, name[i], 17.0f);
        art_text(ART_BOLD, name[i], x + w, y, 17.0f, C_BONE);
        s_pk_r[i][0] = x - 8.0f; s_pk_r[i][1] = y - 18.0f; s_pk_r[i][2] = x1 + 8.0f; s_pk_r[i][3] = y + 18.0f; x = x1 + 28.0f;
    }
}
static void build_hint(void)
{
    const char* t = "Back   Settings & Quit";
    float sz = 22.0f, w = text_width(t, (int)strlen(t), sz), x1 = s_vw - 40.0f, x0 = x1 - w - 32.0f, y0 = 30.0f, y1 = y0 + 40.0f;   /* top-right: the game's pause screen keeps that black bar empty */
    float c0[4], c1[4], wt[4];
    rgba(c0, 0, 0, 0, 0.55f); rect(x0, y0, x1, y1, c0, c0, 0);
    rgba(c1, 0.36f, 0.72f, 1.0f, 0.9f); rect(x0, y1 - 2, x1, y1, c1, c1, 0);
    rgba(wt, 0.95f, 0.95f, 0.95f, 1.0f);
    text_draw(t, (int)strlen(t), x0 + 16.0f, y0 + 20.0f - sz * 0.62f, sz, wt);
    s_hint_r[0] = x0; s_hint_r[1] = y0; s_hint_r[2] = x1; s_hint_r[3] = y1;
}
static void build_menu(void)
{
    if (!s_menu_quitonly) {
        MRow l[MR_MAX]; char hd[MR_MAX]; const int n = menu_list(l); int sel = -1;
        for (int i = 0; i < n; i++) { hd[i] = l[i].r < 0; if (l[i].r >= 0 && l[i].r == s_menu_sel) sel = i; }
        s_dx = panel_in(s_menu_t_open);
        static const int head[PAGE_N] = { ART_TV, ART_CITY, ART_PAD, ART_PAGES, ART_CANS, ART_PYLONS };
        panel_back(head[s_menu_tab]); if (s_menu_tab == TAB_TROPHIES) ico_start();
        if (s_menu_tab == TAB_TROPHIES) panel_tabs(s_tab_name + TAB_TROPHIES, 1, 0, NULL); else panel_tabs(s_tab_name, TAB_N, s_menu_tab, s_tab_r);
        const PList p = panel_list(hd, n, sel, s_menu_follow, &s_menu_top); s_menu_follow = 0;
        panel_more(&p, n);
        for (int r = 0; r < MR_N; r++) { s_row_y0[r] = s_row_y1[r] = -1.0f; s_trk_x0[r] = s_trk_x1[r] = 0.0f; }
        s_row_x0 = 18.0f; s_row_x1 = 470.0f;
        const float sz = row_sz(p.rh); float y = PN_TOP;
        for (int i = p.top; i < p.end; i++) {
            const int r = l[i].r;
            if (r < 0) { panel_head(l[i].head, y, &p); y += p.hh; continue; }
            const int on = i == sel && !s_menu_confirm, dis = r < MI_N && mi_disabled(r), f = on && !dis ? ART_BOLD : ART_TEXT;
            const float* const c = dis ? C_DIM : on ? C_INK : C_BONE, * const vc = dis ? C_DIM : on ? C_INK : C_VAL, ym = y + p.rh * 0.5f;
            s_row_y0[r] = y; s_row_y1[r] = y + p.rh - 0.01f;
            if (on) panel_sel(y, p.rh, dis);
            if (r == MR_QUIT) { art_text(f, "Quit Game", PN_X0, ym, sz, c); y += p.rh; continue; }
            if (r >= MR_TROPHY) {   /* the icon beside a mark in the grade's colour, the name, then the day or the grade */
                static const float gold[4] = { 0.949f, 0.753f, 0.290f, 1 }, silver[4] = { 0.780f, 0.800f, 0.827f, 1 }, bronze[4] = { 0.760f, 0.471f, 0.278f, 1 };
                uiov_trophy t; if (!tp_get(r, &t)) { y += p.rh; continue; }
                float g[4]; memcpy(g, t.grade == 'G' ? gold : t.grade == 'S' ? silver : bronze, sizeof g); if (!t.unlocked) g[3] = on ? 0.75f : 0.45f;
                const float is = p.rh - 3.0f; const float* const gc = on && !t.unlocked ? C_INK : g;   /* a secret one's icon would tell too much */
                if ((t.hidden && !t.unlocked) || !ico_draw(r - MR_TROPHY, PN_X0 + 6.0f, ym - is * 0.5f, is, !t.unlocked, t.unlocked ? 1.0f : on ? 0.9f : 0.55f))
                    rect(PN_X0 + 1.0f + is * 0.5f, ym - 5.0f, PN_X0 + 11.0f + is * 0.5f, ym + 5.0f, gc, gc, 0);
                else rect(PN_X0, ym - is * 0.5f, PN_X0 + 3.0f, ym + is * 0.5f, gc, gc, 0);
                const float nx = PN_X0 + is + 14.0f;
                char v[48]; if (t.unlocked) tp_date(&t, v, sizeof v, 0); else snprintf(v, sizeof v, "%s", tp_grade(t.grade));
                const float w = art_width(f, v, sz * 0.88f);
                art_text(f, v, PN_X1 - w, ym, sz * 0.88f, on ? C_INK : t.unlocked ? C_BLUE : C_MUTE);
                art_clip(f, !t.unlocked && t.hidden ? "Secret trophy" : t.name, nx, ym, PN_X1 - w - 10.0f - nx, sz, on ? C_INK : t.unlocked ? C_BONE : C_MUTE);
                y += p.rh; continue;
            }
            const MItem* m = &s_mi[r]; const char* own = s_mi_own[r] ? getenv(m->key) : NULL, *v = own && *own ? own : mi_shown(r);
            /* the value first: the label gets what is left */
            float vx = PN_X1;
            if (on && !dis && !mi_slider(r)) { const float aw = art_width(f, "\xE2\x96\xB8", sz); art_text(f, "\xE2\x96\xB8", vx - aw, ym, sz, vc); vx -= aw + 3.0f; }
            vx -= art_width(f, v, sz); art_text(f, v, vx, ym, sz, vc);
            if (on && !dis && !mi_slider(r)) { const float aw = art_width(f, "\xE2\x97\x82", sz); vx -= aw + 3.0f; art_text(f, "\xE2\x97\x82", vx, ym, sz, vc); }
            if (mi_slider(r)) {
                const float x0 = PN_X0 + 190.0f, x1 = PN_X0 + 280.0f, kx = x0 + (x1 - x0) * (float)m->cur / (float)(m->n - 1); float tr[4];
                if (on) rgba(tr, 0.043f, 0.043f, 0.047f, 0.35f); else rgba(tr, 1, 1, 1, 0.22f);
                rect(x0, ym - 1.5f, x1, ym + 1.5f, tr, tr, 0); rect(x0, ym - 1.5f, kx, ym + 1.5f, on ? C_INK : C_AMB, on ? C_INK : C_AMB, 0);
                rect(kx - 3.5f, ym - 7.0f, kx + 3.5f, ym + 7.0f, on ? C_INK : C_BONE, on ? C_INK : C_BONE, 0);
                s_trk_x0[r] = x0; s_trk_x1[r] = x1; vx = x0;
            }
            int ll = (int)strlen(m->label); const float room = vx - 10.0f - PN_X0;
            if (art_widthn(f, m->label, ll, sz) > room) {   /* a mod's name can be any length */
                const float dw = art_width(f, "...", sz);
                while (ll > 1 && ((m->label[ll] & 0xC0) == 0x80 || art_widthn(f, m->label, ll, sz) > room - dw)) ll--;
                art_text(f, "...", PN_X0 + art_widthn(f, m->label, ll, sz), ym, sz, c); }
            art_textn(f, m->label, ll, PN_X0, ym, sz, c);
            {   /* small, behind the label: about how much graphics memory it takes, or that it waits for the next start */
                char t[24] = ""; int upto = 0; const int mb = !mi_restart(r) && (s_menu_tab == TAB_DISPLAY || s_menu_tab == TAB_GRAPHICS) ? rsx_mem_of(m->key, m->val[m->cur], &upto) : 0;
                if (mi_restart(r)) snprintf(t, sizeof t, "next start"); else if (mb >= 1000) snprintf(t, sizeof t, "%.1f GB", mb / 1024.0); else if (mb > 0) snprintf(t, sizeof t, "%s%d MB", upto ? "up to " : "", mb);
                const float tx = PN_X0 + art_widthn(f, m->label, ll, sz) + 8.0f;
                if (*t && tx + art_width(ART_TEXT, t, 10.5f) < vx - 6.0f) art_text(ART_TEXT, t, tx, ym + 1.0f, 10.5f, on ? C_INK : C_MUTE);
            }
            y += p.rh;
        }
        if (!s_menu_confirm) {
            const int asked = s_reset_ask && GetTickCount64() - s_reset_ask < 4000;
            const char* t = asked ? "Press it again to put everything on this page back to the way it was at first." :
                            s_restart_note && sel >= 0 && s_menu_sel < MI_N && mi_restart(s_menu_sel) ? "Saved. Changes the next time you start the game." : mi_help(s_menu_sel);
            float hx = PN_X0; uiov_trophy tt; const int tr = s_menu_tab == TAB_TROPHIES && tp_get(s_menu_sel, &tt);   /* a trophy: its icon beside the text */
            if (tr && (tt.unlocked || !tt.hidden) && ico_draw(s_menu_sel - MR_TROPHY, PN_X0, PN_BOT + 4.0f, 54.0f, !tt.unlocked, tt.unlocked ? 1.0f : 0.8f)) hx += 66.0f;
            art_wrap(ART_TEXT, t, hx, PN_BOT + 14.0f, 404.0f - (hx - PN_X0), 13.2f, 17.5f, asked ? C_AMB : C_VAL);
            if (s_menu_tab == TAB_DISPLAY || s_menu_tab == TAB_GRAPHICS) { char ml[128]; rsx_mem_line(ml, sizeof ml); art_text(ART_TEXT, ml, PN_X0, 672.0f, 10.5f, C_MUTE); }
            if (s_menu_tab == TAB_MODS && g_uiov_trophies) {   /* always there: what mods mean for the trophies */
                const char* const off = g_uiov_trophies->blocked ? g_uiov_trophies->blocked() : NULL;
                art_text(ART_TEXT, off ? off : "Other mods or modified game files turn trophies off. Picture mods don't.", PN_X0, 673.0f, 11.5f, off ? C_AMB : C_BLUE); }
            if (s_menu_tab == TAB_TROPHIES && s_tp_n) {
                const char* const off = g_uiov_trophies->blocked ? g_uiov_trophies->blocked() : NULL; char tl[96];
                if (off) snprintf(tl, sizeof tl, "%s", off); else snprintf(tl, sizeof tl, "%d of %d trophies, %d%%", s_tp_got, s_tp_n, s_tp_got * 100 / s_tp_n);
                art_text(ART_TEXT, tl, PN_X0, 673.0f, 11.5f, off ? C_AMB : C_BLUE);
                if (tr && !off) { char td[48], tg[64]; tp_date(&tt, td, sizeof td, 1); snprintf(tg, sizeof tg, "%s, %s", tp_grade(tt.grade), !tt.unlocked ? "locked" : tt.when ? td : "unlocked"); art_textr(ART_TEXT, tg, PN_X1, 673.0f, 11.5f, C_MUTE); } }
        }
        if (s_menu_tab == TAB_TROPHIES) panel_foot_read(); else panel_foot(0, "Reset");
        s_dx = 0.0f;
    }
    if (s_menu_confirm) {
        const float cx = s_vw * 0.5f, cy = UIOV_VW_H * 0.5f, y0 = cy - 78.0f, y1 = cy + 78.0f; float a[4], b[4];
        rgba(a, 0, 0, 0, 0.55f); rect(0, 0, s_vw, UIOV_VW_H, a, a, 0);
        rgba(a, 0.03f, 0.03f, 0.035f, 0); rgba(b, 0.03f, 0.03f, 0.035f, 0.94f);
        rect(0, y0 - 24.0f, s_vw, y0, a, b, 0); rect(0, y0, s_vw, y1, b, b, 0); rect(0, y1, s_vw, y1 + 24.0f, b, a, 0);
        const char* q = "Quit the game?", *q2 = "Anything since your last save is lost.";
        art_upper(ART_BOLD, q, cx - art_upperw(ART_BOLD, q, 28.0f) * 0.5f, y0 + 30.0f, 28.0f, C_BONE);
        art_text(ART_TEXT, q2, cx - art_width(ART_TEXT, q2, 16.0f) * 0.5f, y0 + 66.0f, 16.0f, C_VAL);
        static const char* const yn[2] = { "Quit", "Cancel" };
        for (int i = 0; i < 2; i++) {
            const float bx = cx + (i ? 95.0f : -95.0f), by = y1 - 32.0f, w = art_upperw(ART_BOLD, yn[i], 19.0f) * 0.5f;
            s_cbtn[i][0] = bx - 75.0f; s_cbtn[i][1] = by - 21.0f; s_cbtn[i][2] = bx + 75.0f; s_cbtn[i][3] = by + 21.0f;
            if (i == s_menu_csel) art_stroke(ART_SEL, bx - 75.0f, by - 19.0f, bx + 80.0f, by + 19.0f, 1);
            art_upper(ART_BOLD, yn[i], bx - w, by, 19.0f, i == s_menu_csel ? C_INK : C_VAL);
        }
    }
}
#include "rsx_ui_photo.h"
/* ---------------- START HINT: the keys that open the menus ----------------
 * Many players never found them. Shown top right for some seconds, once per start, when Cole first stands in the city (without the
 * cheats' answer to that: some seconds after the start). Opening a menu ends it. Setting START_HINT, "Key Hints at Start". */
#define HINT_MS 14000.0f
static float s_hint_a = 0.0f;
static int hint_tick(void)
{
    static int env = -1, over = 0; static ULONGLONG last, ready, shown_ms; static ULONGLONG t0;
    if (over) return 0;
    const ULONGLONG now = GetTickCount64(); const ULONGLONG dt = now - last > 250 ? 16 : now - last; last = now; if (!t0) t0 = now;
    if (env < 0) { const char* e = getenv("START_HINT"), *h = getenv("PS3_WINDOW_HIDDEN"), *b = getenv("HINT_TEST"); env = !(e && *e == '0'); if (h && *h && *h != '0') env = b && *b;   /* not in bench pictures, unless HINT_TEST asks for it: 1, or k = with the keys */
        if (b && *b == 'k') { extern volatile int g_input_kbm; g_input_kbm = 1; } }
    if (!(g_ui_start_hint >= 0 && env ? g_ui_start_hint : env) || s_menu_open || s_tr_open) { over = 1; s_hint_a = 0; return 0; }
    const uiov_trainer_api* t = g_uiov_trainer;
    const int busy = D.active || s_sv_open || g_fs_cutscene_open || (g_uiov_paused_fn && g_uiov_paused_fn());
    const int play = !busy && (t && t->in_play ? t->in_play() : now - t0 > 30000);
    if (!shown_ms && !play) { ready = 0; return 0; }
    if (!shown_ms) { if (!ready) ready = now; if (now - ready < 1500) return 0; }
    if (!busy) shown_ms += dt;   /* a comic or the pause menu does not use it up */
    if ((float)shown_ms > HINT_MS) { over = 1; s_hint_a = 0; return 0; }
    if (busy) { s_hint_a = 0; return 0; }
    s_hint_a = (float)shown_ms / 400.0f; if (s_hint_a > 1.0f) s_hint_a = 1.0f;
    { const float o = (HINT_MS - (float)shown_ms) / 700.0f; if (o < s_hint_a) s_hint_a = o; }
    return s_hint_a > 0.0f;
}
static void hint_build(void)
{
    if (s_hint_a <= 0.0f) return;
    const int photo = photo_key(); char pk[8]; snprintf(pk, sizeof pk, "F%d", photo - VK_F1 + 1);   /* its key can be another one, or off */
    const char* const k[4][2] = { { "F12", "Settings, mods" }, { pk, "Photo Mode" }, { "F10", "Cheats" }, { "F1", "Frame rate" } }; static const int kb[4] = { BT_TOP, BT_BOTTOM, BT_LEFT, BT_RIGHT };
    const float a = s_hint_a, x = s_vw - 166.0f; float c[4], y = 58.0f;
    s_dx = (1.0f - a) * 26.0f;
    if (art_ok()) { const unsigned short* n = s_art_spr[ART_NOTE], *l = s_art_spr[ART_LOGO];
        art_draw(ART_NOTE, s_vw - 268.0f, -14.0f, s_vw + 92.0f, -14.0f + 360.0f * n[3] / n[2], a * 0.92f); art_draw(ART_LOGO, x, 14.0f, x + 20.0f * l[2] / l[3], 34.0f, a); }
    else { rgba(c, 0, 0, 0, 0.70f * a); rect(x - 14.0f, 0, s_vw, 145.0f, c, c, 0); rgba(c, 0.93f, 0.92f, 0.90f, a); text_draw("RESTRIKE", 8, x, 12.0f, 20.0f, c); }
    const int cheats = cheats_on();
    for (int i = 0; i < 4; i++) {
        if ((i == 1 && !photo) || (i == 2 && !cheats)) continue;
        rgba(c, C_BONE[0], C_BONE[1], C_BONE[2], a);
        if (ui_pad()) {   /* hold the first (some are small, with their name above), press the second: pad_chord.h */
            float bx = x; bx += btn_draw(BT_SELECT, bx, y, btn_set() < 4 ? 27.0f : 20.0f, a) + 3.0f; art_text(ART_BOLD, "+", bx, y, 12.0f, c); bx += art_width(ART_BOLD, "+", 12.0f) + 3.0f;
            bx += btn_draw(kb[i], bx, y, 20.0f, a) + 7.0f; art_text(ART_TEXT, k[i][1], bx, y, 12.5f, c);
        } else { art_key(k[i][0], x, y, 11.0f, 32.0f, a); art_text(ART_TEXT, k[i][1], x + 40.0f, y, 12.5f, c); }
        y += 23.0f;
    }
    s_dx = 0.0f;
}
/* ---------------- F10 trainer page (rsx_ui_trainer.h) ----------------
 * The title supplies the rows (g_uiov_trainer); this draws them in a left-side panel so the game stays visible, owns
 * the pad while open (uiov_pad_gate) and turns input into change() calls.  While closed it draws the title's short
 * "active cheats" line (hud) at the top centre, except on the pause screen. */
#define TR_MAX_ROWS 64
static int s_tr_sel = -1, s_tr_top, s_tr_follow = 1;
static unsigned s_tr_prev, s_tr_rep_key;
static ULONGLONG s_tr_t_open, s_tr_rep_t;
static float s_tr_y0[TR_MAX_ROWS], s_tr_y1[TR_MAX_ROWS], s_tr_x0, s_tr_x1;   /* last layout, for the mouse */
static int s_tr_hud_on; static char s_tr_hud[128];
static int tr_row(const uiov_trainer_api* t, int i, uiov_trainer_row* r)
{
    memset(r, 0, sizeof *r);
    return t->row(i, r);
}
static int tr_selectable(const uiov_trainer_api* t, int i)
{
    uiov_trainer_row r;
    return tr_row(t, i, &r) && r.kind != UIOV_TR_HEADER;
}
static void tr_move(const uiov_trainer_api* t, int n, int d)
{
    if (n <= 0) { s_tr_sel = -1; return; }
    int i = s_tr_sel < 0 ? (d > 0 ? -1 : 0) : s_tr_sel;
    for (int k = 0; k < n; k++) { i = (i + d + n) % n; if (tr_selectable(t, i)) { s_tr_sel = i; return; } }
    s_tr_sel = -1;
}
static void tr_open(void)
{
    s_tr_open = 1; g_uiov_menu_open = 1; s_tr_follow = 1; s_tr_t_open = GetTickCount64(); s_tr_prev = 0xFFFFFFFFu; s_tr_rep_key = 0;
    fprintf(stderr, "[trainer] open\n");
}
static void tr_close(void)
{
    s_tr_open = 0; g_uiov_menu_open = 0; s_tr_close_ms = GetTickCount64(); s_tr_need_clear = 1;
    fprintf(stderr, "[trainer] closed\n");
}
/* returns 1 when the page (or the active-cheat line) wants to draw this frame */
static int tr_tick(HWND hwnd, unsigned bbw, unsigned bbh)
{
    const uiov_trainer_api* t = g_uiov_trainer;
    static int f10_was, lb_was, rb_was;
    if (!t) { s_tr_hud_on = 0; if (s_tr_open) tr_close(); return 0; }
    const int fg = hwnd && GetForegroundWindow() == hwnd;
    const int f10 = fg && (GetAsyncKeyState(VK_F10) & 0x8000);
    if (f10 && !f10_was) s_in_pad = 0;
    const int press = cheats_on() && ((f10 && !f10_was) || (s_chord & CH_CHEATS));
    f10_was = f10;
    if (!s_tr_open) {
        if (press && !D.active && !s_menu_open && !s_sv_open) tr_open();
        else { s_tr_hud_on = t->hud ? t->hud(s_tr_hud, sizeof s_tr_hud) : 0; return s_tr_hud_on; }
    } else if (press || !cheats_on() || (s_chord & CH_TAP)) { tr_close(); return 0; }
    s_tr_hud_on = 0;
    int n = t->count ? t->count() : 0; if (n > TR_MAX_ROWS) n = TR_MAX_ROWS;
    if (s_tr_sel < 0 || s_tr_sel >= n || !tr_selectable(t, s_tr_sel)) { s_tr_sel = -1; tr_move(t, n, +1); }
    /* keys / pad */
    const ULONGLONG now = GetTickCount64();
    unsigned in = read_input(hwnd);
    if (s_tr_prev == 0xFFFFFFFFu) s_tr_prev = in;   /* keys held at open are ignored */
    unsigned dn = in & ~s_tr_prev; s_tr_prev = in;
    if (now - s_tr_t_open < 150) dn = 0;
    { const unsigned dirs = in & (IN_UP | IN_DOWN | IN_LEFT | IN_RIGHT);   /* held direction auto-repeat */
      if (dn & dirs) { s_tr_rep_key = dn & dirs; s_tr_rep_t = now + 350; }
      else if (dirs & s_tr_rep_key) { if (now >= s_tr_rep_t) { dn |= dirs & s_tr_rep_key; s_tr_rep_t = now + 80; } }
      else s_tr_rep_key = 0; }
    if (dn & IN_UP)   tr_move(t, n, -1);
    if (dn & IN_DOWN) tr_move(t, n, +1);
    { const int wh = InterlockedExchange(&s_uiov_wheel, 0) / WHEEL_DELTA; if (wh) tr_move(t, n, wh > 0 ? -1 : +1); if (wh || (dn & (IN_UP | IN_DOWN))) s_tr_follow = 1; }
    if ((dn & IN_RESET) && t->reset) t->reset();
    if (s_tr_sel >= 0) {
        uiov_trainer_row r;
        if (tr_row(t, s_tr_sel, &r)) {
            if (r.kind == UIOV_TR_CHOICE) {
                if (dn & IN_LEFT) t->change(s_tr_sel, -1);
                if (dn & (IN_RIGHT | IN_OK)) t->change(s_tr_sel, +1);
            } else if (r.kind == UIOV_TR_ACTION && (dn & IN_OK)) t->change(s_tr_sel, 0);
        }
    }
    if (dn & IN_BACK) { tr_close(); return 0; }
    /* mouse: hover selects, left click = next value / run, right click = previous value */
    { float vx, vy; static POINT s_last;
      const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000), rb = fg && (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
      const int over = mouse_virt(hwnd, bbw, bbh, &vx, &vy);
      if (over && lb && !lb_was) { const int h = foot_hit(vx, vy); if (h == PF_CLOSE) { lb_was = lb; rb_was = rb; tr_close(); return 0; } if (h == PF_RESET && t->reset) t->reset(); }
      if (over && vx >= s_tr_x0 && vx <= s_tr_x1) {
          POINT pt; GetCursorPos(&pt);
          for (int i = 0; i < n; i++) {
              if (!(s_tr_y1[i] > s_tr_y0[i] && vy >= s_tr_y0[i] && vy <= s_tr_y1[i])) continue;
              uiov_trainer_row r;
              if (!tr_row(t, i, &r) || r.kind == UIOV_TR_HEADER) continue;
              if (pt.x != s_last.x || pt.y != s_last.y) s_tr_sel = i;
              if (lb && !lb_was) { if (r.kind == UIOV_TR_CHOICE) t->change(i, +1); else if (r.kind == UIOV_TR_ACTION) t->change(i, 0); }
              if (rb && !rb_was && r.kind == UIOV_TR_CHOICE) t->change(i, -1);
          }
          s_last = pt;
      }
      lb_was = lb; rb_was = rb; }
    return 1;
}
static void build_trainer(void)
{
    const uiov_trainer_api* t = g_uiov_trainer;
    if (!t) return;
    int n = t->count ? t->count() : 0; if (n > TR_MAX_ROWS) n = TR_MAX_ROWS;
    static uiov_trainer_row row[TR_MAX_ROWS]; char hd[TR_MAX_ROWS];
    for (int i = 0; i < n; i++) { if (!tr_row(t, i, &row[i])) { row[i].kind = UIOV_TR_HEADER; row[i].label[0] = 0; } hd[i] = row[i].kind == UIOV_TR_HEADER; }
    s_dx = panel_in(s_tr_t_open);
    panel_back(ART_PYLONS);
    { const char* const nm[1] = { t->title ? t->title : "Cheats" }; panel_tabs(nm, 1, 0, NULL); }
    const PList p = panel_list(hd, n, s_tr_sel, s_tr_follow, &s_tr_top); s_tr_follow = 0;
    panel_more(&p, n);
    for (int i = 0; i < TR_MAX_ROWS; i++) s_tr_y0[i] = s_tr_y1[i] = 0.0f;
    s_tr_x0 = 18.0f; s_tr_x1 = 470.0f;
    const float sz = row_sz(p.rh); float y = PN_TOP;
    for (int i = p.top; i < p.end; i++) {
        const uiov_trainer_row* r = &row[i];
        if (hd[i]) { panel_head(r->label, y, &p); y += p.hh; continue; }
        const int on = i == s_tr_sel, locked = r->kind == UIOV_TR_LOCKED, ch = r->kind == UIOV_TR_CHOICE, act = ch && r->on, f = on || act ? ART_BOLD : ART_TEXT;
        const float ym = y + p.rh * 0.5f; float vx = PN_X1;
        s_tr_y0[i] = y; s_tr_y1[i] = y + p.rh - 0.01f;
        if (on) panel_sel(y, p.rh, locked);
        art_text(on ? ART_BOLD : ART_TEXT, r->label, PN_X0, ym, sz, locked ? C_DIM : on ? C_INK : C_BONE);
        if (on && ch) { const float aw = art_width(f, "\xE2\x96\xB8", sz); art_text(f, "\xE2\x96\xB8", vx - aw, ym, sz, C_INK); vx -= aw + 3.0f; }
        const float w = art_width(f, r->value, sz); vx -= w;
        if (act && !on) art_stroke(ART_ON, vx - 11.0f, ym - 11.0f, vx + w + 9.0f, ym + 11.0f, 1);   /* what is active stands on blue paint */
        art_text(f, r->value, vx, ym, sz, locked ? C_DIM : on || act ? C_INK : ch ? C_MUTE : C_VAL);
        if (on && ch) { const float aw = art_width(f, "\xE2\x97\x82", sz); art_text(f, "\xE2\x97\x82", vx - aw - 3.0f, ym, sz, C_INK); }
        y += p.rh;
    }
    if (s_tr_sel >= 0 && s_tr_sel < n && row[s_tr_sel].help) art_wrap(ART_TEXT, row[s_tr_sel].help, PN_X0, PN_BOT + 14.0f, 404.0f, 13.2f, 17.5f, C_VAL);
    { char st[128]; if (t->status && t->status(st, sizeof st)) art_text(ART_TEXT, st, PN_X0, 672.0f, 11.5f, C_BLUE); }
    panel_foot(1, "All off");
    s_dx = 0.0f;
}
/* faint, in the lower left corner: out of the way, but a screenshot of a problem still shows that cheats were on */
static void tr_hud_build(void)
{
    if (!s_tr_hud_on || !s_tr_hud[0]) return;
    float shade[4], ink[4];
    rgba(shade, 0, 0, 0, 0.30f); rgba(ink, 1.0f, 1.0f, 1.0f, 0.32f);
    art_text(ART_TEXT, s_tr_hud, 13.0f, 708.0f, 11.0f, shade);
    art_text(ART_TEXT, s_tr_hud, 12.0f, 707.0f, 11.0f, ink);
}
/* ---------------- Save / Load list (rsx_ui_saves.h) ---------------- */
static struct {
    int active;
    int is_save;
    int count;
    int sel;
    int scroll;
    int confirm;         /* 1: overwrite it? 2: delete it? */
    int csel;
    int result;          /* 0 waiting, 1 picked, 2 delete, -1 cancel, -2 closing */
    int chosen;
    ULONGLONG t_open, t_in, rep_t;   /* t_in: when it slid in */
    unsigned prev, rep_key;
    uiov_save_row rows[UIOV_SAVES_MAX_ROWS];
} SV;
static float s_sv_y0[UIOV_SAVES_MAX_ROWS], s_sv_y1[UIOV_SAVES_MAX_ROWS], s_sv_x0, s_sv_x1;
static float s_sv_cbtn[2][4];
static int s_sv_vis_last = 8;

static int sv_selectable(int i)
{
    return i >= 0 && i < SV.count && SV.rows[i].kind != UIOV_SV_HEADER;
}
static void sv_move(int d)
{
    if (SV.count <= 0) return;
    int i = SV.sel;
    for (int step = 0; step < SV.count; step++) {
        i += d;
        if (i < 0) { i = 0; break; }
        if (i >= SV.count) { i = SV.count - 1; break; }
        if (sv_selectable(i)) { SV.sel = i; return; }
    }
    if (sv_selectable(i)) SV.sel = i;
}
static void sv_page(int d)
{
    int step = s_sv_vis_last > 1 ? s_sv_vis_last - 1 : 4;
    for (int k = 0; k < step; k++) sv_move(d);
}
static void sv_finish_locked(int res, int chosen)
{
    SV.result = res;
    SV.chosen = chosen;
    SV.confirm = 0;
    if (res == 2) return;   /* deleting: stays on screen, without taking input, until the new list comes or uiov_saves_close */
    SV.active = 0;
    s_sv_open = 0;
    g_uiov_menu_open = 0;
    s_sv_close_ms = GetTickCount64();
    s_sv_need_clear = 1;
}
void uiov_saves_open(int is_save, const uiov_save_row* rows, int count, int initial_sel)
{
    lock();
    const ULONGLONG shown = SV.active ? SV.t_in : GetTickCount64();   /* a new list after deleting: it does not slide in again */
    if (count < 0) count = 0;
    if (count > UIOV_SAVES_MAX_ROWS) count = UIOV_SAVES_MAX_ROWS;
    memset(&SV, 0, sizeof SV);
    SV.is_save = is_save;
    SV.count = count;
    if (count > 0 && rows) memcpy(SV.rows, rows, (size_t)count * sizeof(uiov_save_row));
    SV.sel = (initial_sel >= 0 && initial_sel < count && sv_selectable(initial_sel)) ? initial_sel : 0;
    if (count > 0 && !sv_selectable(SV.sel)) {
        const int from = initial_sel > 0 && initial_sel < count ? initial_sel : 0; int k = -1;
        for (int i = from; i < count && k < 0; i++) if (sv_selectable(i)) k = i;
        for (int i = from; i >= 0 && k < 0; i--) if (sv_selectable(i)) k = i;
        if (k >= 0) SV.sel = k;
    }
    SV.chosen = -1;
    SV.csel = 1; /* No chosen first */
    SV.t_open = GetTickCount64(); SV.t_in = shown;
    SV.prev = 0xFFFFFFFFu;
    SV.active = 1;
    s_sv_open = 1;
    g_uiov_menu_open = 1;
    InterlockedExchange(&s_uiov_wheel, 0);
    unlock();
}
int uiov_saves_result(int* out_index)
{
    lock();
    if (SV.active && uiov_is_closing()) sv_finish_locked(-2, -1);
    int r = SV.result;
    if (out_index) *out_index = SV.chosen;
    unlock();
    return r;
}
void uiov_saves_close(void)
{
    lock();
    if (SV.active) sv_finish_locked(-1, -1);
    unlock();
}
static void sv_activate_locked(int idx)
{
    if (!sv_selectable(idx)) return;
    const uiov_save_row* r = &SV.rows[idx];
    if (SV.is_save) {
        if (r->kind == UIOV_SV_EMPTY) sv_finish_locked(1, idx);
        else { SV.sel = idx; SV.confirm = 1; SV.csel = 1; } /* No chosen first */
    } else {
        if (r->kind == UIOV_SV_SAVE) sv_finish_locked(1, idx);
    }
}
/* only in Load Game, and not the older autosaves: the game itself keeps their number down */
static int sv_can_delete(int i) { return !SV.is_save && sv_selectable(i) && !SV.rows[i].read_path[0]; }
static int saves_tick(HWND hwnd, unsigned bbw, unsigned bbh)
{
    if (!s_sv_open) return 0;
    lock();
    if (!SV.active) { unlock(); return 0; }
    if (uiov_is_closing()) { sv_finish_locked(-2, -1); unlock(); return 0; }
    if (SV.result) { unlock(); return 1; }

    const ULONGLONG now = GetTickCount64();
    const int fg = hwnd && GetForegroundWindow() == hwnd;
    unsigned in = read_input(hwnd);
    if (fg) {
        if (GetAsyncKeyState(VK_PRIOR) & 0x8000) in |= IN_TABL;
        if (GetAsyncKeyState(VK_NEXT) & 0x8000)  in |= IN_TABR;
    }
    if (!ui_pad()) in &= ~(unsigned)IN_RESET;   /* R is nothing here: deleting has the Del key, or Triangle / Y */
    if (fg && (GetAsyncKeyState(VK_DELETE) & 0x8000)) { in |= IN_RESET; s_in_pad = 0; }
    if (SV.prev == 0xFFFFFFFFu) SV.prev = in;
    unsigned dn = in & ~SV.prev;
    SV.prev = in;
    if (now - SV.t_open < 180) dn = 0;

    {
        const unsigned dirs = in & (IN_UP | IN_DOWN);
        if (dn & dirs) { SV.rep_key = dn & dirs; SV.rep_t = now + 350; }
        else if (dirs & SV.rep_key) { if (now >= SV.rep_t) { dn |= dirs & SV.rep_key; SV.rep_t = now + 80; } }
        else SV.rep_key = 0;
    }

    static int lb_was, rb_was;
    static POINT s_last;
    const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
    const int rb = fg && (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
    const long wheel = InterlockedExchange(&s_uiov_wheel, 0);

    if (SV.confirm) {
        if (dn & (IN_LEFT | IN_RIGHT | IN_TAB)) SV.csel ^= 1;
        if (dn & IN_OK) {
            if (SV.csel == 0) sv_finish_locked(SV.confirm, SV.sel);
            else SV.confirm = 0;
        } else if (dn & IN_BACK) {
            SV.confirm = 0;
        }
        float vx, vy;
        if (SV.confirm && mouse_virt(hwnd, bbw, bbh, &vx, &vy)) {
            POINT pt; GetCursorPos(&pt);
            for (int i = 0; i < 2; i++) {
                if (vx >= s_sv_cbtn[i][0] && vx <= s_sv_cbtn[i][2] && vy >= s_sv_cbtn[i][1] && vy <= s_sv_cbtn[i][3]) {
                    if (pt.x != s_last.x || pt.y != s_last.y) SV.csel = i;
                    if (lb && !lb_was) {
                        if (i == 0) sv_finish_locked(SV.confirm, SV.sel);
                        else SV.confirm = 0;
                    }
                }
            }
            if (rb && !rb_was) SV.confirm = 0;
            s_last = pt;
        }
    } else {
        if (dn & IN_UP)   sv_move(-1);
        if (dn & IN_DOWN) sv_move(+1);
        if (dn & IN_TABL) sv_page(-1);
        if (dn & IN_TABR) sv_page(+1);
        if (wheel != 0) {
            int steps = (int)(wheel / 120);
            if (steps == 0) steps = wheel > 0 ? 1 : -1;
            int dir = steps > 0 ? -1 : 1;
            int cnt = steps > 0 ? steps : -steps;
            for (int k = 0; k < cnt; k++) sv_move(dir);
        }
        if (dn & IN_OK) sv_activate_locked(SV.sel);
        else if (dn & IN_BACK) sv_finish_locked(-1, -1);
        else if ((dn & IN_RESET) && sv_can_delete(SV.sel)) { SV.confirm = 2; SV.csel = 1; }

        float vx, vy;
        if (SV.active && !SV.confirm && mouse_virt(hwnd, bbw, bbh, &vx, &vy)) {
            POINT pt; GetCursorPos(&pt);
            const int h = lb && !lb_was ? foot_hit(vx, vy) : 0;
            if (h == PF_CLOSE) sv_finish_locked(-1, -1);
            else if (h == PF_RESET && sv_can_delete(SV.sel)) { SV.confirm = 2; SV.csel = 1; }
            else if (vx >= s_sv_x0 && vx <= s_sv_x1) {
                for (int i = 0; i < SV.count; i++) {
                    if (!(s_sv_y1[i] > s_sv_y0[i] && vy >= s_sv_y0[i] && vy <= s_sv_y1[i])) continue;
                    if (!sv_selectable(i)) continue;
                    if (pt.x != s_last.x || pt.y != s_last.y) SV.sel = i;
                    if (lb && !lb_was) sv_activate_locked(i);
                }
            }
            if (rb && !rb_was) sv_finish_locked(-1, -1);
            s_last = pt;
        }
    }
    lb_was = lb; rb_was = rb;
    int alive = SV.active;
    unlock();
    return alive;
}
/* ---- the picture: the list on the left, everything the game wrote about the chosen save on the right ---- */
#define SV_TOP  112.0f         /* the list */
#define SV_BOT  652.0f
#define SV_RH   44.0f
#define SV_HH   32.0f
#define SV_X1   448.0f         /* right end of a row */
#define SV_DX0  534.0f         /* the details */
#define SV_DX1  (s_vw < 934.0f ? s_vw - 36.0f : 898.0f)   /* a 5:4 picture is only 900 wide */
#define SV_EDGE 879.0f         /* where the torn edge of the ink begins */
static const float C_RED[4] = { 1.0f, 0.357f, 0.278f, 1 };
/* One line of the details, "Districts: 4 of 84". They come in the language the game was saved in, so what a line is goes by its
 * numbers: one with % is the completion, two numbers are a part of a whole, one is a count, none is the reputation. */
typedef struct { char label[96], value[96]; int nums, a, b, pct, rest; } SvLine;   /* rest: where the value goes on after the first number */
static int sv_line(const char** p, SvLine* o)
{
    while (**p == '\n' || **p == '\r' || **p == ' ') (*p)++;
    if (!**p) return 0;
    char t[192]; int n = 0; memset(o, 0, sizeof *o);
    while (**p && **p != '\n') { if (n < (int)sizeof t - 1 && **p != '\r') t[n++] = **p; (*p)++; }
    while (n > 0 && ((unsigned char)t[n - 1] == 0xBF || (t[n - 1] & 0x80))) { int k = n - 1; while (k > 0 && ((unsigned char)t[k] & 0xC0) == 0x80) k--;   /* no half letter where it was cut */
        const unsigned char c = (unsigned char)t[k]; if (n - k == (c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2)) break; n = k; }
    t[n] = 0;
    char* c = strchr(t, ':'); if (!c) { snprintf(o->label, sizeof o->label, "%.95s", t); return 1; }
    char* v = c + 1; *c = 0; while (*v == ' ' || ((unsigned char)v[0] == 0xC2 && (unsigned char)v[1] == 0xA0)) v += *v == ' ' ? 1 : 2;
    for (int k = (int)strlen(t); k > 0; ) { if (t[k - 1] == ' ') t[--k] = 0; else if (k > 1 && (unsigned char)t[k - 2] == 0xC2 && (unsigned char)t[k - 1] == 0xA0) t[k -= 2] = 0; else break; }   /* French has a space before the colon */
    for (int k = (int)strlen(v); k > 0 && v[k - 1] == ' '; ) v[--k] = 0;
    snprintf(o->label, sizeof o->label, "%.95s", t); snprintf(o->value, sizeof o->value, "%.95s", v);
    o->pct = strchr(o->value, '%') != NULL;
    for (const char* q = o->value; *q; ) {
        if (*q < '0' || *q > '9') { q++; continue; }
        const int x = atoi(q); while (*q >= '0' && *q <= '9') q++;
        if (o->nums == 0) { o->a = x; o->rest = (int)(q - o->value); } else if (o->nums == 1) o->b = x;
        o->nums++;
    }
    return 1;
}
/* the game's three evil ranks (its texts u_karma_bad_1 to 3) in the languages this screen is used with */
static int sv_evil(const char* rank)
{
    static const char* const w[] = { "Thug", "Outlaw", "Infamous", "Schoft", "Crimineel", "Gevreesd", "Voyou", "Hors-la-loi", "Infâme", "Rowdy", "Bandit", "Schurke",
        "Teppista", "Fuorilegge", "Infame", "Bandyta", "Banita", "Niesławny", "Criminoso", "Fora-da-lei", "Бандит", "Преступник", "Особо опасный", "Matón", "Forajido" };
    for (int i = 0; i < (int)(sizeof w / sizeof *w); i++) if (!strcmp(rank, w[i])) return 1;
    return 0;
}
static int sv_percent(const uiov_save_row* r) { const char* p = r->detail; SvLine l; while (sv_line(&p, &l)) if (l.pct && l.nums) return l.a; return -1; }
static void sv_bar(float y, float part, const float col[4])
{
    float bg[4]; rgba(bg, 0.93f, 0.92f, 0.90f, 0.16f); rect(SV_DX0, y - 2.5f, SV_DX1, y + 2.5f, bg, bg, 0);
    if (part <= 0.0f) return;
    if (part > 1.0f) part = 1.0f; if (part < 0.03f) part = 0.03f;   /* a little is still to be seen */
    const float x1 = SV_DX0 + (SV_DX1 - SV_DX0) * part;
    if (art_ok()) art_tint(ART_TAB, 0.09f, 0.09f + 0.80f * part, SV_DX0, y - 7.0f, x1, y + 7.0f, col, col); else rect(SV_DX0, y - 4.0f, x1, y + 4.0f, col, col, 0);
}
static void sv_back(int head)
{
    float c[4], d[4]; rgba(c, 0, 0, 0, 0.45f); rect(0, 0, s_vw, UIOV_VW_H, c, c, 0);   /* the game's menu behind it */
    s_dx = panel_in(SV.t_in) * 2.1f;
    if (art_ok()) {
        const float e = 8.0f / 580.0f;
        art_part(ART_PANEL, e, e, -60.0f, 0, SV_EDGE, UIOV_VW_H, 0.97f); art_part(ART_PANEL, e, 1, SV_EDGE, 0, SV_EDGE + 286.0f, UIOV_VW_H, 0.97f);
        rgba(c, 1, 1, 1, 0); rgba(d, 1, 1, 1, 0.96f);
        const float w = 1060.0f, a = 330.0f, b = 600.0f, y0 = -20.0f, y1 = 238.0f;   /* comes out of the dark behind the list */
        art_tint(head, a / w, b / w, a, y0, b, y1, c, d); art_tint(head, b / w, 1, b, y0, w, y1, d, d);
        const unsigned short* r = s_art_spr[ART_LOGO]; art_draw(ART_LOGO, 32.0f, 20.0f, 32.0f + 32.0f * r[2] / r[3], 52.0f, 1);
    } else {
        rgba(c, 0, 0, 0, 0.92f); rgba(d, 0, 0, 0, 0); rect(-60.0f, 0, 920.0f, UIOV_VW_H, c, c, 0); rect(920.0f, 0, 1000.0f, UIOV_VW_H, c, d, 1);
        text_draw("RESTRIKE", 8, 36.0f, 20.0f, 30.0f, C_BONE);
    }
}
static void sv_details(const uiov_save_row* r, int is_save)
{
    char t[160]; const float w = SV_DX1 - SV_DX0; float sz = 27.0f;
    const float tw = art_width(ART_BOLD, r->mission, sz); if (tw > w) { sz *= 0.99f * w / tw; if (sz < 18.0f) sz = 18.0f; }
    art_clip(ART_BOLD, r->mission, SV_DX0, 255.0f, w, sz, C_BONE);
    if (r->kind == UIOV_SV_EMPTY) { snprintf(t, sizeof t, "Your game goes to %s. Your other saves stay as they are.", r->name); art_wrap(ART_TEXT, t, SV_DX0, 285.0f, w, 14.4f, 20.0f, C_VAL); return; }
    snprintf(t, sizeof t, "%s%s%s", r->name, r->when[0] ? "  \xC2\xB7  " : "", r->when); art_text(ART_TEXT, t, SV_DX0, 283.0f, 13.2f, C_VAL);
    if (r->kind == UIOV_SV_UNREADABLE) { art_wrap(ART_TEXT, is_save ? "This save is damaged. You can overwrite it." : "This save is damaged and cannot be loaded.", SV_DX0, 318.0f, w, 14.4f, 20.0f, C_VAL); return; }
    const char* p = r->detail; SvLine l, pc, rep; int has_pc = 0, has_rep = 0;
    while (sv_line(&p, &l)) { if (l.pct && l.nums && !has_pc) { pc = l; has_pc = 1; } else if (!l.nums && l.value[0] && !has_rep) { rep = l; has_rep = 1; } }
    const float* karma = has_rep && sv_evil(rep.value) ? C_RED : C_BLUE; float y = 320.0f;
    if (has_pc || has_rep) {
        float x = SV_DX0;
        if (has_pc) {
            char n[16]; snprintf(n, sizeof n, "%d", pc.a); const int big = art_ok() ? ART_BIG : ART_BOLD;
            art_text(big, n, x, 336.0f, 62.0f, C_BONE); x += art_width(big, n, 62.0f) + 2.0f; art_text(big, "%", x, 347.0f, 32.0f, C_BONE); x += art_width(big, "%", 32.0f) + 12.0f;
            sv_bar(389.0f, pc.a / 100.0f, C_AMB);
        }
        float lw = 0;
        if (has_rep) { lw = art_width(ART_TEXT, rep.label, 13.0f) + 14.0f; art_textr(ART_TEXT, rep.label, SV_DX1, 338.0f, 13.0f, C_VAL); art_textr(ART_BOLD, rep.value, SV_DX1, 358.0f, 21.0f, karma); }
        if (has_pc) art_clip(ART_TEXT, pc.label, x, 338.0f, SV_DX1 - lw - x, 13.0f, C_VAL);   /* on the line of the other label: the ranks below it can be long */
        y = has_pc ? 418.0f : 396.0f;
    }
    p = r->detail;
    while (sv_line(&p, &l) && y < 600.0f) {
        if (l.pct || (!l.nums && l.value[0])) continue;
        if (!l.nums) { art_clip(ART_TEXT, l.label, SV_DX0, y, w, 14.4f, C_BONE); y += 30.0f; continue; }
        const float vw = art_width(ART_TEXT, l.value + l.rest, 14.4f); char n[24]; snprintf(n, sizeof n, "%.*s", l.rest, l.value);
        art_textr(ART_TEXT, l.value + l.rest, SV_DX1, y, 14.4f, C_MUTE); art_textr(ART_BOLD, n, SV_DX1 - vw, y, 14.4f, C_BONE);
        art_clip(ART_TEXT, l.label, SV_DX0, y, w - vw - art_width(ART_BOLD, n, 14.4f) - 12.0f, 14.4f, C_BONE);
        if (l.nums > 1 && l.b > 0) { sv_bar(y + 16.0f, (float)l.a / (float)l.b, karma); y += 40.0f; } else y += 30.0f;
    }
}
static void sv_foot(int can_load, int can_del, int is_save, int confirm, int more)
{
    static const char *const ud[] = { "\xE2\x86\x91", "\xE2\x86\x93" }, *const lr[] = { "\xE2\x86\x90", "\xE2\x86\x92" }, *const ud1[] = { "Up", "Down" }, *const lr1[] = { "Left", "Right" };
    static const char *const qe[] = { "Q", "E" }, *const en[] = { "Enter" }, *const del[] = { "Del" }, *const esc[] = { "Esc" };
    const int ar = art_ok(); float x = PN_X0; memset(s_foot_r, 0, sizeof s_foot_r);
    if (confirm) { x = foot_item(x, ar ? lr : lr1, 2, BT_LEFTRIGHT, -1, "Choose", 0); x = foot_item(x, en, 1, BT_BOTTOM, -1, "Confirm", 0); foot_item(x, esc, 1, BT_RIGHT, -1, "Back", 0); return; }
    x = foot_item(x, ar ? ud : ud1, 2, BT_UPDOWN, -1, "Choose", 0);
    if (more) x = foot_item(x, qe, 2, BT_L1, BT_R1, "Page", 0);
    if (can_load) x = foot_item(x, en, 1, BT_BOTTOM, -1, is_save ? "Save" : "Load", 0);
    if (can_del) x = foot_item(x, del, 1, BT_TOP, -1, "Delete", PF_RESET);
    foot_item(x, esc, 1, BT_RIGHT, -1, "Back", PF_CLOSE);
}
static void build_saves(void)
{
    static uiov_save_row rows[UIOV_SAVES_MAX_ROWS];   /* render thread only */
    lock();
    if (!SV.active) { unlock(); return; }
    const int is_save = SV.is_save, count = SV.count, sel = SV.sel, confirm = SV.confirm, csel = SV.csel, can_del = sv_can_delete(SV.sel);
    if (count > 0) memcpy(rows, SV.rows, (size_t)count * sizeof(uiov_save_row));
    /* the chosen one stays in sight, with the heading right above it */
    #define SVH(i) (rows[i].kind == UIOV_SV_HEADER ? SV_HH : SV_RH)
    const float room = SV_BOT - SV_TOP; int top = SV.scroll, end;
    if (top < 0 || top >= count) top = 0;
    { const int up = sel > 0 && rows[sel - 1].kind == UIOV_SV_HEADER ? sel - 1 : sel; if (top > up) top = up; }
    for (;;) { float h = 0; for (int i = top; i <= sel && i < count; i++) h += SVH(i); if (h <= room || top >= sel) break; top++; }
    { float h = 0; for (int i = top; i < count; i++) h += SVH(i); while (top > 0 && h + SVH(top - 1) <= room) { top--; h += SVH(top); } }
    { float h = 0; end = top; while (end < count && h + SVH(end) <= room) { h += SVH(end); end++; } if (end < count && end > top + 1 && rows[end - 1].kind == UIOV_SV_HEADER) end--; }
    SV.scroll = top; s_sv_vis_last = end - top > 0 ? end - top : 8;
    const uiov_save_row* cur = sel >= 0 && sel < count && rows[sel].kind != UIOV_SV_HEADER ? &rows[sel] : NULL;
    int head = ART_CITY;
    if (cur && cur->kind == UIOV_SV_SAVE) { const char* p = cur->detail; SvLine l; head = ART_PYLONS; while (sv_line(&p, &l)) if (!l.nums && sv_evil(l.value)) head = ART_PYLONS_RED; }
    sv_back(head);
    unlock();

    art_upper(ART_BOLD, is_save ? "Save Game" : "Load Game", PN_X0, 84.0f, 30.0f, C_BONE);
    s_sv_x0 = 18.0f; s_sv_x1 = 492.0f; for (int i = 0; i < UIOV_SAVES_MAX_ROWS; i++) s_sv_y0[i] = s_sv_y1[i] = -1.0f;
    float y = SV_TOP + (count > 0 && rows[top].kind == UIOV_SV_EMPTY ? 10.0f : 0.0f);   /* New Save has no heading above it */
    for (int i = top; i < end; i++) {
        const uiov_save_row* r = &rows[i];
        if (r->kind == UIOV_SV_HEADER) {
            art_upper(ART_BOLD, r->name, PN_X0, y + 20.0f, 13.0f, C_AMB); art_text(ART_BOLD, r->completion, PN_X0 + art_upperw(ART_BOLD, r->name, 13.0f) + 7.0f, y + 20.0f, 13.0f, C_MUTE);
            y += SV_HH; continue;
        }
        const int on = i == sel; char t[96]; float x1 = SV_X1;
        s_sv_y0[i] = y; s_sv_y1[i] = y + SV_RH - 0.01f;
        if (on) art_stroke(ART_SEL, 18.0f, y - 3.0f, 492.0f, y + SV_RH + 3.0f, confirm ? 0.55f : 1.0f);
        const int pc = r->kind == UIOV_SV_SAVE ? sv_percent(r) : -1;
        if (pc >= 0) { snprintf(t, sizeof t, "%d%%", pc); art_textr(ART_BOLD, t, x1, y + SV_RH * 0.5f, 17.0f, on ? C_INK : C_VAL); x1 -= art_width(ART_BOLD, t, 17.0f) + 14.0f; }
        const float tagw = r->newest ? art_width(ART_BOLD, "Newest", 11.0f) + 52.0f : 0.0f;
        const float nw = art_clip(on ? ART_BOLD : ART_TEXT, r->mission, PN_X0, y + 13.5f, x1 - PN_X0 - tagw, 15.2f, on ? C_INK : r->kind == UIOV_SV_UNREADABLE ? C_RED : C_BONE);
        if (tagw > 0) { const float tx = PN_X0 + nw + 10.0f; art_stroke(ART_ON, tx, y + 3.0f, tx + tagw - 10.0f, y + 23.0f, 1); art_text(ART_BOLD, "Newest", tx + 21.0f, y + 13.0f, 11.0f, C_INK); }
        if (r->kind == UIOV_SV_EMPTY) snprintf(t, sizeof t, "%s is free", r->name);
        else if (!strcmp(r->name, "Autosave")) snprintf(t, sizeof t, "%s", r->when);   /* the heading says what it is */
        else snprintf(t, sizeof t, "%s%s%s", r->name, r->when[0] ? "  \xC2\xB7  " : "", r->when);
        art_text(ART_TEXT, t, PN_X0, y + 31.5f, 12.0f, on ? C_INK : C_MUTE);
        y += SV_RH;
    }
    #undef SVH
    if (top > 0) art_text(ART_BOLD, art_ok() ? "\xE2\x96\xB4" : "^", 462.0f, SV_TOP + 12.0f, 15.0f, C_AMB);
    if (end < count) art_text(ART_BOLD, art_ok() ? "\xE2\x96\xBE" : "v", 462.0f, SV_BOT - 12.0f, 15.0f, C_AMB);

    if (cur) sv_details(cur, is_save);
    memset(s_sv_cbtn, 0, sizeof s_sv_cbtn);
    if (confirm && cur) {
        char q[96]; if (confirm == 2) snprintf(q, sizeof q, "Delete %s?", !strcmp(cur->name, "Autosave") ? "this autosave" : cur->name); else snprintf(q, sizeof q, "%s", cur->confirm[0] ? cur->confirm : "Overwrite this save?");
        art_text(ART_BOLD, q, SV_DX0, 617.0f, 17.0f, C_BONE);
        const char* const yn[2] = { confirm == 2 ? "Yes, delete" : "Yes, overwrite", "No" }; float x = SV_DX0;
        for (int i = 0; i < 2; i++) {
            const float w = art_width(ART_BOLD, yn[i], 15.0f) + 40.0f, by = 648.0f;
            if (i == csel) art_stroke(ART_TAB, x, by - 14.0f, x + w, by + 14.0f, 1);
            art_text(ART_BOLD, yn[i], x + 20.0f, by, 15.0f, i == csel ? C_INK : C_VAL);
            s_sv_cbtn[i][0] = x; s_sv_cbtn[i][1] = by - 16.0f; s_sv_cbtn[i][2] = x + w; s_sv_cbtn[i][3] = by + 16.0f; x += w + 26.0f;
        }
    }
    sv_foot(cur && (is_save || cur->kind == UIOV_SV_SAVE), can_del, is_save, confirm, top > 0 || end < count);
    s_dx = 0.0f;
}
/* local: comic skip. Black comes up in 350 ms, stays until the movie file is closed (at least 300, at most 5000 ms), then goes. */
#include "rsx_tvpip.h"
static float s_skip_black, s_skip_hint;
static int skip_tick(void)
{
#ifdef COMIC_SKIP_TEST
    static int init; if (!init) { init = 1; const char* e = getenv("CUTSCENE_SKIP"); if (e && *e) g_ui_comic_skip = atoi(e); }
#endif
    const ULONGLONG now = GetTickCount64(), dt = now - g_skip_t;
    static ULONGLONG t_in;
    float a = 0.0f;
    if (g_skip_state == 1) { a = dt < 350 ? dt / 350.0f : 1.0f; if (now - g_skip_seen > 2000) { g_skip_t = now; g_skip_state = 2; } t_in = 0; }
    else if (g_skip_state == 2) {
        a = 1.0f;
        if (!t_in && dt > 300 && (!g_fs_cutscene_open || dt > 5000)) t_in = now;
        if (t_in) { a = 1.0f - (now - t_in) / 500.0f; if (a <= 0.0f) { a = 0.0f; t_in = 0; g_skip_state = 0; } }
    } else t_in = 0;
    s_skip_black = a;
    g_audio_fade = 1.0f - a;
    /* the hint: for 4 s from the start of a comic and after every button press */
    float h = 0.0f;
    if (g_ui_comic_skip && !g_skip_state && now - g_skip_seen < 250) {
        const ULONGLONG t = now - g_skip_hint_t;
        h = g_skip_hold > 0.0f ? 1.0f : t < 4000 ? 1.0f : t < 4400 ? 1.0f - (t - 4000) / 400.0f : 0.0f;
    }
    s_skip_hint = h;
    return a > 0.0f || h > 0.0f;
}
static void skip_build(void)
{
    if (s_skip_hint > 0.0f) {
        const char *t0 = "Hold", *t1 = "to skip";
        const float sz = 22.0f, isz = 26.0f, a = s_skip_hint, w0 = text_width(t0, 4, sz), w1 = text_width(t1, 7, sz), pw = prompt_draw(BT_BOTTOM, "Space", -1, 0, isz, 0);
        const float w = w0 + w1 + pw + 48.0f, x0 = s_vw - 40.0f - w, y0 = UIOV_VW_H - 84.0f, y1 = y0 + 42.0f;
        float bg[4], fg[4], bl[4];
        rgba(bg, 0, 0, 0, 0.60f * a); rgba(fg, 0.95f, 0.95f, 0.95f, a); rgba(bl, 0.36f, 0.72f, 1.0f, a);
        rect(x0, y0, x0 + w, y1, bg, bg, 0);
        if (g_skip_hold > 0.0f) rect(x0, y1 - 4.0f, x0 + w * g_skip_hold, y1, bl, bl, 0);
        const float ty = y0 + 20.0f - sz * 0.62f;
        text_draw(t0, 4, x0 + 16.0f, ty, sz, fg);
        prompt_draw(BT_BOTTOM, "Space", x0 + 24.0f + w0, y0 + 8.0f + isz * 0.5f, isz, a);
        text_draw(t1, 7, x0 + 32.0f + w0 + pw, ty, sz, fg);
    }
    if (s_skip_black > 0.0f) { float c[4]; rgba(c, 0, 0, 0, s_skip_black); rect(0, 0, s_vw, UIOV_VW_H, c, c, 0); }
}
static void uiov_draw_list(ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh);
/* v212 F1 FPS counter: frames this overlay was drawn for (= presented guest frames), averaged over 0.5 s, top-left.
 * F1 again: the detailed one -- frame time, 1 % and 0.1 % lows of the last minute, a graph of the last frames, GPU time
 * (rsx_perfhud.h), processor use, video memory, sizes, and what holds the frame rate back. F1 once more: off. */
volatile int g_uiov_show_fps = 0;
#define HF_N 16384                       /* a minute at 270 FPS */
static float s_hf[HF_N]; static unsigned s_hf_i = 0, s_hf_n = 0;   /* frame times in ms, newest at s_hf_i - 1 */
static float s_hf_low1 = 0, s_hf_low01 = 0, s_hf_cpu = 0;
static int hf_cmp(const void* a, const void* b) { const float x = *(const float*)a, y = *(const float*)b; return x < y ? 1 : x > y ? -1 : 0; }
/* lows: the mean of the slowest 1 % (0.1 %) of the frames of the last 60 seconds, as a frame rate */
static void hf_lows(void)
{
    static float t[HF_N]; unsigned n = 0; double ms = 0;
    while (n < s_hf_n && ms < 60000.0) { t[n] = s_hf[(s_hf_i - 1u - n) & (HF_N - 1)]; ms += t[n++]; }
    s_hf_low1 = s_hf_low01 = 0;
    if (n < 100) return;
    /* only the slowest hundredth has to be in order: keep it at the front, everything faster goes behind it */
    const unsigned k1 = (n + 99) / 100, k01 = (n + 999) / 1000; unsigned lo = 0, hi = n - 1;
    while (lo < hi) {
        const float pv = t[(lo + hi) / 2]; unsigned i = lo, j = hi;
        for (;;) { while (t[i] > pv) i++; while (t[j] < pv) j--; if (i >= j) break; const float q = t[i]; t[i++] = t[j]; t[j--] = q; }
        if (k1 - 1 <= j) hi = j; else lo = j + 1;
    }
    qsort(t, k1, sizeof t[0], hf_cmp);
    double s = 0; for (unsigned i = 0; i < k1; i++) { s += t[i]; if (i + 1 == k01) s_hf_low01 = (float)(1000.0 * k01 / s); }
    s_hf_low1 = (float)(1000.0 * k1 / s);
}
static void hf_cpu(void)   /* processor use of the whole PC, as the Task Manager counts it */
{
    static ULONGLONG i0, a0; FILETIME i, k, u;
    if (!GetSystemTimes(&i, &k, &u)) return;
    const ULONGLONG in = ((ULONGLONG)i.dwHighDateTime << 32) | i.dwLowDateTime,
                    al = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
    if (a0 && al > a0) s_hf_cpu = (float)(100.0 * (1.0 - (double)(in - i0) / (double)(al - a0)));
    i0 = in; a0 = al;
}
static void hf_frame(float ms)
{
    static int was = 0;
    if (g_uiov_show_fps != 2) { was = 0; return; }
    if (!was) { was = 1; s_hf_i = s_hf_n = 0; s_hf_low1 = s_hf_low01 = 0; hf_cpu(); return; }   /* starts counting when it is opened */
    if (ms > 1000.0f) return;   /* loading, window moved */
    s_hf[s_hf_i & (HF_N - 1)] = ms; s_hf_i++; if (s_hf_n < HF_N) s_hf_n++;
}
/* rsx_pace.h: a picture goes to the screen, at this time in ms. Timed there and not while the overlay is drawn, which happens at a
 * different moment of every frame: the graph then showed differences the screen never had. */
void uiov_frame_shown(double ms) { static double last = 0; if (last > 0) hf_frame((float)(ms - last)); last = ms; }
static double s_fps_val = 0.0;
static void fps_log(double v)   /* PS3_TELEM: how steady the shown number is, every 10 s */
{
    static int on = -1; if (on < 0) { const char* e = getenv("PS3_TELEM"); on = e && *e == '1'; }
    static double lo = 1e9, hi = 0, sum = 0; static int k = 0;
    if (!on) return;
    if (v < lo) lo = v; if (v > hi) hi = v; sum += v;
    if (++k < 20) return;
    fprintf(stderr, "[FPSSHOWN] 10 s of the counter: %.1f to %.1f, mean %.1f%c", lo, hi, sum / k, 10); lo = 1e9; hi = sum = 0; k = 0;
}
static void fps_tick(void)
{
    static LARGE_INTEGER f, t0; static unsigned n = 0;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); t0 = t;
        { const char* e = getenv("UI_FPS"); if (e && *e == '1') g_uiov_show_fps = 1; }   /* counter on from the start (benches); F1 as before */ }
    n++;
    const double dt = (double)(t.QuadPart - t0.QuadPart) / (double)f.QuadPart;
    if (dt >= 0.5) { s_fps_val = n / dt; n = 0; t0 = t; fps_log(s_fps_val); if (g_uiov_show_fps == 2) { hf_lows(); hf_cpu(); } }
}
/* local (2026-12-20) REC key (F7, rsx_d3d12_backend.c WndProc): records the same profile as "Profile inFamous.cmd" -- the
 * frame/job timeline (ps3_ftrace.h) and the main thread's call chains every 1 ms (ppu_loader.cpp) -- into
 * _bench\runs\cap\prof-<date>-<time>.*, until F7 again or 8 minutes. Off: nothing runs; one test per frame here. */
#include "ps3emu/ps3_ftrace.h"
volatile int g_rec_req = 0;
extern int ps3_prof_live_start(const char* path, const char* pc_path);
extern void ps3_prof_live_stop(void);
static int s_rec = 0;   /* 0 off, 1 recording, 2 saving, 3 "saved" message */
static ULONGLONG s_rec_t0 = 0, s_rec_until = 0;
static char s_rec_name[64];
static void rec_tick(void)
{
    if (!g_rec_req && !s_rec) return;
    const ULONGLONG now = GetTickCount64();
    const int req = g_rec_req; g_rec_req = 0;
    if (req && s_rec == 0) {
        CreateDirectoryA("_bench", NULL); CreateDirectoryA("_bench\\runs", NULL); CreateDirectoryA("_bench\\runs\\cap", NULL);
        SYSTEMTIME st; GetLocalTime(&st);
        snprintf(s_rec_name, sizeof s_rec_name, "prof-%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        char rel[128], base[1024], path[1100];
        snprintf(rel, sizeof rel, "_bench\\runs\\cap\\%s", s_rec_name);
        if (!GetFullPathNameA(rel, sizeof base, base, NULL)) snprintf(base, sizeof base, "%s", rel);
        snprintf(path, sizeof path, "%s.info.txt", base);
        FILE* f = fopen(path, "w");
        if (f) { char exe[1024]; exe[0] = 0; GetModuleFileNameA(NULL, exe, sizeof exe);
            fprintf(f, "REC key profile\nexe %s\nstarted %02u:%02u:%02u\n", exe, st.wHour, st.wMinute, st.wSecond); fclose(f); }
        snprintf(path, sizeof path, "%s.ftrace.txt", base);
        if (!ps3_ft_live_start(path, 480.0, 32u << 20)) { fprintf(stderr, "[REC] could not start the trace%c", 10); return; }
        snprintf(path, sizeof path, "%s.chain.bin", base);
        { char pc[1100]; snprintf(pc, sizeof pc, "%s.pc.bin", base); ps3_prof_live_start(path, pc); }
        { extern void (*g_zone_dump)(void); if (g_zone_dump) g_zone_dump(); }   /* streaming state at the press (zone_load.cpp) */
        s_rec = 1; s_rec_t0 = now;
        return;
    }
    if (s_rec == 1 && (req || ps3_ft_live_state() != 1)) {   /* F7 again, or 8 minutes / buffer full */
        ps3_prof_live_stop();
        ps3_ft_dump_bg();
        s_rec = 2;
        fprintf(stderr, "[REC] stopped after %.0f s%c", (now - s_rec_t0) / 1000.0, 10);
        return;
    }
    if (s_rec == 2 && ps3_ft_live_state() == 0) { s_rec = 3; s_rec_until = now + 6000; return; }
    if (s_rec == 3 && (now > s_rec_until || req)) s_rec = 0;
}
#define PANEL_OPEN ((s_menu_open && !s_menu_quitonly) || s_tr_open)
#define HP_W 268.0f   /* the detailed counter's panel */
#define HP_H 172.0f
static void rec_build(void)
{
    if (!s_rec) return;
    char t[64];
    if (s_rec == 1) { const unsigned sec = (unsigned)((GetTickCount64() - s_rec_t0) / 1000);
        snprintf(t, sizeof t, "REC %u:%02u   F7 = stop", sec / 60, sec % 60); }
    else if (s_rec == 2) snprintf(t, sizeof t, "Saving profile...");
    else snprintf(t, sizeof t, "Profile saved");
    const float sz = 22.0f, w = text_width(t, (int)strlen(t), sz), y = g_uiov_show_fps == 2 ? 16.0f + HP_H + 8.0f : g_uiov_show_fps ? 64.0f : 16.0f;
    const float x = PANEL_OPEN ? s_vw - 16.0f - w - 24.0f : 16.0f;   /* beside the menu, like the counter */
    float bg[4], fg[4];
    rgba(bg, 0, 0, 0, 0.55f); rect(x, y, x + w + 24.0f, y + 36.0f, bg, bg, 0);
    if (s_rec == 1) rgba(fg, 1.0f, 0.42f, 0.38f, 1); else rgba(fg, 0.55f, 1.0f, 0.55f, 1);
    text_draw(t, (int)strlen(t), x + 12.0f, y + 18.0f - sz * 0.62f, sz, fg);
}
static void fps_col(float fg[4])
{
    if (s_fps_val >= 58.0) rgba(fg, 0.55f, 1.0f, 0.55f, 1); else if (s_fps_val >= 45.0) rgba(fg, 1.0f, 0.9f, 0.4f, 1); else rgba(fg, 1.0f, 0.5f, 0.45f, 1);
}
static void hud_text(float x, float y, float sz, const float col[4], int right, const char* fmt, ...)
{
    char t[96]; va_list a; va_start(a, fmt); vsnprintf(t, sizeof t, fmt, a); va_end(a);
    const int n = (int)strlen(t); text_draw(t, n, right ? x - text_width(t, n, sz) : x, y, sz, col);
}
static void hud_detail(void)
{
    extern volatile float g_hud_gpu_ms; extern volatile unsigned g_hud_vram_mb, g_hud_vram_max, g_hud_size[4];   /* rsx_perfhud.h */
    const float x0 = PANEL_OPEN ? s_vw - 16.0f - HP_W : 16.0f, y0 = 16.0f, x1 = x0 + HP_W, l = x0 + 12.0f, r = x1 - 12.0f;
    float bg[4], fg[4], wt[4], gr[4], c[4];
    rgba(bg, 0, 0, 0, 0.62f); rect(x0, y0, x1, y0 + HP_H, bg, bg, 0);
    rgba(wt, 0.97f, 0.97f, 0.97f, 1); rgba(gr, 0.70f, 0.73f, 0.77f, 1); fps_col(fg);
    const float ms = s_fps_val > 0.0 ? (float)(1000.0 / s_fps_val) : 0.0f;
    hud_text(l, y0 + 6.0f, 25.0f, fg, 0, "%.0f FPS", s_fps_val);
    hud_text(r, y0 + 11.0f, 18.0f, wt, 1, "%.1f ms", ms);
    hud_text(l, y0 + 40.0f, 15.0f, gr, 0, "1%% low"); hud_text(x0 + HP_W * 0.47f, y0 + 40.0f, 15.0f, wt, 1, s_hf_low1 > 0 ? "%.0f" : "-", s_hf_low1);
    hud_text(x0 + HP_W * 0.55f, y0 + 40.0f, 15.0f, gr, 0, "0.1%% low"); hud_text(r, y0 + 40.0f, 15.0f, wt, 1, s_hf_low01 > 0 ? "%.0f" : "-", s_hf_low01);
    {   /* the last 244 frames as a line, newest on the right; higher = longer */
        const float gy0 = y0 + 62.0f, gy1 = gy0 + 48.0f, gh = gy1 - gy0; const int n = (int)(r - l) + 1; static LPt p[512];
        double sum = 0; int m = 0;
        for (int i = 0; i < n && i < 512 && i < (int)s_hf_n; i++) { const float f = s_hf[(s_hf_i - 1u - (unsigned)i) & (HF_N - 1)]; sum += f; m++; }
        /* a fixed scale, the one MSI Afterburner uses: zoomed in to the frame times of the moment, jumps of 1 ms looked like stutter */
        const float mean = m ? (float)(sum / m) : 0, top = 50.0f;
        rgba(c, 1, 1, 1, 0.05f); rect(l, gy0, r, gy1, c, c, 0);
        rgba(c, 1, 1, 1, 0.09f); for (int i = 0; i <= 5; i++) { const float y = gy0 + gh * 0.20f * (float)i; rect(l, y - 0.35f, r, y + 0.35f, c, c, 0); }
        if (fabsf(mean - 16.667f) > 3.0f) { const float y = gy1 - gh * 16.667f / top; rgba(c, 1, 1, 1, 0.28f); rect(l, y - 0.35f, r, y + 0.35f, c, c, 0); hud_text(l + 2.0f, y - 12.5f, 11.0f, gr, 0, "60 FPS"); }
        for (int i = 0; i < m; i++) {
            const float f = s_hf[(s_hf_i - 1u - (unsigned)i) & (HF_N - 1)], h = f >= top ? gh : gh * f / top, a = i > n - 45 ? 0.15f + 0.85f * (float)(n - 1 - i) / 44.0f : 1.0f;
            p[i].x = r - (float)i; p[i].y = gy1 - h;
            if (f > mean * 2.5f && f > 12.0f) rgba(p[i].c, 1.0f, 0.42f, 0.38f, a); else if (f > mean * 1.5f && f > 8.0f) rgba(p[i].c, 1.0f, 0.80f, 0.35f, a); else rgba(p[i].c, 0.45f, 0.80f, 1.0f, a);
        }
        if (m > 1) line_strip(p, m, 1.1f);
        hud_text(r - 2.0f, gy0 + 0.5f, 11.0f, gr, 1, "%.0f ms", top);
    }
    const float gpu = g_hud_gpu_ms;
    if (gpu > 0) hud_text(l, y0 + 115.0f, 15.0f, wt, 0, "GPU %.1f ms", gpu); else hud_text(l, y0 + 115.0f, 15.0f, gr, 0, "GPU -");
    hud_text(r, y0 + 115.0f, 15.0f, wt, 1, "CPU %.0f%%", s_hf_cpu);
    if (g_hud_vram_max) hud_text(l, y0 + 133.0f, 15.0f, gr, 0, "VRAM %.1f / %.1f GB", g_hud_vram_mb / 1024.0f, g_hud_vram_max / 1024.0f);
    if (g_hud_size[0] != g_hud_size[2]) hud_text(r, y0 + 134.5f, 13.0f, gr, 1, "%up to %up", g_hud_size[1], g_hud_size[3]);
    else if (g_hud_size[1]) hud_text(r, y0 + 134.5f, 13.0f, gr, 1, "%up", g_hud_size[1]);
    /* what a frame waits for: the GPU when its own work fills the frame, else the limit or the screen when one is reached */
    /* steady: the share of the frame the GPU works, averaged over ~0.6 s; another answer must hold for a second, and has to be clear of the border */
    static float share = 0; static int is = 0, nx = 0; static ULONGLONG at = 0, since = 0; const ULONGLONG tn = GetTickCount64();
    if (gpu > 0 && ms > 0) {
        const float s = gpu / ms > 1.2f ? 1.2f : gpu / ms, dt = (float)(tn - at); if (!at || dt > 2000.0f) share = s; else share += (s - share) * (dt / (dt + 600.0f)); at = tn;
        const float up = is == 2 ? 0.90f : 0.95f, lo = is == 0 ? 0.87f : 0.82f; const int k = share >= up ? 2 : share >= lo ? 1 : 0;   /* 0 CPU, 1 both, 2 GPU */
        if (k == is) nx = k; else if (k != nx) { nx = k; since = tn; } else if (tn - since > 1000) is = k;
    } else is = 0;
    static const char* const k_lim[3] = { "CPU", "CPU and GPU", "GPU" }; const char* w = k_lim[is];
    if (is != 2) {
        DEVMODEW dm; static float hz = 0; static ULONGLONG hz_t = 0; const ULONGLONG now = GetTickCount64();
        if (now - hz_t > 5000) { hz_t = now; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm; hz = EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm) ? (float)dm.dmDisplayFrequency : 0; }
        if (g_ui_fps_cap > 1 && s_fps_val > g_ui_fps_cap * 0.985) w = "frame rate limit";
        else if ((g_set_vsync == 1 || rsx_back_buffers() == 2) && hz > 1)   /* two buffers wait for the screen even with VSync off; a frame that misses a refresh waits for the next one: 165 Hz gives 165, 82.5, 55, 41.3 */
            for (int d = 1; d <= 4; d++) if (fabs(s_fps_val - hz / d) < hz / d * 0.015) { static char vs[48];
                const char* nm = g_set_vsync == 1 ? "VSync" : "screen"; if (d == 1) w = nm; else { snprintf(vs, sizeof vs, "%s (%.0f Hz / %d)", nm, hz, d); w = vs; } break; }
    }
    if (ms > 0) hud_text(l, y0 + 151.0f, 15.0f, gr, 0, "Limited by: %s", w);
}
static void fps_build(void)
{
    rec_build();
    if (!g_uiov_show_fps) return;
    if (g_uiov_show_fps == 2) { hud_detail(); return; }
    char t[32]; snprintf(t, sizeof t, "%.0f FPS", s_fps_val);
    const float sz = 26.0f, w = text_width(t, (int)strlen(t), sz);
    float bg[4], fg[4];
    if (PANEL_OPEN) {   /* the settings panel is on the left: top right instead */
        const float x = s_vw - 16.0f - w - 24.0f;
        rgba(bg, 0, 0, 0, 0.55f); rect(x, 16.0f, x + w + 24.0f, 56.0f, bg, bg, 0); fps_col(fg);
        text_draw(t, (int)strlen(t), x + 12.0f, 36.0f - sz * 0.62f, sz, fg); return;
    }
    rgba(bg, 0, 0, 0, 0.55f); rect(16.0f, 16.0f, 16.0f + w + 24.0f, 16.0f + 40.0f, bg, bg, 0);
    fps_col(fg);
    text_draw(t, (int)strlen(t), 28.0f, 16.0f + 20.0f - sz * 0.62f, sz, fg);
}
static void uiov_draw_list(ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh);
static void fps_only(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh, DXGI_FORMAT rtfmt)
{
    if ((!g_uiov_show_fps && !s_rec) || (g_photo_on && !g_photo_text) || !font_load() || !gfx_init(dev, rtfmt)) return;
    s_k = bbh / UIOV_VW_H; s_vw = bbw / s_k;
    s_vbi = (s_vbi + 1) % UIOV_FRAMES;
    s_v = s_vbmap[s_vbi]; s_nv = 0;
    fps_build();
    if (s_nv) uiov_draw_list(cl, rtv, bbw, bbh);
}
void uiov_render(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                 unsigned bbw, unsigned bbh, DXGI_FORMAT rtfmt, HWND hwnd)
{
    fps_tick();   /* v212 */
    rec_tick();   /* local REC key (F7) */
    chord_take();
    /* v194: settings menu / pause hint (when no system dialog is up) */
    if (!D.active && font_load()) {
        uiov_attach_hwnd(hwnd); art_start();
        s_k = bbh / UIOV_VW_H; s_vw = bbw / s_k;
        const int photo = photo_ui_tick(hwnd);
        int want = photo | saves_tick(hwnd, bbw, bbh);
        if (!s_sv_open && !g_photo_on) {
            want |= s_menu_open ? 0 : tr_tick(hwnd, bbw, bbh);   /* F10 trainer page / active-cheat line */
            if (!s_tr_open) want |= menu_tick(hwnd, bbw, bbh);
            want |= skip_tick();
            want |= hint_tick();
        }
        want |= tv_tick();   /* also under the save list, to fade out */
        if (want && gfx_init(dev, rtfmt)) {
            s_last_draw_ms = GetTickCount64();
            s_vbi = (s_vbi + 1) % UIOV_FRAMES;
            s_v = s_vbmap[s_vbi]; s_nv = 0;
            tv_build();
            if (s_sv_open) build_saves();
            else if (g_photo_on) photo_build();
            else {
                skip_build();
                if (s_tr_open) build_trainer();
                else if (s_menu_open) build_menu();
                else { if (s_hint_on) build_hint(); if (!s_pause_on) tr_hud_build(); if (s_tp_on) build_tp_key(); if (s_pk_on) build_pause_keys(); hint_build(); }   /* v238 */
            }
            if (!g_photo_on || g_photo_text) fps_build();   /* v212 */
            if (s_nv) uiov_draw_list(cl, rtv, bbw, bbh);
            tv_draw(dev, cl, rtv, bbw, bbh, rtfmt);
            return;
        }
    }
    ULONGLONG now = GetTickCount64();
    s_last_draw_ms = now;
    if (s_cs_ready != 2) { fps_only(dev, cl, rtv, bbw, bbh, rtfmt); return; }   /* no dialog was ever opened */
    lock();
    int active = D.active;
    float a_close = 0.0f;
    if (!active && D.t_close && now - D.t_close < 140) a_close = D.fade_close * (1.0f - (now - D.t_close) / 140.0f);
    /* v168: nothing on screen and no answering key to wait for -> no input polling (XInputGetState on empty
     * slots is slow and this runs every frame). */
    if (!active && !D.held && a_close <= 0.0f) { unlock(); fps_only(dev, cl, rtv, bbw, bbh, rtfmt); return; }
    /* input */
    unsigned in = read_input(hwnd);
    /* v168 FIX: 'held' only covers the key that ANSWERED the dialog, until it is released (v164 re-armed it on
     * every later Space/C/X/Z/Enter/Esc press after any dialog -> the game saw a neutral pad: no jump, WASD dropped). */
    if (!active && D.held && (!(in & (IN_OK | IN_BACK)) || now - D.t_close > 3000)) D.held = 0;
    BtnRect br[2]; int nb = 0;
    if (active && now - D.t_open > 200) {
        unsigned prev = D.prev == 0xFFFFFFFFu ? in : D.prev;
        unsigned dn = in & ~prev;
        D.prev = in;
        if (D.kind == 2 && (dn & (IN_LEFT | IN_RIGHT | IN_TAB))) D.sel ^= 1;
        int answer = 0;
        if (dn & IN_OK)   answer = (D.kind == 2 && D.sel == 1) ? 2 : 1;
        if (dn & IN_BACK) answer = D.kind == 2 ? 2 : 1;
        /* mouse: hover selects, click answers (positions from the last frame's layout) */
        static int s_lbtn;
        int lb = (hwnd && GetForegroundWindow() == hwnd && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) ? 1 : 0;
        POINT pt; RECT rc;
        if (hwnd && s_nb && GetCursorPos(&pt) && ScreenToClient(view_of(hwnd), &pt) && GetClientRect(view_of(hwnd), &rc) && rc.bottom > 0) {
            float vx = pt.x * (UIOV_VW_H / (float)rc.bottom), vy = pt.y * (UIOV_VW_H / (float)rc.bottom);
            vx *= ((float)rc.bottom / rc.right) * ((float)bbw / bbh);   /* client aspect may differ from backbuffer */
            for (int i = 0; i < s_nb; i++)
                if (vx >= s_br[i].x0 && vx <= s_br[i].x1 && vy >= s_br[i].y0 && vy <= s_br[i].y1) {
                    static POINT s_last; if (pt.x != s_last.x || pt.y != s_last.y) D.sel = i;
                    s_last = pt;
                    if (lb && !s_lbtn) answer = (D.kind == 2 && i == 1) ? 2 : 1;
                }
        }
        s_lbtn = lb;
        if (answer) {
            D.result = answer; D.active = 0; D.t_close = now; D.need_clear = 1; D.held = 1;
            D.fade_close = 1.0f; memcpy(D.last_msg, D.msg, sizeof D.msg); D.last_kind = D.kind; D.last_sel = answer == 2 && D.kind == 2 ? 1 : 0;
            fprintf(stderr, "[uiov] dialog answered: %s\n", answer == 1 ? (D.kind == 2 ? "YES" : "OK") : "NO");
            active = 0; a_close = 1.0f;
        }
        if (!active) s_nb = 0;
    } else if (active) {
        D.prev = D.prev == 0xFFFFFFFFu ? in : D.prev;
    }
    if (!active && a_close <= 0.0f) { unlock(); fps_only(dev, cl, rtv, bbw, bbh, rtfmt); return; }
    char msg[2048]; int kind, sel; float alpha, grow = 1.0f;
    if (active) {
        memcpy(msg, D.msg, sizeof msg); kind = D.kind; sel = D.sel;
        float t = (now - D.t_open) / 180.0f; if (t > 1) t = 1;
        alpha = 1.0f - (1.0f - t) * (1.0f - t);
        grow = 0.85f + 0.15f * alpha; if (t >= 1) grow = 1.0f;
    } else { memcpy(msg, D.last_msg, sizeof msg); kind = D.last_kind; sel = D.last_sel; alpha = a_close; }
    unlock();

    if (!font_load() || !gfx_init(dev, rtfmt)) return;
    s_vbi = (s_vbi + 1) % UIOV_FRAMES;
    s_v = s_vbmap[s_vbi]; s_nv = 0;
    s_k = bbh / UIOV_VW_H; s_vw = bbw / s_k;
    nb = build_dialog(msg, kind, sel, alpha, grow, br);
    s_nb = active ? nb : 0;                      /* button rects for next frame's mouse test */
    if (s_nb) memcpy(s_br, br, sizeof(BtnRect) * s_nb);
    fps_build();   /* v212 */
    if (!s_nv) return;
    uiov_draw_list(cl, rtv, bbw, bbh);
}
static void uiov_draw_list(ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh)
{
    if (!s_tex_uploaded) {
        D3D12_TEXTURE_COPY_LOCATION dst = {0}, src = {0};
        dst.pResource = s_tex; dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src.pResource = s_tex_up; src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        src.PlacedFootprint.Footprint.Width = s_aw; src.PlacedFootprint.Footprint.Height = s_ah;
        src.PlacedFootprint.Footprint.Depth = 1; src.PlacedFootprint.Footprint.RowPitch = s_aw * 4;
        cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
        D3D12_RESOURCE_BARRIER b = {0};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = s_tex;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        cl->lpVtbl->ResourceBarrier(cl, 1, &b);
        s_tex_uploaded = 1;
    }
    {   /* sets 1 and 3 have the pictures, 2 and 3 the icons */
        D3D12_CPU_DESCRIPTOR_HANDLE h, a1, a3, i2, i3; RSX_D3D12_CPU_HEAP_START(s_heap)(s_heap, &h); a1 = a3 = i2 = i3 = h;
        a1.ptr += (SIZE_T)4 * s_srv_inc; a3.ptr += (SIZE_T)10 * s_srv_inc; i2.ptr += (SIZE_T)8 * s_srv_inc; i3.ptr += (SIZE_T)11 * s_srv_inc;
        art_upload(s_dev, cl, a1, a3); ico_upload(s_dev, cl, i2, i3); }
    D3D12_VIEWPORT vp = { 0, 0, (float)bbw, (float)bbh, 0, 1 };
    D3D12_RECT sc = { 0, 0, (LONG)bbw, (LONG)bbh };
    cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
    cl->lpVtbl->RSSetViewports(cl, 1, &vp);
    cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
    cl->lpVtbl->SetGraphicsRootSignature(cl, s_rs);
    cl->lpVtbl->SetDescriptorHeaps(cl, 1, &s_heap);
    D3D12_GPU_DESCRIPTOR_HANDLE gh; RSX_D3D12_GPU_HEAP_START(s_heap)(s_heap, &gh); gh.ptr += (UINT64)(3 * ((art_ok() ? 1 : 0) + (ico_ok() ? 2 : 0))) * s_srv_inc;
    cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, gh);
    float so[4] = { 2.0f / s_vw, 2.0f / UIOV_VW_H, 0, 0 };
    cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 4, so, 0);
    cl->lpVtbl->SetPipelineState(cl, s_pso);
    cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D12_VERTEX_BUFFER_VIEW vbv;
    vbv.BufferLocation = s_vb[s_vbi]->lpVtbl->GetGPUVirtualAddress(s_vb[s_vbi]);
    vbv.SizeInBytes = s_nv * sizeof(UVert); vbv.StrideInBytes = sizeof(UVert);
    cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
    cl->lpVtbl->DrawInstanced(cl, s_nv, 1, 0, 0);
}

#else  /* !_WIN32: no overlay; cellMsgDialog keeps its non-interactive behaviour */
int  uiov_dialog_available(void) { return 0; }
unsigned long long uiov_last_draw_ms(void) { return 0; }
void uiov_dialog_open(const char* m, int k, int d) { (void)m; (void)k; (void)d; }
int  uiov_dialog_result(void) { return 0; }
void uiov_dialog_close(void) {}
int  uiov_pad_gate(void) { return 0; }
void uiov_saves_open(int is_save, const uiov_save_row* rows, int count, int initial_sel)
{ (void)is_save; (void)rows; (void)count; (void)initial_sel; }
int  uiov_saves_result(int* out_index) { if (out_index) *out_index = -1; return -1; }
void uiov_saves_close(void) {}
int  uiov_is_closing(void) { return 0; }
#endif
