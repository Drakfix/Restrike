/* SUN_GLOW=off|low|high: the sky around the sun shines past the edges of what stands in front of it. Off by default, and off costs
 * nothing and changes nothing.
 *
 * Included by rsx_d3d12_backend.c, after rsx_ao.h (smaa_barrier, ao_rt).
 *
 * WHERE THE SUN IS. The story sets the time of day, so the sun has no fixed place. The game draws its sky as one full-screen triangle, and
 * that draw's vertex program holds the answer: c256, c257, c258 + c259 make the direction of every pixel, and c264..c266 turn it
 * into the space of the sun's little picture, whose first axis goes through the middle of the sun. So the pixel where the other
 * two are zero is the sun. Checked against captured frames: right to less than one pixel in a hundred.
 *
 * WHERE IT RUNS. In front of the full-screen draw that adds the fog, which comes after sky, water and signs and before
 * particles, glow and HUD. No sky (sewers) or the sun far outside the picture: nothing runs.
 *
 * HOW. At a quarter of the size: the bright sky near the sun, then smeared away from the sun (three short passes instead of one long
 * one), then added to the picture. Near things get less of it than far ones, so the player stays easy to see.
 *
 * Tests: SG_VIEW=1 only the glow; SG_POWER (strength), SG_LOG=1 says where the sun is. */
static const char s_sg_cs[] =
    "cbuffer K : register(b0) {\n"
    "  float4 rt;      /* 1 / size, size of the scene */\n"
    "  float4 qr;      /* 1 / size, size of the glow picture */\n"
    "  float4 sun;     /* place in the picture (0..1), width / height, strength */\n"
    "  float4 st;      /* smear: length, falloff per step; view (1 = only the glow) */\n"
    "};\n"
    "Texture2D<float> depthTex : register(t0);\n"
    "Texture2D<float4> litTex : register(t1);\n"
    "Texture2D<float4> glowTex : register(t2);\n"
    "RWTexture2D<float4> oGlow : register(u0);\n"
    "RWTexture2D<unorm float4> oColor : register(u1);\n"
    "SamplerState lin : register(s0);\n"
    "/* The sky's light near the sun; what stands in front of it is black. */\n"
    "[numthreads(8, 8, 1)] void src_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)qr.z || id.y >= (uint)qr.w) return;\n"
    "  const float2 uv = (float2(id.xy) + 0.5) * qr.xy;\n"
    "  const float2 d = (uv - sun.xy) * float2(sun.z, 1.0) / 0.3;\n"
    "  const float near = exp(-dot(d, d));\n"
    "  if (near < 1e-3) { oGlow[id.xy] = 0.0; return; }\n"
    "  const int2 a = int2(float2(id.xy) * qr.xy * rt.zw), b = max(int2(float2(id.xy + 1) * qr.xy * rt.zw), a + 1);\n"
    "  float3 sum = 0.0; float n = 0.0;\n"
    "  for (int y = a.y; y < b.y; y++) for (int x = a.x; x < b.x; x++) {\n"
    "    const int3 p = int3(min(int2(x, y), int2(rt.zw) - 1), 0);\n"
    "    const float3 c = litTex.Load(p).rgb;\n"
    "    if (depthTex.Load(p) >= 0.999999) sum += c * saturate((max(c.r, max(c.g, c.b)) - 0.6) * 2.5);\n"
    "    n += 1.0;\n"
    "  }\n"
    "  oGlow[id.xy] = float4(sum / n * near, 1.0);\n"
    "}\n"
    "/* Each pixel takes the mean of the way to the sun. */\n"
    "[numthreads(8, 8, 1)] void ray_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)qr.z || id.y >= (uint)qr.w) return;\n"
    "  const float2 uv = (float2(id.xy) + 0.5) * qr.xy, d = (sun.xy - uv) * st.x / 8.0;\n"
    "  float3 sum = 0.0; float w = 0.0, k = 1.0;\n"
    "  for (int i = 0; i < 8; i++, k *= st.y) { sum += glowTex.SampleLevel(lin, uv + d * (float)i, 0).rgb * k; w += k; }\n"
    "  oGlow[id.xy] = float4(sum / w, 1.0);\n"
    "}\n"
    "[numthreads(8, 8, 1)] void apply_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)rt.z || id.y >= (uint)rt.w) return;\n"
    "  const int3 p = int3(id.xy, 0);\n"
    "  const float4 lit = litTex.Load(p);\n"
    "  const float d = depthTex.Load(p), z = 10.0001 / max(1.00001 - d, 1e-6);   /* cm */\n"
    "  const float k = d >= 0.999999 ? 0.4 : 0.3 + 0.7 * saturate(log(z / 400.0) / log(15.0));\n"
    "  const float3 g = glowTex.SampleLevel(lin, (float2(id.xy) + 0.5) * rt.xy, 0).rgb * (k * sun.w);\n"
    "  /* the scene has only 8 bits: a little noise where there is glow, so that it shows no steps */\n"
    "  const float n = frac(52.9829189 * frac(dot(float2(id.xy), float2(0.06711056, 0.00583715)))) - 0.5;\n"
    "  const float3 c = st.z > 0.0 ? saturate(g) : 1.0 - (1.0 - lit.rgb) * (1.0 - saturate(g));\n"
    "  oColor[id.xy] = float4(c + saturate(g * 100.0) * (n / 255.0), lit.a);\n"
    "}\n"
;

enum { SG_OFF, SG_LOW, SG_HIGH };
enum { SGT_IN, SGT_OUT, SGT_G0, SGT_G1, SGT_N };
enum { SG_SRVS = 3, SG_VIEWS = 5, SG_TABS = 2, SG_SETS = 4 };

/* What the sky's draw tells: filled by the thread that records it, handed over with its batch, as in rsx_ao.h. */
typedef struct { int vs_idx; u32 rt_off, zeta_off, zw, zh; float u, v; } SgScene;
static SgScene s_sg_rec, s_sg_exec;
static volatile LONG s_sg_rec_st;   /* 0 = none in this batch, 1 = being written, 2 = there */
static int s_sg_has, s_sg_pending;

static volatile int s_sg_pick = -1;   /* the settings menu's choice (rsx_gfxset), -1 = none yet */
static int sg_parse(const char* v) { return !_stricmp(v, "low") ? SG_LOW : !_stricmp(v, "high") ? SG_HIGH : SG_OFF; }
static struct {
    int init, logged, view, log; u32 w, h, set; UINT inc; float power;
    ID3D12RootSignature* rs; ID3D12PipelineState* pso[3]; ID3D12DescriptorHeap* heap;
    ID3D12Resource* t[SGT_N]; D3D12_RESOURCE_STATES st[SGT_N];
} s_sg;
static int sg_mode(void)
{
    static int env = -1;
    if (env < 0) { const char* e = getenv("SUN_GLOW"); env = e && *e ? sg_parse(e) : SG_OFF; }
    return s_sg.init >= 0 ? (s_sg_pick >= 0 ? s_sg_pick : env) : SG_OFF;
}

/* The sun's place in the picture (0..1, may lie outside) from the sky's constants. 0 = not the sky, or the sun is behind the camera. */
static int sg_sun(const float (*c)[4], float* u, float* v)
{
    const float *m0 = c[264], *m1 = c[265], *m2 = c[266], *A = c[256], *B = c[257];
#define SG_DOT(a, b) ((a)[0] * (b)[0] + (a)[1] * (b)[1] + (a)[2] * (b)[2])
    if (!(fabsf(SG_DOT(m0, m0) - 1.0f) < 0.01f && fabsf(SG_DOT(m1, m1) - 1.0f) < 0.01f && fabsf(SG_DOT(m2, m2) - 1.0f) < 0.01f) ||
        fabsf(SG_DOT(m0, m1)) > 0.01f || fabsf(SG_DOT(m1, m2)) > 0.01f || fabsf(SG_DOT(m0, m2)) > 0.01f) return 0;
    const float C[3] = { c[258][0] + c[259][0], c[258][1] + c[259][1], c[258][2] + c[259][2] };
    const float la = sqrtf(SG_DOT(A, A)), lb = sqrtf(SG_DOT(B, B)), lc = sqrtf(SG_DOT(C, C));
    if (!(la > 0.01f && la < 100.0f && lb > 0.01f && lb < 100.0f && lc > 0.01f && lc < 100.0f) ||
        fabsf(SG_DOT(A, B)) > 0.02f * la * lb || fabsf(SG_DOT(A, C)) > 0.02f * la * lc || fabsf(SG_DOT(B, C)) > 0.02f * lb * lc) return 0;
    const float S[3] = { m0[0], m1[0], m2[0] };
    const float t = SG_DOT(S, C) / (lc * lc);   /* the three are at right angles: the parts of the sun's direction along each */
    if (!(t > 0.02f)) return 0;
    *u = 0.5f + 0.5f * SG_DOT(S, A) / (la * la * t);
    *v = 0.5f - 0.5f * SG_DOT(S, B) / (lb * lb * t);
#undef SG_DOT
    return 1;
}
static int sg_is_sky(const D3D12DrawRecord* r)
{
    if (r->vertex_count != 3 || r->blend || r->is_clear || !r->rt_off || !r->zeta_off || r->rt_mrt[0] ||
        r->rt_w != s_d3d.width || r->rt_h != s_d3d.height || r->vp_w != s_d3d.width || r->vp_h != s_d3d.height) return 0;
    for (int i = 0; i < 6; i++) if (!r->tex[i].set) return 0;
    /* the fog's draw looks the same and can still have the sky's constants, but it reads the scene */
    return r->tex[0].raw != r->zeta_off && r->tex[0].raw != r->rt_off && r->tex[1].raw != r->rt_off;
}
/* Record time, any recording thread, every draw. */
static __declspec(noinline) void sg_note(const rsx_state* st, const D3D12DrawRecord* r)
{
    if (r->vertex_count != 3 || s_sg_rec_st || !sg_mode() || BC->mute || !sg_is_sky(r)) return;
    SgScene n;
    if (!sg_sun((const float (*)[4])st->vertex_constants, &n.u, &n.v)) return;
    n.vs_idx = r->vs_idx; n.rt_off = r->rt_off; n.zeta_off = r->zeta_off; n.zw = r->zw; n.zh = r->zh;
    if (InterlockedCompareExchange(&s_sg_rec_st, 1, 0) != 0) return;
    s_sg_rec = n;
    InterlockedExchange(&s_sg_rec_st, 2);
}
/* The batch goes to the render thread; both sides are idle. */
static void sg_handoff(void)
{
    s_sg_has = s_sg_rec_st == 2;
    if (s_sg_has) s_sg_exec = s_sg_rec;
    s_sg_rec_st = 0;
}
/* How far the sun is outside the picture, in picture heights. */
static float sg_outside(const SgScene* a)
{
    const float x = (a->u < 0.0f ? -a->u : a->u > 1.0f ? a->u - 1.0f : 0.0f) * (float)s_d3d.width * s_uw_k / (float)s_d3d.height;
    const float y = a->v < 0.0f ? -a->v : a->v > 1.0f ? a->v - 1.0f : 0.0f;
    return sqrtf(x * x + y * y);
}
/* Replay: the draw to run in front of, 0xFFFFFFFF = none in this batch. The sky and that draw can come in different batches. */
static u32 sg_find(void)
{
    if (!sg_mode()) { s_sg_pending = 0; return 0xFFFFFFFFu; }
    if (!s_sg_has && !s_sg_pending) return 0xFFFFFFFFu;
    const u32 n = s_rf_count < MAX_DRAWS ? s_rf_count : MAX_DRAWS; const SgScene* a = &s_sg_exec;
    u32 at = 0;
    if (s_sg_has) {
        for (; at < n; at++) { const D3D12DrawRecord* r = &RFD(at); if (r->is_vp && r->rt_off == a->rt_off && r->vs_idx == a->vs_idx && sg_is_sky(r)) break; }
        if (at++ >= n) { s_sg_pending = 0; return 0xFFFFFFFFu; }
    }
    for (u32 i = at; i < n; i++) {
        const D3D12DrawRecord* r = &RFD(i);
        if (!r->is_vp || r->is_clear || r->blend || r->rt_off != a->rt_off || r->vertex_count != 3 || !r->tex[0].set || !r->tex[1].set ||
            r->tex[0].raw != a->zeta_off || r->tex[1].raw != a->rt_off) continue;
        s_sg_pending = 0;
        return sg_outside(a) < 0.75f ? i : 0xFFFFFFFFu;   /* further out it adds nothing that could be seen */
    }
    s_sg_pending = !s_rf_present;
    return 0xFFFFFFFFu;
}

static int sg_tex(int i, DXGI_FORMAT f, u32 w, u32 h, int uav, D3D12_RESOURCE_STATES st)
{
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC d; memset(&d, 0, sizeof d);
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = 1;
    d.Format = f; d.SampleDesc.Count = 1; d.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &d, st, NULL,
                                                             &IID_ID3D12Resource, (void**)&s_sg.t[i]))) return 0;
    s_sg.st[i] = st;
    return 1;
}
static int sg_root(void)
{
    D3D12_DESCRIPTOR_RANGE r[2]; memset(r, 0, sizeof r);
    r[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r[0].NumDescriptors = SG_SRVS;
    r[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; r[1].NumDescriptors = SG_VIEWS - SG_SRVS; r[1].OffsetInDescriptorsFromTableStart = SG_SRVS;
    D3D12_ROOT_PARAMETER p[2]; memset(p, 0, sizeof p);
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 16;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p[1].DescriptorTable.NumDescriptorRanges = 2; p[1].DescriptorTable.pDescriptorRanges = r;
    D3D12_STATIC_SAMPLER_DESC s; memset(&s, 0, sizeof s);
    s.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT; s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; s.MaxLOD = D3D12_FLOAT32_MAX;
    D3D12_ROOT_SIGNATURE_DESC d; memset(&d, 0, sizeof d);
    d.NumParameters = 2; d.pParameters = p; d.NumStaticSamplers = 1; d.pStaticSamplers = &s;
    ID3DBlob *sig = NULL, *err = NULL;
    HRESULT hr = D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (err) err->lpVtbl->Release(err);
    if (FAILED(hr) || !sig) return 0;
    hr = s_d3d.device->lpVtbl->CreateRootSignature(s_d3d.device, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
                                                   &IID_ID3D12RootSignature, (void**)&s_sg.rs);
    sig->lpVtbl->Release(sig);
    return SUCCEEDED(hr);
}
static int sg_shaders(void)
{
    static const char* const entry[3] = { "src_cs", "ray_cs", "apply_cs" };
    for (int k = 0; k < 3; k++) {
        ID3DBlob *cs = NULL, *err = NULL;
        int ok = SUCCEEDED(D3DCompile(s_sg_cs, sizeof s_sg_cs - 1, "sunglow", NULL, NULL, entry[k], "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err)) && cs;
        if (!ok && err) fprintf(stderr, "[SUN] %s: %s%c", entry[k], (const char*)err->lpVtbl->GetBufferPointer(err), 10);
        if (err) err->lpVtbl->Release(err);
        if (!ok) return 0;
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
        pd.pRootSignature = s_sg.rs; pd.CS.pShaderBytecode = cs->lpVtbl->GetBufferPointer(cs); pd.CS.BytecodeLength = cs->lpVtbl->GetBufferSize(cs);
        ok = SUCCEEDED(s_d3d.device->lpVtbl->CreateComputePipelineState(s_d3d.device, &pd, &IID_ID3D12PipelineState, (void**)&s_sg.pso[k]));
        cs->lpVtbl->Release(cs);
        if (!ok) return 0;
    }
    return 1;
}
static int sg_init(u32 w, u32 h)
{
    if (s_sg.init < 0) return 0;
    if (!s_sg.init) {
        s_sg.init = -1;   /* stays so unless all of it works */
        D3D12_DESCRIPTOR_HEAP_DESC hd; memset(&hd, 0, sizeof hd);
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = SG_SETS * SG_TABS * SG_VIEWS; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (!sg_root() || !sg_shaders() ||
            FAILED(s_d3d.device->lpVtbl->CreateDescriptorHeap(s_d3d.device, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_sg.heap))) {
            fprintf(stderr, "[SUN] could not be set up -- off%c", 10);
            return 0;
        }
        s_sg.inc = s_d3d.device->lpVtbl->GetDescriptorHandleIncrementSize(s_d3d.device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        s_sg.power = ao_env(getenv("SG_POWER"), 0.0f, 0.0f, 20.0f);
        s_sg.view = (int)ao_env(getenv("SG_VIEW"), 0.0f, 0.0f, 1.0f);
        s_sg.log = (int)ao_env(getenv("SG_LOG"), 0.0f, 0.0f, 1.0f);
        s_sg.init = 1;
    }
    if (s_sg.w != w || s_sg.h != h) {
        rsx_late_wait();   /* the card may still use the old ones */
        for (int i = 0; i < SGT_N; i++) if (s_sg.t[i]) { s_sg.t[i]->lpVtbl->Release(s_sg.t[i]); s_sg.t[i] = NULL; }
        const D3D12_RESOURCE_STATES ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; const DXGI_FORMAT hf = DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (!sg_tex(SGT_IN, DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 0, D3D12_RESOURCE_STATE_COPY_DEST) || !sg_tex(SGT_OUT, DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 1, ua) ||
            !sg_tex(SGT_G0, hf, (w + 3) / 4, (h + 3) / 4, 1, ua) || !sg_tex(SGT_G1, hf, (w + 3) / 4, (h + 3) / 4, 1, ua)) {
            fprintf(stderr, "[SUN] no memory for %ux%u -- off%c", w, h, 10);
            s_sg.init = -1;
            return 0;
        }
        s_sg.w = w; s_sg.h = h;
    }
    return 1;
}
/* In front of a draw of the replay. The caller must set descriptor heaps and graphics root tables again when this returns 1; the
 * graphics root signature, the render targets and all resource states are as before. */
static __declspec(noinline) int sg_run(void)
{
    ID3D12GraphicsCommandList* cl = s_d3d.cmd_list;
    const SgScene* a = &s_sg_exec; const u32 w = RBW, h = RBH; const int mode = sg_mode();
    const int lit = ao_rt(a->rt_off), z = zs_find_off(a->zeta_off, a->zw, a->zh);
    if (lit < 0 || z < 0 || s_zs[z].need_init || s_zs[z].w != w || s_zs[z].h != h) {
        static int said; if (!said) { said = 1; fprintf(stderr, "[SUN] scene pictures not found (lit %d, depth %d): skipped%c", lit, z, 10); }
        return 0;
    }
    if (!sg_init(w, h)) return 0;
    const u32 qw = (w + 3) / 4, qh = (h + 3) / 4;
    const D3D12_RESOURCE_STATES rd = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    const D3D12_RESOURCE_STATES lit0 = s_d3d.off_rt[lit].st, z0 = s_zs[z].st;

    s_sg.set = (s_sg.set + 1) % SG_SETS;
    D3D12_CPU_DESCRIPTOR_HANDLE c; RSX_D3D12_CPU_HEAP_START(s_sg.heap)(s_sg.heap, &c); c.ptr += (u64)s_sg.set * SG_TABS * SG_VIEWS * s_sg.inc;
    D3D12_SHADER_RESOURCE_VIEW_DESC zv; memset(&zv, 0, sizeof zv);
    zv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; zv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    zv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; zv.Texture2D.MipLevels = 1;
    for (int t = 0; t < SG_TABS; t++) {   /* the first reads G1 and writes G0, the second the other way round */
        ID3D12Resource* const sr[SG_SRVS] = { s_zs[z].res, s_sg.t[SGT_IN], s_sg.t[t ? SGT_G0 : SGT_G1] };
        ID3D12Resource* const uv[SG_VIEWS - SG_SRVS] = { s_sg.t[t ? SGT_G1 : SGT_G0], s_sg.t[SGT_OUT] };
        for (int i = 0; i < SG_SRVS; i++, c.ptr += s_sg.inc) s_d3d.device->lpVtbl->CreateShaderResourceView(s_d3d.device, sr[i], i ? NULL : &zv, c);
        for (int i = 0; i < SG_VIEWS - SG_SRVS; i++, c.ptr += s_sg.inc) s_d3d.device->lpVtbl->CreateUnorderedAccessView(s_d3d.device, uv[i], NULL, NULL, c);
    }

    off_rt_transition(lit, D3D12_RESOURCE_STATE_COPY_SOURCE);
    smaa_barrier(s_sg.t[SGT_IN], &s_sg.st[SGT_IN], D3D12_RESOURCE_STATE_COPY_DEST);
    cl->lpVtbl->CopyResource(cl, s_sg.t[SGT_IN], s_d3d.off_rt[lit].res);
    smaa_barrier(s_sg.t[SGT_IN], &s_sg.st[SGT_IN], rd);
    zs_transition(z, rd);
    smaa_barrier(s_sg.t[SGT_OUT], &s_sg.st[SGT_OUT], ua);

    ID3D12DescriptorHeap* hs[1] = { s_sg.heap };
    cl->lpVtbl->SetDescriptorHeaps(cl, 1, hs);
    cl->lpVtbl->SetComputeRootSignature(cl, s_sg.rs);
    const float k[16] = {
        1.0f / (float)w, 1.0f / (float)h, (float)w, (float)h, 1.0f / (float)qw, 1.0f / (float)qh, (float)qw, (float)qh,
        a->u, a->v, (float)w / (float)h, s_sg.power > 0.0f ? s_sg.power : mode == SG_HIGH ? 2.0f : 1.3f, 0.0f, 0.0f, (float)s_sg.view, 0.0f };
    cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, 16, k, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE g; RSX_D3D12_GPU_HEAP_START(s_sg.heap)(s_sg.heap, &g); g.ptr += (u64)s_sg.set * SG_TABS * SG_VIEWS * s_sg.inc;
    static const struct { int pso, tab; float len, fall; } ps[4] = { { 0, 0, 0, 0 }, { 1, 1, 0.95f, 0.85f }, { 1, 0, 0.119f, 0.98f }, { 1, 1, 0.0149f, 1.0f } };
    for (int i = 0; i < 4; i++) {
        const int in = ps[i].tab ? SGT_G0 : SGT_G1, out = ps[i].tab ? SGT_G1 : SGT_G0; const float r[2] = { ps[i].len, ps[i].fall };
        smaa_barrier(s_sg.t[in], &s_sg.st[in], rd); smaa_barrier(s_sg.t[out], &s_sg.st[out], ua);
        D3D12_GPU_DESCRIPTOR_HANDLE gt = g; gt.ptr += (u64)ps[i].tab * SG_VIEWS * s_sg.inc;
        cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, gt);
        cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, 2, r, 12);
        cmd_pso(s_sg.pso[ps[i].pso]);
        cl->lpVtbl->Dispatch(cl, (qw + 7) / 8, (qh + 7) / 8, 1);
    }
    smaa_barrier(s_sg.t[SGT_G1], &s_sg.st[SGT_G1], rd); smaa_barrier(s_sg.t[SGT_G0], &s_sg.st[SGT_G0], ua);
    cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, g);
    cmd_pso(s_sg.pso[2]);
    cl->lpVtbl->Dispatch(cl, (w + 7) / 8, (h + 7) / 8, 1);

    smaa_barrier(s_sg.t[SGT_OUT], &s_sg.st[SGT_OUT], D3D12_RESOURCE_STATE_COPY_SOURCE);
    off_rt_transition(lit, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->lpVtbl->CopyResource(cl, s_d3d.off_rt[lit].res, s_sg.t[SGT_OUT]);
    off_rt_transition(lit, lit0); zs_transition(z, z0);
    static const char* const nm[] = { "off", "low", "high" };
    if (s_sg.logged != mode) { s_sg.logged = mode; fprintf(stderr, "[SUN] %s active, scene %ux%u, sun at %.3f %.3f%c", nm[mode], w, h, a->u, a->v, 10); }
    if (s_sg.log) { static u32 last; if (s_frame_no >= last + 60u) { last = s_frame_no; fprintf(stderr, "[SUN] f%u sun at %.3f %.3f%c", s_frame_no, a->u, a->v, 10); } }
    return 1;
}
