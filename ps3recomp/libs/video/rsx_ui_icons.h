/* THE TROPHIES' ICONS (included by rsx_ui_overlay.c after rsx_ui_art.h): a third texture with one picture per trophy. The title hands
 * them over as PNG (rsx_ui_trophies.h), read from the player's own copy; nothing of the game is in the port. They are unpacked on a
 * thread of their own the first time the Trophies page is opened and uploaded once: 1024 x 896 points, about 5 MB. Until then, or
 * without them, the page shows a mark in the grade's colour instead.
 *
 * Texture coordinates from 4 upwards mean this texture, from 8 upwards the same in grey (pixel shader in rsx_ui_overlay.c). */
#define ICO_U    4.0f
#define ICO_GREY 4.0f           /* added to ICO_U */
#define ICO_LEV  4
#define ICO_W    1024u
#define ICO_H    896u
#define ICO_CELL 128u           /* a picture of ICO_S points with 4 empty ones around it */
#define ICO_S    120u
#define ICO_COLS (ICO_W / ICO_CELL)
#define ICO_N    ((int)(ICO_COLS * (ICO_H / ICO_CELL)))
extern unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* channels, int want);   /* libs/codec */
extern void stbi_image_free(void* p);
static unsigned char* s_ico_px; static unsigned char s_ico_has[ICO_COLS * (ICO_H / ICO_CELL)];
static volatile LONG s_ico_state = 0;    /* 0 not started, 1 unpacking, 2 unpacked, 3 on the graphics card, -1 not there */
static ID3D12Resource *s_ico_tex, *s_ico_up; static unsigned s_ico_age;
static size_t ico_ofs(int l) { size_t o = 0; for (int i = 0; i < l; i++) o += (size_t)(ICO_W >> i) * (ICO_H >> i) * 4; return o; }

/* the mean of the points [x0,x1) x [y0,y1). Weighted by how opaque they are, so a see-through edge does not darken */
static void ico_mean(const unsigned char* s, unsigned stride, unsigned x0, unsigned x1, unsigned y0, unsigned y1, unsigned char* d)
{
    unsigned long long c[3] = { 0, 0, 0 }, wt = 0, a = 0; const unsigned n = (x1 - x0) * (y1 - y0);
    for (unsigned y = y0; y < y1; y++) for (unsigned x = x0; x < x1; x++) {
        const unsigned char* p = s + ((size_t)y * stride + x) * 4; const unsigned w = p[3] * 256u + 1u;
        for (int k = 0; k < 3; k++) c[k] += (unsigned long long)p[k] * w;
        wt += w; a += p[3];
    }
    for (int k = 0; k < 3; k++) d[k] = (unsigned char)((c[k] + wt / 2) / wt);
    d[3] = (unsigned char)((a + n / 2) / n);
}
static DWORD WINAPI ico_thread(LPVOID arg)
{
    const uiov_trophies_api* const api = (const uiov_trophies_api*)arg; int got = 0;
    unsigned char* const px = (unsigned char*)calloc(1, ico_ofs(ICO_LEV));
    int n = api->count(); if (n > ICO_N) n = ICO_N;
    for (int i = 0; px && i < n; i++) {
        unsigned char* png = NULL; size_t len = 0; int w = 0, h = 0, ch = 0;
        if (!api->icon(i, &png, &len) || !png) continue;
        unsigned char* const im = len <= 4000000u ? stbi_load_from_memory(png, (int)len, &w, &h, &ch, 4) : NULL;
        free(png); if (!im) continue;
        if (w == h && w >= (int)ICO_S && w <= 1024) {
            const unsigned X = (unsigned)i % ICO_COLS * ICO_CELL + 4u, Y = (unsigned)i / ICO_COLS * ICO_CELL + 4u, sz = (unsigned)w;
            for (unsigned y = 0; y < ICO_S; y++) for (unsigned x = 0; x < ICO_S; x++)
                ico_mean(im, sz, x * sz / ICO_S, (x + 1) * sz / ICO_S, y * sz / ICO_S, (y + 1) * sz / ICO_S, px + ((size_t)(Y + y) * ICO_W + X + x) * 4);
            s_ico_has[i] = 1; got++;
        }
        stbi_image_free(im);
    }
    if (got) for (int l = 1; l < ICO_LEV; l++) {
        const unsigned w = ICO_W >> l, h = ICO_H >> l; const unsigned char* const s = px + ico_ofs(l - 1); unsigned char* const d = px + ico_ofs(l);
        for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) ico_mean(s, w * 2, x * 2, x * 2 + 2, y * 2, y * 2 + 2, d + ((size_t)y * w + x) * 4);
    }
    fprintf(stderr, "[uiicons] %d of %d trophy icons from the game%c", got, n, 10);
    if (got) s_ico_px = px; else free(px);
    MemoryBarrier(); InterlockedExchange(&s_ico_state, got ? 2 : -1); return 0;
}
/* the Trophies page is shown: get them, once */
static void ico_start(void)
{
    const uiov_trophies_api* const api = g_uiov_trophies;
    if (!api || !api->icon || InterlockedCompareExchange(&s_ico_state, 1, 0) != 0) return;
    HANDLE t = CreateThread(NULL, 0, ico_thread, (LPVOID)api, 0, NULL); if (t) CloseHandle(t); else InterlockedExchange(&s_ico_state, -1);
}
static int ico_ok(void) { return s_ico_state == 3; }
/* the texture, as soon as it is unpacked; a and b = the two places of its view */
static void ico_upload(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE a, D3D12_CPU_DESCRIPTOR_HANDLE b)
{
    if (s_ico_up && s_ico_state == 3 && ++s_ico_age > 600) { s_ico_up->lpVtbl->Release(s_ico_up); s_ico_up = NULL; }   /* long done with */
    if (s_ico_state != 2) return;
    D3D12_HEAP_PROPERTIES hd = {0}, hu = {0}; hd.Type = D3D12_HEAP_TYPE_DEFAULT; hu.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC td = {0}, bd = {0};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width = ICO_W; td.Height = ICO_H; td.DepthOrArraySize = 1; td.MipLevels = ICO_LEV;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    /* 1024 >> 3 = 128 points: rows of 512 bytes at least, and every level's size is a multiple of 512 */
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = ico_ofs(ICO_LEV); bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    unsigned char* m = NULL; D3D12_RANGE nr = { 0, 0 };
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hd, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void**)&s_ico_tex)) ||
        FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hu, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource, (void**)&s_ico_up)) ||
        FAILED(s_ico_up->lpVtbl->Map(s_ico_up, 0, &nr, (void**)&m))) { fprintf(stderr, "[uiicons] no memory for the trophy icons%c", 10); free(s_ico_px); s_ico_px = NULL; s_ico_state = -1; return; }
    memcpy(m, s_ico_px, ico_ofs(ICO_LEV)); s_ico_up->lpVtbl->Unmap(s_ico_up, 0, NULL); free(s_ico_px); s_ico_px = NULL;
    for (int l = 0; l < ICO_LEV; l++) {
        D3D12_TEXTURE_COPY_LOCATION d = {0}, s = {0};
        d.pResource = s_ico_tex; d.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; d.SubresourceIndex = (UINT)l;
        s.pResource = s_ico_up; s.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; s.PlacedFootprint.Offset = ico_ofs(l); s.PlacedFootprint.Footprint.Format = td.Format;
        s.PlacedFootprint.Footprint.Width = ICO_W >> l; s.PlacedFootprint.Footprint.Height = ICO_H >> l; s.PlacedFootprint.Footprint.Depth = 1; s.PlacedFootprint.Footprint.RowPitch = (ICO_W >> l) * 4;
        cl->lpVtbl->CopyTextureRegion(cl, &d, 0, 0, 0, &s, NULL);
    }
    D3D12_RESOURCE_BARRIER rb = {0}; rb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; rb.Transition.pResource = s_ico_tex; rb.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    rb.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; rb.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    cl->lpVtbl->ResourceBarrier(cl, 1, &rb);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {0}; sv.Format = td.Format; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = ICO_LEV;
    dev->lpVtbl->CreateShaderResourceView(dev, s_ico_tex, &sv, a); dev->lpVtbl->CreateShaderResourceView(dev, s_ico_tex, &sv, b);
    s_ico_state = 3;
}
/* picture i, sz high and wide; 0 = there is none (yet) */
static int ico_draw(int i, float x, float y, float sz, int grey, float a)
{
    if (!ico_ok() || i < 0 || i >= ICO_N || !s_ico_has[i]) return 0;
    const float X = (float)((unsigned)i % ICO_COLS * ICO_CELL + 4u), Y = (float)((unsigned)i / ICO_COLS * ICO_CELL + 4u), u = ICO_U + (grey ? ICO_GREY : 0.0f); float c[4]; rgba(c, 1, 1, 1, a);
    quad_uv(x, y, x + sz, y + sz, u + X / ICO_W, Y / ICO_H, u + (X + ICO_S) / ICO_W, (Y + ICO_S) / ICO_H, c, c, 0);
    return 1;
}
