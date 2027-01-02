/* rsx_ui_photo.h (part of rsx_ui_overlay.c) -- Photo Mode: its key, the help on screen, the menu of
 * filters and frames, and the words that belong to some frames. What it does: infamous-recomp/photo_mode.h. */
#include "../input/photo_input.h"
volatile int g_photo_on = 0;      /* main thread: it is open */
volatile int g_photo_req = 0;     /* render thread: open or close it */
volatile int g_photo_text = 1;    /* the help is shown */
volatile int g_photo_menu = 0;    /* main thread: the menu of filters and frames is open */
volatile int g_photo_row = 0, g_photo_look[PHOTO_ROWS] = PHOTO_LOOK_FIRST;   /* its row, the values (photo_input.h) */
volatile int g_photo_speed = 2; volatile float g_photo_fov = 0.0f;
static int photo_gate(void)   /* uiov_pad_gate (main thread): the pad is not the game's, nor is the press that closed it */
{
    static int was, clear; static ULONGLONG t;
    if (g_photo_on) { was = 1; return 1; }
    if (was) { was = 0; clear = 1; t = GetTickCount64(); }
    if (t && GetTickCount64() - t < 250) return 1;
    if (clear) { clear = 0; return 2; }
    return 0;
}
volatile int g_photo_key_set = 0;  /* the settings menu changed PHOTO_KEY (it is above this in the file) */
static int photo_key_of(const char* v)
{
    if (v && (v[0] == 'F' || v[0] == 'f')) { const int n = atoi(v + 1); if (n >= 2 && n <= 9) return VK_F1 + n - 1; }
    return v && *v ? 0 : VK_F2;
}
static int photo_key(void)
{
    static int key, seen = -1; const int set = g_photo_key_set;
    if (seen != set) { seen = set; key = photo_key_of(getenv("PHOTO_KEY")); }
    return g_uiov_trainer ? key : 0;   /* without the trainer nobody ticks it */
}
static int photo_ui_tick(HWND hwnd)   /* 1 = something to draw */
{
    static int was; const int vk = photo_key(), down = vk && hwnd && GetForegroundWindow() == hwnd && (GetAsyncKeyState(vk) & 0x8000) != 0;
    const int press = vk && ((down && !was) || (s_chord & CH_PHOTO)); was = down;
    if (g_photo_on) { if (press || (s_chord & CH_TAP)) g_photo_req = 1; s_chord = 0; return g_photo_text || g_photo_look[PHOTO_R_FRAME]; }
    if (press && !D.active && !s_menu_open && !s_tr_open && !s_sv_open && !g_fs_cutscene_open) { extern volatile int g_input_kbm; if (down) g_input_kbm = 1; g_photo_req = 1; }   /* by its key: the keys count until the controller is used */
    return 0;
}
static const char* const k_photo_filter[PHOTO_FILTERS] = { "None", "Comic", "Ink Wash", "Hero", "Infamous", "Front Page", "Pirate TV", "Surveillance", "Old Photo", "Noir",
    "Ray Sphere", "The Warren", "Neon District", "Historic District", "Only Blue", "Only Red", "Stencil", "Bleached" };   /* the order of rsx_photofx.h */
static const char* const k_photo_frame[PHOTO_FRAMES] = { "None", "Comic Panel", "Comic Page", "Brush", "Ink Stains", "Blue Lightning", "Red Lightning", "Two Karmas", "Torn Paper",
    "Instant Photo", "Film Strip", "Front Page", "Viewfinder", "Old TV", "Wanted", "Quarantine", "Burnt", "Taped Print", "Cinema", "Mission Report" };
static void photo_mid(int f, const char* t, float x, float y, float sz, const float c[4]) { art_text(f, t, x - art_width(f, t, sz) * 0.5f, y, sz, c); }
/* the words on a frame; the places are those of rsx_photofx.h. "Variation" picks another line */
static void photo_words(void)
{
    const int shape = photo_row_step(PHOTO_R_SHAPE, g_photo_look[PHOTO_R_SHAPE], 0) - 1; const float mid = s_vw * 0.5f; float c[4]; char t[64];
    switch (g_photo_look[PHOTO_R_FRAME]) {
    case 9: {
        static const char* const w[9] = { "Empire City", "The Neon", "The Warren", "Historic District", "Quarantine, day 1", "Lights back on", "Rooftops", "Before the blast", "After the blast" };
        rgba(c, 0.13f, 0.13f, 0.16f, 0.92f); photo_mid(ART_TEXT, w[shape], mid, 660.0f, 30.0f, c); break; }
    case 10:
        rgba(c, 0.93f, 0.60f, 0.16f, 0.95f);
        for (int i = 0; i * 330.0f + 40.0f < s_vw; i++) { const float x = i * 330.0f + 40.0f;
            snprintf(t, sizeof t, "%d", shape * 4 + i + 1); art_text(ART_BOLD, t, x, 48.0f, 12.0f, c); snprintf(t, sizeof t, "%dA", shape * 4 + i + 1); art_text(ART_BOLD, t, x + 150.0f, 48.0f, 12.0f, c);
            art_text(ART_BOLD, "EMPIRE 400", x + 40.0f, 672.0f, 12.0f, c); }
        break;
    case 11: {
        static const char* const w[9] = { "Hero or menace?", "City still cut off", "Lights back on in the Neon", "Who is the man with the lightning?", "Blast levels six blocks", "Quarantine: no way out",
            "Reapers seen downtown", "Trains are running again", "He saved us all" };
        rgba(c, 0.07f, 0.07f, 0.07f, 0.95f); photo_mid(ART_BOLD, "THE EMPIRE CITY HERALD", mid, 37.0f, 36.0f, c);
        art_text(ART_TEXT, "Late edition", 50.0f, 70.0f, 11.0f, c); photo_mid(ART_TEXT, "Printed inside the quarantine", mid, 70.0f, 11.0f, c); art_textr(ART_TEXT, "50 cents", s_vw - 50.0f, 70.0f, 11.0f, c);
        art_upper(ART_BOLD, w[shape], mid - art_upperw(ART_BOLD, w[shape], 31.0f) * 0.5f, 102.0f, 31.0f, c); break; }
    case 12:
        rgba(c, 0.96f, 0.97f, 0.95f, 0.92f); snprintf(t, sizeof t, "1/%d    F%s    ISO %d", 60 << (shape % 4), shape % 3 == 0 ? "2.8" : shape % 3 == 1 ? "4.0" : "5.6", 200 << (shape % 4));
        { float d[4]; rgba(d, 0, 0, 0, 0.8f); photo_mid(ART_BOLD, t, mid + 1.0f, 677.0f, 15.0f, d); } photo_mid(ART_BOLD, t, mid, 676.0f, 15.0f, c); snprintf(t, sizeof t, "%02d / 36", shape * 4 + 1); art_text(ART_BOLD, t, 52.0f, 58.0f, 15.0f, c); break;
    case 13:
        rgba(c, 0.95f, 0.16f, 0.12f, 0.95f); art_text(ART_BOLD, "LIVE", 92.0f, 84.0f, 24.0f, c); break;
    case 14: {
        static const char* const w[9] = { "Have you seen this man?", "Dead or alive", "Do not approach", "Armed with lightning", "Reward: 10,000", "Call the police", "Last seen in the Neon", "Last seen in the Warren", "Hero or not" };
        rgba(c, 0.16f, 0.10f, 0.07f, 0.95f); photo_mid(ART_BOLD, "WANTED", mid, 70.0f, 92.0f, c); art_upper(ART_BOLD, w[shape], mid - art_upperw(ART_BOLD, w[shape], 34.0f) * 0.5f, 660.0f, 34.0f, c); break; }
    }
}
static void photo_menu_build(void)
{
    static const char* const name[PHOTO_ROWS] = { "Filter", "Strength", "Frame", "Variation", "Brightness", "Contrast", "Color", "Warmth", "Vignette", "Grain" };
    const float x0 = 28.0f, x1 = 400.0f, rh = 29.0f, y0 = UIOV_VW_H - 92.0f - PHOTO_ROWS * rh; float c[4]; char t[32];
    rgba(c, 0, 0, 0, 0.74f); rect(x0 - 12.0f, y0 - 42.0f, x1 + 16.0f, y0 + PHOTO_ROWS * rh + 6.0f, c, c, 0);
    art_upper(ART_BOLD, "Picture", x0, y0 - 20.0f, 13.0f, C_AMB);
    for (int i = 0; i < PHOTO_ROWS; i++) {
        const float y = y0 + i * rh + rh * 0.5f; const int on = i == g_photo_row, v = g_photo_look[i], pct = k_photo_row[i].step == 10;
        const int idle = (i == PHOTO_R_STRENGTH && !g_photo_look[PHOTO_R_FILTER]) || (i == PHOTO_R_SHAPE && !g_photo_look[PHOTO_R_FRAME]);
        const float *a = on ? C_INK : idle ? C_DIM : C_BONE, *b = on ? C_INK : idle ? C_DIM : C_VAL;
        if (on) art_stroke(ART_SEL, x0 - 10.0f, y - rh * 0.5f, x1 + 22.0f, y + rh * 0.5f, 1.0f);
        art_text(ART_BOLD, name[i], x0, y, 14.8f, a);
        if (i == PHOTO_R_FILTER || i == PHOTO_R_FRAME) {
            const int n = i == PHOTO_R_FILTER ? PHOTO_FILTERS : PHOTO_FRAMES;
            art_text(ART_TEXT, i == PHOTO_R_FILTER ? k_photo_filter[v] : k_photo_frame[v], x0 + 130.0f, y, 14.8f, b);
            if (v) { snprintf(t, sizeof t, "%d / %d", v, n - 1); art_textr(ART_TEXT, t, x1 - 12.0f, y, 12.0f, b); }
        } else if (pct) {
            float s[4]; memcpy(s, b, sizeof s); s[3] = 0.28f; rect(x0 + 130.0f, y - 2.5f, x1 - 64.0f, y + 2.5f, s, s, 0);
            s[3] = 1.0f; rect(x0 + 130.0f, y - 2.5f, x0 + 130.0f + (x1 - 64.0f - x0 - 130.0f) * (v - k_photo_row[i].lo) / (float)(k_photo_row[i].hi - k_photo_row[i].lo), y + 2.5f, s, s, 0);
            snprintf(t, sizeof t, "%d%%", v); art_textr(ART_TEXT, t, x1 - 12.0f, y, 14.0f, b);
        } else { snprintf(t, sizeof t, "%d / %d", v, k_photo_row[i].hi); art_text(ART_TEXT, t, x0 + 130.0f, y, 14.8f, b); }
    }
}
/* the button or buttons of one entry, x < 0: only measure. The two sticks look alike at this size, so they have a letter */
static float photo_btn(int b, int b2, float x, float y, float q, const float c[4])
{
    const char* side = b == BT_LS ? "L" : b == BT_RS ? "R" : NULL; const int draw = x >= 0.0f; float w = 0.0f;
    if (side) { if (draw) art_text(ART_BOLD, side, x, y, 13.0f * q, c); w = art_width(ART_BOLD, side, 13.0f * q) + 3.0f * q; }
    w += btn_draw(b, draw ? x + w : -1.0f, y, 20.0f * q, 1.0f);
    if (b2 >= 0) { w += 3.0f * q; w += btn_draw(b2, draw ? x + w : -1.0f, y, 20.0f * q, 1.0f); }
    return w;
}
static void photo_build(void)
{
    if (!g_photo_on) return;
    photo_words();
    if (!g_photo_text) return;
    extern volatile int g_input_kbm; const int pad = g_input_kbm != 1;   /* what ps3_pad_photo_read goes by: the prompts show what works now */
    const float y = UIOV_VW_H - 30.0f, sz = 13.0f; float c[4], x = 28.0f; char t[64];
    rgba(c, 0, 0, 0, 0.74f); rect(0, y - 46.0f, s_vw, UIOV_VW_H, c, c, 0);
    rgba(c, C_BONE[0], C_BONE[1], C_BONE[2], 1.0f);
    snprintf(t, sizeof t, "Photo Mode    Zoom %.0f    Speed %d of %d", 60.0f / (g_photo_fov > 1.0f ? g_photo_fov : 60.0f) * 100.0f, g_photo_speed + 1, PHOTO_SPEEDS);
    art_text(ART_BOLD, t, x, y - 28.0f, 14.0f, c);
    const int menu = g_photo_menu;
    const struct { int bt, bt2; const char *key, *what; } k[] = {
        { BT_LS, -1, "W A S D", "Move" }, { BT_RS, -1, "Mouse", "Look" }, { BT_L2, BT_R2, "Q / E", "Down, Up" }, { BT_L3, -1, "Shift", "Faster" },
        { BT_L1, BT_R1, "X / Z", "Zoom" }, { BT_LEFTRIGHT, -1, "Left / Right", menu ? "Change" : "Tilt" }, { BT_UPDOWN, -1, "Up / Down", menu ? "Choose" : "Speed" },
        { BT_BOTTOM, -1, "Tab", "Picture" }, { BT_TOP, -1, "R", "Reset" }, { BT_LEFT, -1, "H", "Hide This" }, { BT_RIGHT, -1, "Esc", "Close" } };
    const int n = (int)(sizeof k / sizeof k[0]); float all = 0.0f;
    for (int i = 0; i < n; i++) {   /* how wide it is: smaller on a narrow picture */
        if (pad) all += photo_btn(k[i].bt, k[i].bt2, -1.0f, y, 1.0f, c);
        else { const float w = art_width(ART_BOLD, k[i].key, 11.0f) + 9.9f; all += w < 20.0f ? 20.0f : w; }
        all += art_width(ART_TEXT, k[i].what, sz) + 26.0f;
    }
    const float q = all > s_vw - 36.0f ? (s_vw - 36.0f) / all : 1.0f;
    for (int i = 0; i < n; i++) {
        if (pad) x += photo_btn(k[i].bt, k[i].bt2, x, y, q, c);
        else x += art_key(k[i].key, x, y, 11.0f * q, 20.0f * q, 1.0f);
        x += 6.0f * q; art_text(ART_TEXT, k[i].what, x, y, sz * q, c); x += art_width(ART_TEXT, k[i].what, sz * q) + 20.0f * q;
    }
    if (menu) photo_menu_build();
}
