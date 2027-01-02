/* PICTURES AND LETTERS OF THE MENUS (included by rsx_ui_overlay.c): ink panel, header pictures, brush strokes and the font Libre
 * Franklin, all in ui/menu_art.bin (infamous-recomp/tools/menu_art/pack.py; own drawings, no game data). Unpacked on a thread of its
 * own at the start and uploaded once. Without the file the menus still work: plain rectangles and the game's font.
 *
 * It is a second texture beside the game's font: texture coordinates from 2 upwards mean this one (pixel shader below). */
#define ART_LEV 5
#define ART_U   2.0f
enum { ART_TEXT, ART_BOLD, ART_BIG, ART_FONTS };   /* the two weights; the digits and % once more, three times the size */
enum { ART_TV, ART_CITY, ART_PAD, ART_PAGES, ART_CANS, ART_PYLONS, ART_PANEL, ART_NOTE, ART_SEL, ART_TAB, ART_ON, ART_LOGO, ART_KEY, ART_PYLONS_RED, ART_BTN, ART_SPR = ART_BTN + 7 * 14 };   /* order of pack.py */
typedef struct { unsigned short code, font, x, y, w, h; short xo, yo, adv; } ArtGlyph;
static unsigned short s_art_spr[ART_SPR][4]; static ArtGlyph* s_art_gl; static int s_art_ngl; static short s_art_at[ART_FONTS][0x460];
static unsigned s_art_w, s_art_h, s_art_em; static unsigned char* s_art_px;   /* all levels, one after the other */
static volatile LONG s_art_state = 0;    /* 0 not started, 1 unpacking, 2 unpacked, 3 on the graphics card, -1 not there */
static ID3D12Resource *s_art_tex, *s_art_up; static unsigned s_art_age;
extern int stbi_zlib_decode_buffer(char* obuffer, int olen, const char* ibuffer, int ilen);   /* libs/codec */
static size_t art_ofs(int l) { size_t o = 0; for (int i = 0; i < l; i++) o += (size_t)(s_art_w >> i) * (s_art_h >> i) * 4; return o; }

static int art_load(void)
{
    char exe[MAX_PATH]; const DWORD n = GetModuleFileNameA(NULL, exe, MAX_PATH); FILE* f = NULL;
    if (!n || n >= MAX_PATH) return 0;
    char* sl = strrchr(exe, '\\'); if (sl) *sl = 0;
    static const char* const rel[] = { "\\ui\\", "\\..\\ui\\", "\\..\\..\\ui\\" };
    for (int i = 0; i < 3 && !f; i++) { char p[MAX_PATH + 64]; snprintf(p, sizeof p, "%s%smenu_art.bin", exe, rel[i]); f = fopen(p, "rb"); }
    if (!f) { fprintf(stderr, "[uiart] no ui\\menu_art.bin -> plain menus%c", 10); return 0; }
    char mg[8]; unsigned h[6]; int ok = fread(mg, 1, 8, f) == 8 && !memcmp(mg, "RSMENU01", 8) && fread(h, 4, 6, f) == 6;
    ok = ok && h[0] == 2048u && h[1] >= 64u && h[1] <= 4096u && !(h[1] & 63u) && h[2] == ART_SPR && h[3] && h[3] < 4096u && h[4] && h[5] && h[5] < (64u << 20);
    unsigned char *z = NULL, *raw = NULL;
    if (ok) {
        s_art_w = h[0]; s_art_h = h[1]; s_art_em = h[4]; s_art_ngl = (int)h[3];
        const size_t px = (size_t)s_art_w * s_art_h;
        s_art_gl = (ArtGlyph*)malloc(h[3] * sizeof(ArtGlyph)); z = (unsigned char*)malloc(h[5]); raw = (unsigned char*)malloc(px * 4); s_art_px = (unsigned char*)malloc(art_ofs(ART_LEV));
        ok = s_art_gl && z && raw && s_art_px;
        for (int i = 0; ok && i < ART_SPR; i++) { char nm[8]; ok = fread(nm, 1, 8, f) == 8 && fread(s_art_spr[i], 2, 4, f) == 4 && s_art_spr[i][0] + s_art_spr[i][2] <= s_art_w && s_art_spr[i][1] + s_art_spr[i][3] <= s_art_h; }
        ok = ok && fread(s_art_gl, sizeof(ArtGlyph), h[3], f) == h[3] && fread(z, 1, h[5], f) == h[5];
        ok = ok && stbi_zlib_decode_buffer((char*)raw, (int)(px * 4), (const char*)z, (int)h[5]) == (int)(px * 4);
        if (ok) {
            memset(s_art_at, 0xFF, sizeof s_art_at);
            for (int i = 0; i < s_art_ngl; i++) { const ArtGlyph* g = &s_art_gl[i]; if (g->font < ART_FONTS && g->code < 0x460) s_art_at[g->font][g->code] = (short)i; }
            for (int c = 0; c < 4; c++) for (size_t y = 0; y < s_art_h; y++) {   /* one colour after the other, as differences to the left */
                const unsigned char* s = raw + px * c + y * s_art_w; unsigned char v = 0, *d = s_art_px + y * s_art_w * 4 + c;
                for (unsigned x = 0; x < s_art_w; x++, d += 4) { v = (unsigned char)(v + s[x]); *d = v; } }
            for (int l = 1; l < ART_LEV; l++) {
                const unsigned w = s_art_w >> l, hh = s_art_h >> l, sw = w * 2 * 4; const unsigned char* s = s_art_px + art_ofs(l - 1); unsigned char* d = s_art_px + art_ofs(l);
                for (unsigned y = 0; y < hh; y++) for (unsigned x = 0; x < w; x++, d += 4) {
                    const unsigned char* a = s + (size_t)y * 2 * sw + x * 8, *b = a + sw; for (int c = 0; c < 4; c++) d[c] = (unsigned char)((a[c] + a[c + 4] + b[c] + b[c + 4] + 2) >> 2); } }
        }
    }
    fclose(f); free(z); free(raw);
    if (!ok) { free(s_art_gl); s_art_gl = NULL; free(s_art_px); s_art_px = NULL; fprintf(stderr, "[uiart] ui\\menu_art.bin is damaged -> plain menus%c", 10); }
    return ok;
}
static DWORD WINAPI art_thread(LPVOID a) { (void)a; const int ok = art_load(); MemoryBarrier(); InterlockedExchange(&s_art_state, ok ? 2 : -1); return 0; }
static void art_start(void)
{
    if (InterlockedCompareExchange(&s_art_state, 1, 0) != 0) return;
    HANDLE t = CreateThread(NULL, 0, art_thread, NULL, 0, NULL); if (t) CloseHandle(t); else InterlockedExchange(&s_art_state, -1);
}
/* the texture, as soon as it is unpacked; at and at2 = the two places of its view */
static void art_upload(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE at, D3D12_CPU_DESCRIPTOR_HANDLE at2)
{
    if (s_art_up && s_art_state == 3 && ++s_art_age > 600) { s_art_up->lpVtbl->Release(s_art_up); s_art_up = NULL; }   /* long done with */
    if (s_art_state != 2) return;
    D3D12_HEAP_PROPERTIES hd = {0}, hu = {0}; hd.Type = D3D12_HEAP_TYPE_DEFAULT; hu.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC td = {0}, bd = {0};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width = s_art_w; td.Height = s_art_h; td.DepthOrArraySize = 1; td.MipLevels = ART_LEV;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    size_t ofs[ART_LEV], len = 0; for (int l = 0; l < ART_LEV; l++) { ofs[l] = len; len += ((size_t)(s_art_w >> l) * 4 * (s_art_h >> l) + 511) & ~(size_t)511; }   /* 2048 >> 4 = 128 points: rows of 512 bytes at least */
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = len; bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    unsigned char* m = NULL; D3D12_RANGE nr = { 0, 0 };
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hd, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void**)&s_art_tex)) ||
        FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hu, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource, (void**)&s_art_up)) ||
        FAILED(s_art_up->lpVtbl->Map(s_art_up, 0, &nr, (void**)&m))) { fprintf(stderr, "[uiart] no memory for the menu pictures%c", 10); s_art_state = -1; return; }
    for (int l = 0; l < ART_LEV; l++) {
        memcpy(m + ofs[l], s_art_px + art_ofs(l), (size_t)(s_art_w >> l) * 4 * (s_art_h >> l));
        D3D12_TEXTURE_COPY_LOCATION d = {0}, s = {0};
        d.pResource = s_art_tex; d.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; d.SubresourceIndex = (UINT)l;
        s.pResource = s_art_up; s.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; s.PlacedFootprint.Offset = ofs[l]; s.PlacedFootprint.Footprint.Format = td.Format;
        s.PlacedFootprint.Footprint.Width = s_art_w >> l; s.PlacedFootprint.Footprint.Height = s_art_h >> l; s.PlacedFootprint.Footprint.Depth = 1; s.PlacedFootprint.Footprint.RowPitch = (s_art_w >> l) * 4;
        cl->lpVtbl->CopyTextureRegion(cl, &d, 0, 0, 0, &s, NULL);
    }
    s_art_up->lpVtbl->Unmap(s_art_up, 0, NULL); free(s_art_px); s_art_px = NULL;
    D3D12_RESOURCE_BARRIER b = {0}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = s_art_tex; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    cl->lpVtbl->ResourceBarrier(cl, 1, &b);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {0}; sv.Format = td.Format; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = ART_LEV;
    dev->lpVtbl->CreateShaderResourceView(dev, s_art_tex, &sv, at); dev->lpVtbl->CreateShaderResourceView(dev, s_art_tex, &sv, at2);
    s_art_state = 3; fprintf(stderr, "[uiart] menu pictures ready (%ux%u)%c", s_art_w, s_art_h, 10);
}
static int art_ok(void) { return s_art_state == 3; }
/* the buttons of the seven controllers, in the order of pack.py; by their place on the pad: BT_TOP is Triangle or Y (X on a Switch pad) */
enum { BT_TOP, BT_RIGHT, BT_BOTTOM, BT_LEFT, BT_L1, BT_R1, BT_SELECT, BT_UPDOWN, BT_LEFTRIGHT, BT_L2, BT_R2, BT_LS, BT_RS, BT_L3, BT_N };

/* a picture, or the part of it from x fx0 to fx1 (0..1) */
static void art_part(int i, float fx0, float fx1, float x0, float y0, float x1, float y1, float a)
{
    if (!art_ok()) return;
    const unsigned short* r = s_art_spr[i]; float c[4]; rgba(c, 1, 1, 1, a);
    const float u0 = (r[0] + 0.5f + (r[2] - 1.0f) * fx0) / s_art_w, u1 = (r[0] + 0.5f + (r[2] - 1.0f) * fx1) / s_art_w;
    quad_uv(x0, y0, x1, y1, ART_U + u0, (r[1] + 0.5f) / s_art_h, ART_U + u1, (r[1] + r[3] - 0.5f) / s_art_h, c, c, 0);
}
/* the same in a colour of its own: for the white strokes. c0 at the left end, c1 at the right one */
static void art_tint(int i, float fx0, float fx1, float x0, float y0, float x1, float y1, const float c0[4], const float c1[4])
{
    if (!art_ok()) return;
    const unsigned short* r = s_art_spr[i]; const float u0 = (r[0] + 0.5f + (r[2] - 1.0f) * fx0) / s_art_w, u1 = (r[0] + 0.5f + (r[2] - 1.0f) * fx1) / s_art_w;
    quad_uv(x0, y0, x1, y1, ART_U + u0, (r[1] + 0.5f) / s_art_h, ART_U + u1, (r[1] + r[3] - 0.5f) / s_art_h, c0, c1, 1);
}
static void art_draw(int i, float x0, float y0, float x1, float y1, float a) { art_part(i, 0, 1, x0, y0, x1, y1, a); }
/* a brush stroke behind something: a plain bar without the pictures */
static void art_stroke(int i, float x0, float y0, float x1, float y1, float a)
{
    if (art_ok()) { art_draw(i, x0, y0, x1, y1, a); return; }
    float c[4]; if (i == ART_SEL) rgba(c, 0.95f, 0.66f, 0.11f, a); else if (i == ART_ON) rgba(c, 0.36f, 0.73f, 1.0f, a); else rgba(c, 0.93f, 0.92f, 0.90f, a);
    rect(x0, y0 + 2, x1, y1 - 2, c, c, 0);
}
static const ArtGlyph* art_glyph(int f, unsigned c)
{
    if (c < 0x460) { const int i = s_art_at[f][c]; if (i >= 0) return &s_art_gl[i]; }
    else for (int i = 0; i < s_art_ngl; i++) if (s_art_gl[i].code == c && s_art_gl[i].font == f) return &s_art_gl[i];
    return NULL;
}
static float art_widthn(int f, const char* s, int n, float sz)
{
    if (!art_ok()) return text_width(s, n, sz * 1.12f);
    float w = 0; const unsigned char *p = (const unsigned char*)s, *e = p + n;
    while (p < e && *p) { const ArtGlyph* g = art_glyph(f, utf8_next(&p)); if (!g) g = art_glyph(f, '?'); if (g) w += g->adv; }
    return w * sz / (16.0f * s_art_em * (f == ART_BIG ? 3 : 1));
}
static float art_width(int f, const char* s, float sz) { return art_widthn(f, s, (int)strlen(s), sz); }
/* text with the middle of its capitals at y */
static void art_textn(int f, const char* s, int n, float x, float y, float sz, const float col[4])
{
    if (!art_ok()) { text_draw(s, n, x, y - sz * 1.12f * 0.62f, sz * 1.12f, col); return; }
    const float k = sz / (s_art_em * (f == ART_BIG ? 3 : 1)), base = y + sz * 0.37f; const unsigned char *p = (const unsigned char*)s, *e = p + n;
    while (p < e && *p) {
        const ArtGlyph* g = art_glyph(f, utf8_next(&p)); if (!g) g = art_glyph(f, '?'); if (!g) continue;
        if (g->w) { const float x0 = x + g->xo * k, y0 = base + g->yo * k; const float iw = 1.0f / s_art_w, ih = 1.0f / s_art_h;
                    quad_uv(x0, y0, x0 + g->w * k, y0 + g->h * k, ART_U + g->x * iw, g->y * ih, ART_U + (g->x + g->w) * iw, (g->y + g->h) * ih, col, col, 0); }
        x += g->adv * k / 16.0f;
    }
}
static void art_text(int f, const char* s, float x, float y, float sz, const float col[4]) { art_textn(f, s, (int)strlen(s), x, y, sz, col); }
static void art_textr(int f, const char* s, float x1, float y, float sz, const float col[4]) { art_text(f, s, x1 - art_width(f, s, sz), y, sz, col); }
static void art_upper(int f, const char* s, float x, float y, float sz, const float col[4]) { char t[64]; int i = 0; for (; s[i] && i < 63; i++) t[i] = s[i] >= 'a' && s[i] <= 'z' ? (char)(s[i] - 32) : s[i]; t[i] = 0; art_text(f, t, x, y, sz, col); }
static float art_upperw(int f, const char* s, float sz) { char t[64]; int i = 0; for (; s[i] && i < 63; i++) t[i] = s[i] >= 'a' && s[i] <= 'z' ? (char)(s[i] - 32) : s[i]; t[i] = 0; return art_width(f, t, sz); }
/* text that ends in dots when it is wider than w; returns the width used */
static float art_clip(int f, const char* s, float x, float y, float w, float sz, const float col[4])
{
    int n = (int)strlen(s); const float all = art_widthn(f, s, n, sz); if (all <= w) { art_textn(f, s, n, x, y, sz, col); return all; }
    const float dots = art_width(f, "...", sz); float t = all;
    while (n > 0 && t + dots > w) { do n--; while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80); t = art_widthn(f, s, n, sz); }
    while (n > 0 && s[n - 1] == ' ') { n--; t = art_widthn(f, s, n, sz); }
    art_textn(f, s, n, x, y, sz, col); art_text(f, "...", x + t, y, sz, col); return t + dots;
}
/* text in lines no wider than w; returns the height used */
static float art_wrap(int f, const char* t, float x, float y, float w, float sz, float lh, const float col[4])
{
    const float y0 = y;
    while (*t) {
        int n = 0, ok = 0;
        while (t[n]) { while (t[n] && t[n] != ' ') n++; if (ok && art_widthn(f, t, n, sz) > w) break; ok = n; while (t[n] == ' ') n++; }
        art_textn(f, t, ok, x, y, sz, col); y += lh; t += ok; while (*t == ' ') t++;
    }
    return y - y0;
}
/* a key cap with its letter; returns its width */
static float art_key(const char* k, float x, float y, float sz, float minw, float a)
{
    float w = art_width(ART_BOLD, k, sz) + sz * 0.9f, c[4]; const float h = sz * 0.80f; if (w < minw) w = minw;
    if (art_ok()) { const float e = 4.0f; art_part(ART_KEY, 0, 0.35f, x, y - h, x + e, y + h, a); art_part(ART_KEY, 0.35f, 0.65f, x + e, y - h, x + w - e, y + h, a); art_part(ART_KEY, 0.65f, 1, x + w - e, y - h, x + w, y + h, a); }
    else { rgba(c, 0.93f, 0.92f, 0.90f, a); rect(x, y - h, x + w, y + h, c, c, 0); }
    rgba(c, 0.04f, 0.04f, 0.05f, a); art_text(ART_BOLD, k, x + (w - art_width(ART_BOLD, k, sz)) * 0.5f, y, sz, c);
    return w;
}
/* the pictures of the controller in use, or of the one chosen in the settings ("Controller Icons"), as rsx_padicons.h picks them */
static int btn_set(void)
{
    extern volatile int g_input_pad_kind, g_ui_pad_icons; const int c = g_ui_pad_icons, k = g_input_pad_kind;
    return c >= 2 && c <= 8 ? c - 2 : c != 1 && k >= 1 && k <= 7 ? k - 1 : 0;   /* the game's own ones are a PS3 pad's */
}
/* a button, its middle at y, a round one h high; returns its width. Without the pictures its name on a key cap. x < 0: only measure */
static float btn_draw(int b, float x, float y, float h, float a)
{
    const int set = btn_set();
    if (art_ok()) { const int i = ART_BTN + set * BT_N + b; const unsigned short* r = s_art_spr[i]; const float k = h / 68.0f, w = r[2] * k, hh = r[3] * k * 0.5f; if (x >= 0) art_draw(i, x, y - hh, x + w, y + hh, a); return w; }
    static const char* const n[3][BT_N] = { { "Triangle", "Circle", "Cross", "Square", "L1", "R1", "Select", "Up/Down", "Left/Right", "L2", "R2", "Stick", "Stick", "L3" },
        { "Y", "B", "A", "X", "LB", "RB", "View", "Up/Down", "Left/Right", "LT", "RT", "Stick", "Stick", "LS" }, { "X", "A", "B", "Y", "L", "R", "Minus", "Up/Down", "Left/Right", "ZL", "ZR", "Stick", "Stick", "L Stick" } };
    const char* t = n[set == 6 ? 2 : set >= 3 ? 1 : 0][b]; const float sz = h * 0.56f;
    return x >= 0 ? art_key(t, x, y, sz, h, a) : art_width(ART_BOLD, t, sz) + sz * 0.9f;
}
/* a prompt outside the panels: the button, or this key when the player is on the keyboard; h high, x < 0: only measure */
static float prompt_draw(int b, const char* key, float x, float y, float h, float a)
{
    if (ui_pad()) return btn_draw(b, x, y, h, a);
    const float sz = h * 0.62f, w = art_width(ART_BOLD, key, sz) + sz * 0.9f;
    return x >= 0 ? art_key(key, x, y, sz, h, a) : w < h ? h : w;
}
