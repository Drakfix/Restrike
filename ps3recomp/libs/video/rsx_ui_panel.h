/* THE INK PANEL (included by rsx_ui_overlay.c after its menu data): what the settings (F12) and the cheats (F10) have in common.
 * Header picture, tabs, headings, rows, the line at the bottom. Sizes in virtual points, the screen is 720 high. */
#define PN_X0   36.0f          /* text of a row: left and right end */
#define PN_X1   436.0f
#define PN_TOP  190.0f         /* the list */
#define PN_BOT  604.0f
#define PN_RH   29.0f          /* a row; a long list gets lower ones, down to PN_RMIN, then it scrolls */
#define PN_RMIN 25.2f
static const float C_BONE[4] = { 0.929f, 0.922f, 0.902f, 1 }, C_VAL[4] = { 0.816f, 0.800f, 0.769f, 1 }, C_MUTE[4] = { 0.561f, 0.545f, 0.522f, 1 },
                   C_DIM[4] = { 0.40f, 0.39f, 0.37f, 1 }, C_AMB[4] = { 0.949f, 0.659f, 0.114f, 1 }, C_BLUE[4] = { 0.361f, 0.733f, 1.0f, 1 }, C_INK[4] = { 0.043f, 0.043f, 0.047f, 1 };
enum { PF_RESET = 1, PF_CLOSE = 2, PF_N = 3 };   /* parts of the bottom line that can be clicked */
static float s_foot_r[PF_N][4];

/* slides in from the left when it opens */
static float panel_in(ULONGLONG t_open)
{
    float t = (float)(GetTickCount64() - t_open) / 190.0f; if (t >= 1.0f) return 0.0f;
    t = 1.0f - t; return -560.0f * t * t * t;
}
static void panel_back(int head)
{
    if (art_ok()) {
        const float e = 8.0f / 580.0f;   /* 8 points inside the picture: right at its edge the smaller levels mix in what is beside it */
        art_part(ART_PANEL, e, e, -40.0f, 0, 434.0f, UIOV_VW_H, 0.86f); art_part(ART_PANEL, e, 1, 434.0f, 0, 720.0f, UIOV_VW_H, 0.86f);
        art_draw(head, 0, 0, 600.0f, 146.0f, 0.95f);
        const unsigned short* r = s_art_spr[ART_LOGO]; art_draw(ART_LOGO, 26.0f, 20.0f, 26.0f + 33.0f * r[2] / r[3], 53.0f, 1);
    } else {
        float a[4], b[4]; rgba(a, 0, 0, 0, 0.86f); rgba(b, 0, 0, 0, 0); rect(-40.0f, 0, 460.0f, UIOV_VW_H, a, a, 0); rect(460.0f, 0, 520.0f, UIOV_VW_H, a, b, 1);
        text_draw("RESTRIKE", 8, 28.0f, 20.0f, 34.0f, C_BONE);
    }
}
/* the pages' names on one line, the chosen one on paint; their places go to r */
static void panel_tabs(const char* const* name, int n, int cur, float (*r)[4])
{
    const float y = 168.0f, l = 24.0f, w1 = 432.0f; float w[8], tot, sz = 14.0f, pad = 22.0f;
    for (;;) {   /* many pages: a little smaller, until they fit on the line */
        tot = 0; for (int i = 0; i < n; i++) { w[i] = art_upperw(ART_BOLD, name[i], sz) + pad; tot += w[i]; }
        if (tot <= w1 || sz <= 11.0f) break;
        sz -= 0.5f; pad -= 2.0f;
    }
    const float gap = n > 1 ? (w1 - tot) / (float)(n - 1) : 0; float x = l;
    for (int i = 0; i < n; i++) {
        if (i == cur) art_stroke(ART_TAB, x - 3.0f, y - 16.0f, x + w[i] + 7.0f, y + 16.0f, 1);
        art_upper(ART_BOLD, name[i], x + pad * 0.5f, y, sz, i == cur ? C_INK : C_VAL);
        if (r) { r[i][0] = x - gap * 0.5f; r[i][1] = y - 18.0f; r[i][2] = x + w[i] + gap * 0.5f; r[i][3] = y + 18.0f; }
        x += w[i] + gap;
    }
}
/* ---- a list of rows and headings that may be longer than the panel ---- */
typedef struct { float rh, hh; int top, end; } PList;   /* height of a row and of a heading, first shown, one after the last shown */
/* head[i] != 0: a heading. sel: shown always when follow is set. *top: where the list was scrolled to */
static PList panel_list(const char* head, int n, int sel, int follow, int* top)
{
    PList p; int nh = 0; for (int i = 0; i < n; i++) nh += head[i] != 0;
    const float v = PN_BOT - PN_TOP, u = (float)(n - nh) + 1.12f * (float)nh;
    p.rh = u > 0 ? v / u : PN_RH; if (p.rh > PN_RH) p.rh = PN_RH; if (p.rh < PN_RMIN) p.rh = PN_RMIN; p.hh = p.rh * 1.12f;
#define PH(i) (head[i] ? p.hh : p.rh)
    int t = *top; if (t < 0 || t >= n) t = 0;
    if (follow && sel >= 0) {
        if (t > sel - 1) t = sel - 1;                                      /* one line more than the chosen one stays in sight */
        if (t < 0) t = 0;
        for (;;) { float h = 0; const int last = sel + 1 < n ? sel + 1 : sel; for (int i = t; i <= last; i++) h += PH(i); if (h <= v + 0.5f || t >= sel) break; t++; }
    }
    { float h = 0; for (int i = t; i < n; i++) h += PH(i); while (t > 0 && h + PH(t - 1) <= v + 0.5f) { t--; h += PH(t); } }   /* no empty space at the end */
    p.top = p.end = t; { float h = 0; while (p.end < n && h + PH(p.end) <= v + 0.5f) { h += PH(p.end); p.end++; } if (p.end < n && p.end > t + 1 && head[p.end - 1]) p.end--; }   /* no heading alone at the end */
#undef PH
    *top = t; return p;
}
static void panel_more(const PList* p, int n)
{
    if (p->top > 0) art_text(ART_BOLD, "\xE2\x96\xB4", PN_X1 + 8.0f, PN_TOP + 10.0f, 15.0f, C_AMB);
    if (p->end < n) art_text(ART_BOLD, "\xE2\x96\xBE", PN_X1 + 8.0f, PN_BOT - 10.0f, 15.0f, C_AMB);
}
static void panel_head(const char* t, float y, const PList* p) { art_upper(ART_BOLD, t, PN_X0, y + p->hh * 0.62f, 13.0f, C_AMB); }
/* the stroke behind the chosen row; y = its top */
static void panel_sel(float y, float rh, int dis) { art_stroke(ART_SEL, 18.0f, y - 2.5f, 482.0f, y + rh + 2.5f, dis ? 0.35f : 1.0f); }
static float row_sz(float rh) { return 14.8f * (0.35f + 0.65f * rh / PN_RH); }
/* the bottom line: keys or buttons (b1 and b2, -1 = none), then what they do */
static float foot_item(float x, const char* const* key, int nk, int b1, int b2, const char* text, int id)
{
    const float y = 693.0f, x0 = x;
    if (ui_pad()) { x += btn_draw(b1, x, y, 20.0f, 1) + 3.0f; if (b2 >= 0) x += btn_draw(b2, x, y, 20.0f, 1) + 3.0f; x += 1.0f; }
    else for (int i = 0; i < nk; i++) x += art_key(key[i], x, y, 11.0f, 17.0f, 1) + (i + 1 < nk ? 3.0f : 5.0f);
    art_text(ART_TEXT, text, x, y, 12.0f, C_VAL); x += art_width(ART_TEXT, text, 12.0f);
    if (id) { s_foot_r[id][0] = x0 - 5.0f; s_foot_r[id][1] = y - 13.0f; s_foot_r[id][2] = x + 5.0f; s_foot_r[id][3] = y + 13.0f; }
    return x + 11.0f;
}
/* the keys of what the player used last: keyboard, or the buttons of their controller */
static void panel_foot(int cheats, const char* reset)
{
    static const char *const ud[] = { "\xE2\x86\x91", "\xE2\x86\x93" }, *const lr[] = { "\xE2\x86\x90", "\xE2\x86\x92" }, *const qe[] = { "Q", "E" };
    static const char *const ud1[] = { "Up", "Down" }, *const lr1[] = { "Left", "Right" };   /* the game's font has no arrows */
    static const char *const k_r[] = { "R" }, *const k_en[] = { "Enter" }, *const k_12[] = { "F12" }, *const k_10[] = { "F10" };
    memset(s_foot_r, 0, sizeof s_foot_r);
    const int ar = art_ok();
    float x = foot_item(PN_X0, ar ? ud : ud1, 2, BT_UPDOWN, -1, "Choose", 0); x = foot_item(x, ar ? lr : lr1, 2, BT_LEFTRIGHT, -1, "Change", 0);
    x = cheats ? foot_item(x, k_en, 1, BT_BOTTOM, -1, "Use", 0) : foot_item(x, qe, 2, BT_L1, BT_R1, "Page", 0);
    x = foot_item(x, k_r, 1, BT_TOP, -1, reset, PF_RESET);
    foot_item(x, cheats ? k_10 : k_12, 1, BT_RIGHT, -1, "Close", PF_CLOSE);
}
static void panel_foot_read(void)   /* a page by itself, to read only */
{
    static const char *const ud[] = { "\xE2\x86\x91", "\xE2\x86\x93" }, *const ud1[] = { "Up", "Down" }, *const esc[] = { "Esc" };
    memset(s_foot_r, 0, sizeof s_foot_r);
    foot_item(foot_item(PN_X0, art_ok() ? ud : ud1, 2, BT_UPDOWN, -1, "Choose", 0), esc, 1, BT_RIGHT, -1, "Close", PF_CLOSE);
}
static int foot_hit(float x, float y) { for (int i = 1; i < PF_N; i++) if (s_foot_r[i][2] > s_foot_r[i][0] && x >= s_foot_r[i][0] && x <= s_foot_r[i][2] && y >= s_foot_r[i][1] && y <= s_foot_r[i][3]) return i; return 0; }
