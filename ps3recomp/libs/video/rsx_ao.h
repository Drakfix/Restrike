/* AMBIENT_OCC=off|low|medium|high: ambient occlusion (GTAO). Corners, contact points and narrow gaps get less of the light that comes
 * from everywhere. Off by default; off costs nothing and changes nothing.
 *
 * Included by rsx_d3d12_backend.c, after rsx_smaa.h (smaa_barrier).
 *
 * WHERE. The game draws its scene in this order: G-buffer (own colour, normal in the world, depth), local lights, one full-screen
 * draw per shadow distance that adds the sun and the ambient light ("sun pass"), and only then water, sky, fog, particles, glow and
 * HUD. This pass runs on the lit picture between the last sun pass and the first draw after it into the same picture, so
 * nothing of what follows is ever darkened.
 *
 * HOW MUCH. Only ambient light may get less. The lit colour divided by the surface's own colour is the light on it; what is above
 * the usual ambient level is sun or lamp, and that share stays as it is. The game multiplies light and colour without
 * linearizing them, so the same is done here.
 *
 * CAMERA. The sun pass's vertex program reads the picture's axes in the world from c464 (forward, 100 long), c465 (half the
 * height) and c466 (half the width). They are taken at record time and checked: at right angles, and the shape of the picture.
 * The same draws' fragment program turns depth into distance with 10.0001 / (1.00001 - depth) (cm).
 *
 * Tests: AO_VIEW=1 only the occlusion, 2 only the right half of the picture has it, 3 the light on the surfaces.
 * AO_RADIUS (cm, 200), AO_POWER (strength, 1.8), AO_AMBIENT (ambient level, 1.25). */
static const char s_ao_cs[] =
    "cbuffer K : register(b0) {\n"
    "  float4 rt;      /* 1 / size, size of the scene */\n"
    "  float4 ar;      /* 1 / size, size of the AO picture */\n"
    "  float4 proj;    /* tan of half the view (x, y); depth = proj.z + proj.w / distance */\n"
    "  float4 par;     /* radius (cm), strength, ambient level, view (0 = normal, 1 = AO only, 2 = right half only) */\n"
    "  float4 ax, ay, az;   /* the camera's right, up and forward in the world; w = slices, steps, largest radius in pixels */\n"
    "};\n"
    "Texture2D<float> depthTex : register(t0);\n"
    "Texture2D<float4> normalTex : register(t1);\n"
    "Texture2D<float4> albedoTex : register(t2);\n"
    "Texture2D<float4> litTex : register(t3);\n"
    "Texture2D<float2> aoTex : register(t4);\n"
    "RWTexture2D<float2> oAo : register(u0);\n"
    "RWTexture2D<unorm float4> oColor : register(u1);\n"
    "static const float PI = 3.14159265, HPI = 1.57079633, FAR = 30000.0;\n"
    "float dist(int2 p) { return min(proj.w / min(depthTex.Load(int3(p, 0)) - proj.z, -1e-7), FAR); }\n"
    "float3 view(float2 px, float z) { float2 n = px * rt.xy * 2.0 - 1.0; return float3(n.x * proj.x, -n.y * proj.y, 1.0) * z; }\n"
    "int2 full(uint2 p) { return min(int2((float2(p) + 0.5) * rt.zw * ar.xy), int2(rt.zw) - 1); }\n"
    "float acosf(float x) { float a = abs(x); float r = (-0.156583 * a + HPI) * sqrt(1.0 - a); return x >= 0.0 ? r : PI - r; }\n"
    "/* How much of the sky above each point is free (GTAO, Jimenez et al. 2016): in a few directions, the highest thing on both sides. */\n"
    "[numthreads(8, 8, 1)] void ao_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)ar.z || id.y >= (uint)ar.w) return;\n"
    "  const int2 p = full(id.xy);\n"
    "  const float z = dist(p);\n"
    "  float3 nw = normalTex.Load(int3(p, 0)).xyz * 2.0 - 1.0;\n"
    "  const float nl = dot(nw, nw);\n"
    "  const float2 c = float2(p) + 0.5;\n"
    "  const float rpx = min(par.x * 0.5 * rt.w / (proj.y * z), az.w);\n"
    "  if (z >= FAR * 0.99 || nl < 0.1 || rpx < 1.5) { oAo[id.xy] = float2(1.0, z); return; }\n"
    "  nw *= rsqrt(nl);\n"
    "  const float3 P = view(c, z * 0.9995), V = normalize(-P);\n"
    "  float3 N = float3(dot(nw, ax.xyz), dot(nw, ay.xyz), dot(nw, az.xyz));\n"
    "  const float R = rpx * proj.y * z * 2.0 * rt.y;   /* the radius after the limit, in cm */\n"
    "  const uint2 q = id.xy & 3u;\n"
    "  const float n0 = (float)((q.x * 4u + q.y * 11u + (q.x ^ q.y) * 2u) & 15u) / 16.0;\n"
    "  const float n1 = frac(52.9829189 * frac(dot(float2(id.xy & 3u), float2(0.06711056, 0.00583715))) + 0.5 * (float)((q.x + q.y) & 1u));\n"
    "  const int S = (int)ax.w, T = (int)ay.w;\n"
    "  float vis = 0.0;\n"
    "  for (int s = 0; s < S; s++) {\n"
    "    const float phi = PI * ((float)s + n0) / (float)S;\n"
    "    float2 om; sincos(phi, om.y, om.x);\n"
    "    const float3 dir = float3(om, 0.0), od = dir - V * dot(dir, V), axis = normalize(cross(od, V));\n"
    "    const float3 pn = N - axis * dot(N, axis);\n"
    "    const float pl = max(length(pn), 1e-4), cn = saturate(dot(pn, V) / pl);\n"
    "    const float n = (dot(od, pn) >= 0.0 ? 1.0 : -1.0) * acosf(cn);\n"
    "    const float l0 = cos(n + HPI), l1 = cos(n - HPI);\n"
    "    float h0 = l0, h1 = l1;\n"
    "    /* free space behind something lowers the horizon again: grass, wires and fences are thin, no walls */\n"
    "    [loop] for (int t = 0; t < T; t++) {\n"
    "      float f = ((float)t + frac(n1 + (float)s * 0.618034)) / (float)T;\n"
    "      const float2 o = float2(om.x, -om.y) * max(f * f * rpx, 1.0 + (float)t);\n"
    "      const int2 a = int2(c + o), b = int2(c - o), hi = int2(rt.zw) - 1;\n"
    "      if (all(a >= 0) && all(a <= hi)) {\n"
    "        const float3 d = view(float2(a) + 0.5, dist(a)) - P; const float l = length(d);\n"
    "        const float k = lerp(l0, dot(d, V) / l, saturate(2.5 - 2.5 * l / R)); h0 = k > h0 ? k : lerp(h0, k, 0.15);\n"
    "      }\n"
    "      if (all(b >= 0) && all(b <= hi)) {\n"
    "        const float3 d = view(float2(b) + 0.5, dist(b)) - P; const float l = length(d);\n"
    "        const float k = lerp(l1, dot(d, V) / l, saturate(2.5 - 2.5 * l / R)); h1 = k > h1 ? k : lerp(h1, k, 0.15);\n"
    "      }\n"
    "    }\n"
    "    const float g0 = -acosf(clamp(h1, -1.0, 1.0)), g1 = acosf(clamp(h0, -1.0, 1.0)), sn = sin(n);\n"
    "    vis += pl * 0.25 * ((cn + 2.0 * g0 * sn - cos(2.0 * g0 - n)) + (cn + 2.0 * g1 * sn - cos(2.0 * g1 - n)));\n"
    "  }\n"
    "  vis = saturate(vis / (float)S);\n"
    "  vis = lerp(1.0, vis, saturate((rpx - 1.5) / 4.0));   /* fades out where the radius is only a few pixels */\n"
    "  oAo[id.xy] = float2(vis, z);\n"
    "}\n"
    "/* The mean of the AO around the pixel, from the same surface only, then the lit scene with less ambient light. */\n"
    "[numthreads(8, 8, 1)] void apply_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)rt.z || id.y >= (uint)rt.w) return;\n"
    "  const int2 p = int2(id.xy);\n"
    "  const float4 lit = litTex.Load(int3(p, 0));\n"
    "  const float z = dist(p);\n"
    "  float ao = 1.0;\n"
    "  if (z < FAR * 0.99) {\n"
    "    const float3 nw = normalTex.Load(int3(p, 0)).xyz * 2.0 - 1.0;\n"
    "    const float2 g = (float2(p) + 0.5) * rt.xy * ar.zw - 0.5; const int2 b = int2(floor(g)); const float2 fr = g - floor(g);\n"
    "    const float zx0 = dist(max(p - int2(1, 0), 0)), zx1 = dist(min(p + int2(1, 0), int2(rt.zw) - 1));\n"
    "    const float zy0 = dist(max(p - int2(0, 1), 0)), zy1 = dist(min(p + int2(0, 1), int2(rt.zw) - 1));\n"
    "    /* the surface's slope from the nearer neighbour, so that floors seen at a flat angle are smoothed too */\n"
    "    const float2 sl = float2(abs(zx0 - z) < abs(zx1 - z) ? z - zx0 : zx1 - z, abs(zy0 - z) < abs(zy1 - z) ? z - zy0 : zy1 - z);\n"
    "    const float2 k = rt.zw * ar.xy;\n"
    "    float sum = 0.0, w = 0.0;\n"
    "    for (int y = -2; y <= 3; y++) for (int x = -2; x <= 3; x++) {\n"
    "      const int2 t = clamp(b + int2(x, y), 0, int2(ar.zw) - 1);\n"
    "      const float2 a = aoTex.Load(int3(t, 0));\n"
    "      const float want = z + dot((float2(t) - g) * k, clamp(sl, -0.02 * z, 0.02 * z));\n"
    "      const float2 e = saturate(2.5 - abs(float2(x, y) - fr));   /* four pixels wide, like the pattern */\n"
    "      if (e.x * e.y <= 0.0) continue;\n"
    "      const float ww = e.x * e.y * saturate(1.0 - abs(a.y - want) / (0.01 * z + 1.0)) + 1e-5;\n"
    "      sum += a.x * ww; w += ww;\n"
    "    }\n"
    "    ao = pow(saturate(sum / w), par.y);\n"
    "  }\n"
    "  const float3 L = float3(0.2126, 0.7152, 0.0722);\n"
    "  /* The light on the surface is lit colour / own colour. Ambient light alone is about par.z; what is above it is sun or a lamp. */\n"
    "  const float light = (dot(lit.rgb, L) + 0.004) / (dot(albedoTex.Load(int3(p, 0)).rgb, L) + 0.004);\n"
    "  /* Bright surfaces light each other in their corners (multi-bounce fit from the same paper). */\n"
    "  const float3 al = albedoTex.Load(int3(p, 0)).rgb;\n"
    "  const float3 mb = max(ao, ((ao * (2.0404 * al - 0.3324) + (0.6417 - 4.7951 * al)) * ao + (2.7552 * al + 0.6903)) * ao);\n"
    "  const float3 f = lerp(1.0, mb, saturate(par.z / light));\n"
    "  if (par.w == 1.0) { oColor[id.xy] = float4(ao.xxx, lit.a); return; }\n"
    "  if (par.w == 3.0) { oColor[id.xy] = float4(saturate(light * 0.5).xxx, lit.a); return; }\n"
    "  if (par.w == 2.0 && (float)p.x < rt.z * 0.5) { oColor[id.xy] = lit; return; }\n"
    "  oColor[id.xy] = float4(lit.rgb * f, lit.a);\n"
    "}\n"
;

enum { AO_OFF, AO_LOW, AO_MEDIUM, AO_HIGH };
enum { AOT_AO, AOT_IN, AOT_OUT, AOT_N };
enum { AO_SETS = 4, AO_VIEWS = 7 };   /* descriptors of the last frames: the card can still read the one before */

/* What a sun pass tells: filled by the thread that records it, handed over with its batch (ao_handoff, recorders idle). */
typedef struct { int vs_idx; u32 rt_off, zeta_off, zw, zh, t0, t1; float ax[3][3], tx, ty; } AoScene;
static AoScene s_ao_rec, s_ao_exec;
static volatile LONG s_ao_rec_st;   /* 0 = none in this batch, 1 = being written, 2 = there */
static int s_ao_has, s_ao_pending;  /* render thread: this batch has a sun pass; the last one ended before the place was reached */

static volatile int s_ao_pick = -1;   /* the settings menu's choice (rsx_gfxset), -1 = none yet */
static int ao_parse(const char* v)
{
    return !_stricmp(v, "low") ? AO_LOW : !_stricmp(v, "medium") ? AO_MEDIUM : !_stricmp(v, "high") ? AO_HIGH : AO_OFF;
}
static struct {
    int init, half, logged, view; u32 w, h, set; UINT inc; float radius, power, ambient;
    ID3D12RootSignature* rs; ID3D12PipelineState* pso[2]; ID3D12DescriptorHeap* heap;
    ID3D12Resource* t[AOT_N]; D3D12_RESOURCE_STATES st[AOT_N];
} s_ao;
static int ao_mode(void)
{
    static int env = -1;
    if (env < 0) { const char* e = getenv("AMBIENT_OCC"); env = e && *e ? ao_parse(e) : AO_OFF; }
    const int m = s_ao_pick >= 0 ? s_ao_pick : env;
    return s_ao.init >= 0 ? m : AO_OFF;
}

/* The sun pass: a full-screen draw that adds light, reading the G-buffer's colour and normal and the scene's depth. */
static int ao_is_sun(const D3D12DrawRecord* r)
{
    return r->blend && r->rt_off && !r->is_clear && !r->rt_mrt[0] && r->vertex_count >= 3 && r->vertex_count <= 6 && r->zeta_off &&
           r->tex[0].set && r->tex[1].set && r->tex[2].set && r->tex[2].raw == r->zeta_off && r->tex[0].raw != r->zeta_off &&
           r->tex[1].raw != r->tex[0].raw && r->rt_w == s_d3d.width && r->rt_h == s_d3d.height && r->vp_w == s_d3d.width && r->vp_h == s_d3d.height;
}
/* Record time, any recording thread, every draw. */
static __declspec(noinline) void ao_note(const rsx_state* st, const D3D12DrawRecord* r)
{
    if (!r->blend || s_ao_rec_st || !ao_mode() || BC->mute || !ao_is_sun(r)) return;
    const float (*c)[4] = (const float (*)[4])st->vertex_constants;
    AoScene n; float l[3];
    static const int reg[3] = { 466, 465, 464 };   /* right, up, forward */
    for (int i = 0; i < 3; i++) {
        const float* v = c[reg[i]];
        l[i] = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (!(l[i] > 1e-3f && l[i] < 1e5f)) return;
        for (int k = 0; k < 3; k++) n.ax[i][k] = v[k] / l[i];
    }
    for (int i = 0; i < 3; i++) {
        const float *a = n.ax[i], *b = n.ax[(i + 1) % 3];
        if (fabsf(a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) > 0.01f) return;
    }
    n.tx = l[0] / l[2]; n.ty = l[1] / l[2];
    if (fabsf(n.tx * (float)s_d3d.height / (n.ty * (float)s_d3d.width) - 1.0f) > 0.05f) return;
    n.vs_idx = r->vs_idx; n.rt_off = r->rt_off; n.zeta_off = r->zeta_off; n.zw = r->zw; n.zh = r->zh;
    n.t0 = r->tex[0].raw; n.t1 = r->tex[1].raw;
    if (InterlockedCompareExchange(&s_ao_rec_st, 1, 0) != 0) return;   /* all sun passes of a frame have the same camera */
    s_ao_rec = n;
    InterlockedExchange(&s_ao_rec_st, 2);
}
/* The batch goes to the render thread; both sides are idle. */
static void ao_handoff(void)
{
    s_ao_has = s_ao_rec_st == 2;
    if (s_ao_has) s_ao_exec = s_ao_rec;
    s_ao_rec_st = 0;
}
/* Replay: the draw to run in front of, 0xFFFFFFFF = none in this batch. A frame can come in several batches: when one ends right
 * after a sun pass, the place is looked for in the next. */
static u32 ao_find(void)
{
    if (!ao_mode()) { s_ao_pending = 0; return 0xFFFFFFFFu; }
    if (!s_ao_has && !s_ao_pending) return 0xFFFFFFFFu;
    const u32 n = s_rf_count < MAX_DRAWS ? s_rf_count : MAX_DRAWS; const AoScene* a = &s_ao_exec;
    u32 at = 0, found = 0xFFFFFFFFu;
    if (s_ao_has)
        for (at = n; at > 0; at--) {
            const D3D12DrawRecord* r = &RFD(at - 1);
            if (r->is_vp && r->rt_off == a->rt_off && r->vs_idx == a->vs_idx && r->tex[0].raw == a->t0 && ao_is_sun(r)) break;
        }
    if (s_ao_has && !at) { s_ao_pending = 0; return found; }
    for (u32 i = at; i < n; i++) {
        const D3D12DrawRecord* r = &RFD(i);
        if (!r->is_vp || r->rt_off != a->rt_off) continue;
        if (!r->is_clear) found = i;
        s_ao_pending = 0;
        return found;
    }
    s_ao_pending = !s_rf_present;
    return found;
}

static int ao_tex(int i, DXGI_FORMAT f, u32 w, u32 h, int uav, D3D12_RESOURCE_STATES st)
{
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC d; memset(&d, 0, sizeof d);
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = 1;
    d.Format = f; d.SampleDesc.Count = 1; d.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &d, st, NULL,
                                                             &IID_ID3D12Resource, (void**)&s_ao.t[i]))) return 0;
    s_ao.st[i] = st;
    return 1;
}
static int ao_root(void)
{
    D3D12_DESCRIPTOR_RANGE r[2]; memset(r, 0, sizeof r);
    r[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r[0].NumDescriptors = 5;
    r[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; r[1].NumDescriptors = 2; r[1].OffsetInDescriptorsFromTableStart = 5;
    D3D12_ROOT_PARAMETER p[2]; memset(p, 0, sizeof p);
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 28;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p[1].DescriptorTable.NumDescriptorRanges = 2; p[1].DescriptorTable.pDescriptorRanges = r;
    D3D12_ROOT_SIGNATURE_DESC d; memset(&d, 0, sizeof d);
    d.NumParameters = 2; d.pParameters = p;
    ID3DBlob *sig = NULL, *err = NULL;
    HRESULT hr = D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (err) err->lpVtbl->Release(err);
    if (FAILED(hr) || !sig) return 0;
    hr = s_d3d.device->lpVtbl->CreateRootSignature(s_d3d.device, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
                                                   &IID_ID3D12RootSignature, (void**)&s_ao.rs);
    sig->lpVtbl->Release(sig);
    return SUCCEEDED(hr);
}
static int ao_shaders(void)
{
    static const char* const entry[2] = { "ao_cs", "apply_cs" };
    for (int k = 0; k < 2; k++) {
        ID3DBlob *cs = NULL, *err = NULL;
        int ok = SUCCEEDED(D3DCompile(s_ao_cs, sizeof s_ao_cs - 1, "ao", NULL, NULL, entry[k], "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err)) && cs;
        if (!ok && err) fprintf(stderr, "[AO] %s: %s%c", entry[k], (const char*)err->lpVtbl->GetBufferPointer(err), 10);
        if (err) err->lpVtbl->Release(err);
        if (!ok) return 0;
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
        pd.pRootSignature = s_ao.rs; pd.CS.pShaderBytecode = cs->lpVtbl->GetBufferPointer(cs); pd.CS.BytecodeLength = cs->lpVtbl->GetBufferSize(cs);
        ok = SUCCEEDED(s_d3d.device->lpVtbl->CreateComputePipelineState(s_d3d.device, &pd, &IID_ID3D12PipelineState, (void**)&s_ao.pso[k]));
        cs->lpVtbl->Release(cs);
        if (!ok) return 0;
    }
    return 1;
}
static float ao_env(const char* e, float d, float lo, float hi)
{
    const float v = e && *e ? (float)atof(e) : d;
    return v >= lo && v <= hi ? v : d;
}
static int ao_init(u32 w, u32 h, int half)
{
    if (s_ao.init < 0) return 0;
    if (!s_ao.init) {
        s_ao.init = -1;   /* stays so unless all of it works */
        D3D12_DESCRIPTOR_HEAP_DESC hd; memset(&hd, 0, sizeof hd);
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = AO_SETS * AO_VIEWS; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (!ao_root() || !ao_shaders() ||
            FAILED(s_d3d.device->lpVtbl->CreateDescriptorHeap(s_d3d.device, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_ao.heap))) {
            fprintf(stderr, "[AO] could not be set up -- off%c", 10);
            return 0;
        }
        s_ao.inc = s_d3d.device->lpVtbl->GetDescriptorHandleIncrementSize(s_d3d.device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        s_ao.radius = ao_env(getenv("AO_RADIUS"), 200.0f, 5.0f, 2000.0f);
        s_ao.power = ao_env(getenv("AO_POWER"), 1.8f, 0.1f, 8.0f);
        s_ao.ambient = ao_env(getenv("AO_AMBIENT"), 1.25f, 0.0f, 100.0f);
        s_ao.view = (int)ao_env(getenv("AO_VIEW"), 0.0f, 0.0f, 3.0f);
        s_ao.init = 1;
    }
    if (s_ao.w != w || s_ao.h != h || s_ao.half != half) {
        rsx_late_wait();   /* the card may still use the old ones */
        for (int i = 0; i < AOT_N; i++) if (s_ao.t[i]) { s_ao.t[i]->lpVtbl->Release(s_ao.t[i]); s_ao.t[i] = NULL; }
        const D3D12_RESOURCE_STATES ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        if (!ao_tex(AOT_AO, DXGI_FORMAT_R16G16_FLOAT, half ? (w + 1) / 2 : w, half ? (h + 1) / 2 : h, 1, ua) ||
            !ao_tex(AOT_IN, DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 0, D3D12_RESOURCE_STATE_COPY_DEST) ||
            !ao_tex(AOT_OUT, DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 1, ua)) {
            fprintf(stderr, "[AO] no memory for %ux%u -- off%c", w, h, 10);
            s_ao.init = -1;
            return 0;
        }
        s_ao.w = w; s_ao.h = h; s_ao.half = half;
    }
    return 1;
}
static int ao_rt(u32 off)   /* the picture of the scene's size there (the game uses the same memory for smaller ones too) */
{
    for (int i = 0; i < MAX_OFF_RTS; i++) {
        const OffRT* r = &s_d3d.off_rt[i];
        if (r->res && r->off == off && r->w == RBW && r->h == RBH && r->dxgi == (u32)DXGI_FORMAT_R8G8B8A8_UNORM) return i;
    }
    return -1;
}
/* In front of a draw of the replay. The caller must set descriptor heaps and graphics root tables again when this returns 1; the
 * graphics root signature, the render targets and all resource states are as before. */
static __declspec(noinline) int ao_run(void)
{
    ID3D12GraphicsCommandList* cl = s_d3d.cmd_list;
    const AoScene* a = &s_ao_exec; const u32 w = RBW, h = RBH;
    const int mode = ao_mode(), half = mode != AO_HIGH || h > 1600, slices = mode == AO_LOW ? 2 : half && mode == AO_HIGH ? 4 : 3,
              steps = mode == AO_LOW ? 4 : half && mode == AO_HIGH ? 8 : 6;
    const int lit = ao_rt(a->rt_off), alb = ao_rt(a->t0), nrm = ao_rt(a->t1), z = zs_find_off(a->zeta_off, a->zw, a->zh);
    if (lit < 0 || alb < 0 || nrm < 0 || lit == alb || lit == nrm || alb == nrm || z < 0 || s_zs[z].need_init || s_zs[z].w != w || s_zs[z].h != h) {
        static int said; if (!said) { said = 1; fprintf(stderr, "[AO] scene pictures not found (lit %d, colour %d, normal %d, depth %d): skipped%c", lit, alb, nrm, z, 10); }
        return 0;
    }
    if (!ao_init(w, h, half)) return 0;
    const u32 aw = half ? (w + 1) / 2 : w, ah = half ? (h + 1) / 2 : h;
    const D3D12_RESOURCE_STATES rd = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    const D3D12_RESOURCE_STATES lit0 = s_d3d.off_rt[lit].st, alb0 = s_d3d.off_rt[alb].st, nrm0 = s_d3d.off_rt[nrm].st, z0 = s_zs[z].st;

    s_ao.set = (s_ao.set + 1) % AO_SETS;
    D3D12_CPU_DESCRIPTOR_HANDLE c; RSX_D3D12_CPU_HEAP_START(s_ao.heap)(s_ao.heap, &c); c.ptr += (u64)s_ao.set * AO_VIEWS * s_ao.inc;
    D3D12_SHADER_RESOURCE_VIEW_DESC zv; memset(&zv, 0, sizeof zv);
    zv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; zv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    zv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; zv.Texture2D.MipLevels = 1;
    ID3D12Resource* const sr[5] = { s_zs[z].res, s_d3d.off_rt[nrm].res, s_d3d.off_rt[alb].res, s_ao.t[AOT_IN], s_ao.t[AOT_AO] };
    for (int i = 0; i < 5; i++, c.ptr += s_ao.inc) s_d3d.device->lpVtbl->CreateShaderResourceView(s_d3d.device, sr[i], i ? NULL : &zv, c);
    s_d3d.device->lpVtbl->CreateUnorderedAccessView(s_d3d.device, s_ao.t[AOT_AO], NULL, NULL, c); c.ptr += s_ao.inc;
    s_d3d.device->lpVtbl->CreateUnorderedAccessView(s_d3d.device, s_ao.t[AOT_OUT], NULL, NULL, c);

    off_rt_transition(lit, D3D12_RESOURCE_STATE_COPY_SOURCE);
    smaa_barrier(s_ao.t[AOT_IN], &s_ao.st[AOT_IN], D3D12_RESOURCE_STATE_COPY_DEST);
    cl->lpVtbl->CopyResource(cl, s_ao.t[AOT_IN], s_d3d.off_rt[lit].res);
    smaa_barrier(s_ao.t[AOT_IN], &s_ao.st[AOT_IN], rd);
    off_rt_transition(alb, rd); off_rt_transition(nrm, rd); zs_transition(z, rd);
    smaa_barrier(s_ao.t[AOT_AO], &s_ao.st[AOT_AO], ua);
    smaa_barrier(s_ao.t[AOT_OUT], &s_ao.st[AOT_OUT], ua);

    ID3D12DescriptorHeap* hs[1] = { s_ao.heap };
    cl->lpVtbl->SetDescriptorHeaps(cl, 1, hs);
    cl->lpVtbl->SetComputeRootSignature(cl, s_ao.rs);
    const float k[28] = {
        1.0f / (float)w, 1.0f / (float)h, (float)w, (float)h, 1.0f / (float)aw, 1.0f / (float)ah, (float)aw, (float)ah,
        a->tx, a->ty, 1.00001f, -10.0001f, s_ao.radius, s_ao.power, s_ao.ambient, (float)s_ao.view,
        a->ax[0][0], a->ax[0][1], a->ax[0][2], (float)slices, a->ax[1][0], a->ax[1][1], a->ax[1][2], (float)steps,
        a->ax[2][0], a->ax[2][1], a->ax[2][2], 0.12f * (float)h };
    cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, 28, k, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE g; RSX_D3D12_GPU_HEAP_START(s_ao.heap)(s_ao.heap, &g); g.ptr += (u64)s_ao.set * AO_VIEWS * s_ao.inc;
    cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, g);
    cmd_pso(s_ao.pso[0]);
    cl->lpVtbl->Dispatch(cl, (aw + 7) / 8, (ah + 7) / 8, 1);
    smaa_barrier(s_ao.t[AOT_AO], &s_ao.st[AOT_AO], rd);
    cmd_pso(s_ao.pso[1]);
    cl->lpVtbl->Dispatch(cl, (w + 7) / 8, (h + 7) / 8, 1);

    smaa_barrier(s_ao.t[AOT_OUT], &s_ao.st[AOT_OUT], D3D12_RESOURCE_STATE_COPY_SOURCE);
    off_rt_transition(lit, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->lpVtbl->CopyResource(cl, s_d3d.off_rt[lit].res, s_ao.t[AOT_OUT]);
    off_rt_transition(lit, lit0); off_rt_transition(alb, alb0); off_rt_transition(nrm, nrm0); zs_transition(z, z0);
    if (s_ao.logged != mode) {
        static const char* const nm[] = { "off", "low", "medium", "high" };
        s_ao.logged = mode;
        fprintf(stderr, "[AO] %s active, scene %ux%u, occlusion %ux%u, view %.0f x %.0f degrees%c", nm[mode], w, h, aw, ah,
                atanf(a->tx) * 114.59156f, atanf(a->ty) * 114.59156f, 10);
    }
    return 1;
}
