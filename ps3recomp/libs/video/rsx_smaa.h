/* SMAA=1: SMAA 1x edge anti-aliasing (third_party/smaa, MIT) on the finished 3D scene, before the game draws its HUD.
 *
 * Included by rsx_d3d12_backend.c. It needs nothing at record time: the replay finds the draw that puts the
 * post-processed scene on the display buffer (smaa_find_composite) and runs three compute passes right after it:
 * edges -> blending weights -> blend, then copies the result back. HUD and menus are drawn later or have no scene, so
 * text is never touched. Off while DLSS or FSR runs. Works on every GPU.
 *
 * SMAA_QUALITY=low|medium|high|ultra (default high). SMAA_PHASE=0/1: one PS3_AB phase. SMAA_SPLIT=1 (debug): only the right half of the picture. */
#include "../../third_party/smaa/AreaTex.h"
#include "../../third_party/smaa/SearchTex.h"

static const char s_smaa_lib[] =
#include "../../third_party/smaa/smaa_hlsl.inc"
;
/* Compute port of the library's sampling: explicit mip 0 everywhere, "discard" = no edge. */
static const char s_smaa_pre[] =
    "cbuffer K : register(b0) { float4 rt; float4 opt; };\n"
    "#define SMAA_RT_METRICS rt\n"
    "#define SMAA_CUSTOM_SL\n"
    "SamplerState LinearSampler : register(s0);\nSamplerState PointSampler : register(s1);\n"
    "#define SMAATexture2D(tex) Texture2D tex\n#define SMAATexturePass2D(tex) tex\n"
    "#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(LinearSampler, coord, 0)\n"
    "#define SMAASampleLevelZeroPoint(tex, coord) tex.SampleLevel(PointSampler, coord, 0)\n"
    "#define SMAASampleLevelZeroOffset(tex, coord, offset) tex.SampleLevel(LinearSampler, coord, 0, offset)\n"
    "#define SMAASample(tex, coord) tex.SampleLevel(LinearSampler, coord, 0)\n"
    "#define SMAASamplePoint(tex, coord) tex.SampleLevel(PointSampler, coord, 0)\n"
    "#define SMAASampleOffset(tex, coord, offset) tex.SampleLevel(LinearSampler, coord, 0, offset)\n"
    "#define SMAA_FLATTEN [flatten]\n#define SMAA_BRANCH [branch]\n"
    "#define SMAATexture2DMS2(tex) Texture2DMS<float4, 2> tex\n#define SMAALoad(tex, pos, sample) tex.Load(pos, sample)\n"
    "#define discard return float2(0.0, 0.0)\n";
static const char s_smaa_post[] =
    "\n#undef discard\n"
    "Texture2D colorTex : register(t0);\nTexture2D edgesTex : register(t1);\nTexture2D areaTex : register(t2);\n"
    "Texture2D searchTex : register(t3);\nTexture2D blendTex : register(t4);\n"
    "RWTexture2D<unorm float2> oEdges : register(u0);\nRWTexture2D<unorm float4> oBlend : register(u1);\n"
    "RWTexture2D<unorm float4> oColor : register(u2);\n"
    "bool outside(uint2 p) { return p.x >= (uint)rt.z || p.y >= (uint)rt.w; }\n"
    "[numthreads(8, 8, 1)] void edges_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (outside(id.xy)) return;\n"
    "  float2 tc = (float2(id.xy) + 0.5) * rt.xy; float4 o[3];\n"
    "  SMAAEdgeDetectionVS(tc, o);\n"
    "  oEdges[id.xy] = SMAAColorEdgeDetectionPS(tc, o, colorTex);\n"
    "}\n"
    "[numthreads(8, 8, 1)] void weights_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (outside(id.xy)) return;\n"
    "  float2 tc = (float2(id.xy) + 0.5) * rt.xy, pc; float4 o[3];\n"
    "  SMAABlendingWeightCalculationVS(tc, pc, o);\n"
    "  oBlend[id.xy] = SMAABlendingWeightCalculationPS(tc, pc, o, edgesTex, areaTex, searchTex, float4(0, 0, 0, 0));\n"
    "}\n"
    /* The library's neighbourhood blend, with the mix done on linear light: the display buffer holds gamma-encoded
     * colours, and mixing those directly makes edges against dark sky too dark. */
    "float3 lin(int2 p) { return pow(max(colorTex.Load(int3(clamp(p, int2(0, 0), int2(rt.zw) - 1), 0)).rgb, 0.0), 2.2); }\n"
    "[numthreads(8, 8, 1)] void blend_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (outside(id.xy)) return;\n"
    "  const int2 p = int2(id.xy);\n"
    "  const float4 c = colorTex.Load(int3(p, 0));\n"
    "  float4 a;\n"
    "  a.x = blendTex.Load(int3(p + int2(1, 0), 0)).a; a.y = blendTex.Load(int3(p + int2(0, 1), 0)).g;\n"
    "  a.wz = blendTex.Load(int3(p, 0)).xz;\n"
    "  if (dot(a, float4(1, 1, 1, 1)) < 1e-5 || (opt.x > 0.5 && float(p.x) < rt.z * 0.5)) { oColor[id.xy] = c; return; }\n"
    "  const bool h = max(a.x, a.z) > max(a.y, a.w);\n"
    "  const float2 w = h ? a.xz : a.yw;\n"
    "  const float2 k = w / (w.x + w.y);\n"
    "  const float3 m = lin(p);\n"
    "  const float3 r = k.x * lerp(m, lin(p + (h ? int2(1, 0) : int2(0, 1))), w.x)\n"
    "                 + k.y * lerp(m, lin(p - (h ? int2(1, 0) : int2(0, 1))), w.y);\n"
    "  oColor[id.xy] = float4(pow(r, 1.0 / 2.2), c.a);\n"
    "}\n";

/* FXAA 3.11-style quality compute pass: single pass from tColor (t0) to oColor (u2), before HUD. */
static const char s_fxaa_cs[] =
    "cbuffer K : register(b0) { float4 rt; float4 opt; };\n"
    "SamplerState LinearSampler : register(s0);\n"
    "Texture2D<float4> tColor : register(t0);\n"
    "RWTexture2D<unorm float4> oColor : register(u2);\n"
    "float luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }\n"
    "float3 samp(float2 uv) { return tColor.SampleLevel(LinearSampler, uv, 0).rgb; }\n"
    "[numthreads(8, 8, 1)] void fxaa_cs(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)rt.z || id.y >= (uint)rt.w) return;\n"
    "  float2 uv = (float2(id.xy) + 0.5) * rt.xy;\n"
    "  float4 c0 = tColor.Load(int3(id.xy, 0));\n"
    "  if (opt.x > 0.5 && id.x < (uint)(rt.z * 0.5)) { oColor[id.xy] = c0; return; }\n"
    "  float lM = luma(c0.rgb);\n"
    "  float lN = luma(samp(uv + float2(0, -rt.y)));\n"
    "  float lS = luma(samp(uv + float2(0,  rt.y)));\n"
    "  float lW = luma(samp(uv + float2(-rt.x, 0)));\n"
    "  float lE = luma(samp(uv + float2( rt.x, 0)));\n"
    "  float lMin = min(lM, min(min(lN, lS), min(lW, lE)));\n"
    "  float lMax = max(lM, max(max(lN, lS), max(lW, lE)));\n"
    "  float range = lMax - lMin;\n"
    "  if (range < max(0.0312, lMax * 0.125)) { oColor[id.xy] = c0; return; }\n"
    "  float lNW = luma(samp(uv + float2(-rt.x, -rt.y)));\n"
    "  float lNE = luma(samp(uv + float2( rt.x, -rt.y)));\n"
    "  float lSW = luma(samp(uv + float2(-rt.x,  rt.y)));\n"
    "  float lSE = luma(samp(uv + float2( rt.x,  rt.y)));\n"
    "  float lNS = lN + lS, lWE = lW + lE;\n"
    "  float sub = saturate(abs(0.25 * (lNS + lWE) - lM) / range);\n"
    "  sub = (-2.0 * sub + 3.0) * sub * sub;\n"
    "  float subBlend = sub * sub * 0.75;\n"
    "  float edgeH = abs(-2.0 * lW + lNW + lSW) + abs(-2.0 * lM + lNS) * 2.0 + abs(-2.0 * lE + lNE + lSE);\n"
    "  float edgeV = abs(-2.0 * lN + lNW + lNE) + abs(-2.0 * lM + lWE) * 2.0 + abs(-2.0 * lS + lSW + lSE);\n"
    "  bool isH = edgeH >= edgeV;\n"
    "  float stepLen = isH ? rt.y : rt.x;\n"
    "  float l1 = isH ? lN : lW, l2 = isH ? lS : lE;\n"
    "  float g1 = abs(l1 - lM), g2 = abs(l2 - lM);\n"
    "  if (g1 >= g2) stepLen = -stepLen;\n"
    "  float lLocal = 0.5 * ((g1 >= g2 ? l1 : l2) + lM);\n"
    "  float gScaled = 0.25 * max(g1, g2);\n"
    "  float2 posB = uv + (isH ? float2(0, stepLen * 0.5) : float2(stepLen * 0.5, 0));\n"
    "  float2 off = isH ? float2(rt.x, 0) : float2(0, rt.y);\n"
    "  float2 uv1 = posB - off, uv2 = posB + off;\n"
    "  float lEnd1 = luma(samp(uv1)) - lLocal, lEnd2 = luma(samp(uv2)) - lLocal;\n"
    "  bool done1 = abs(lEnd1) >= gScaled, done2 = abs(lEnd2) >= gScaled;\n"
    "  [unroll] for (int it = 0; it < 6; it++) {\n"
    "    if (!done1) { uv1 -= off; lEnd1 = luma(samp(uv1)) - lLocal; done1 = abs(lEnd1) >= gScaled; }\n"
    "    if (!done2) { uv2 += off; lEnd2 = luma(samp(uv2)) - lLocal; done2 = abs(lEnd2) >= gScaled; }\n"
    "  }\n"
    "  float d1 = isH ? (uv.x - uv1.x) : (uv.y - uv1.y);\n"
    "  float d2 = isH ? (uv2.x - uv.x) : (uv2.y - uv.y);\n"
    "  bool d1Closer = d1 < d2;\n"
    "  float dMin = min(d1, d2);\n"
    "  bool goodSpan = (d1Closer ? lEnd1 : lEnd2) < 0.0 != (lM - lLocal < 0.0);\n"
    "  float edgeBlend = goodSpan ? (0.5 - dMin / max(d1 + d2, 1e-5)) : 0.0;\n"
    "  float blend = max(edgeBlend, subBlend);\n"
    "  float2 fuv = uv + (isH ? float2(0, stepLen * blend) : float2(stepLen * blend, 0));\n"
    "  oColor[id.xy] = float4(samp(fuv), c0.a);\n"
    "}\n";

enum { AA_OFF = 0, AA_FXAA = 1, AA_SMAA_MED = 2, AA_SMAA_HIGH = 3, AA_SMAA_ULTRA = 4 };
enum { SMT_IN, SMT_EDGES, SMT_BLEND, SMT_OUT, SMT_AREA, SMT_SEARCH, SMT_N };
static struct {
    int init, split, logged, smaa_preset; u32 w, h; UINT inc;
    ID3D12RootSignature* rs; ID3D12PipelineState* pso[3]; ID3D12PipelineState* pso_fxaa; ID3D12DescriptorHeap* heap;
    ID3D12Resource* t[SMT_N]; D3D12_RESOURCE_STATES st[SMT_N];
    ID3D12Resource* up; int luts_done;
} s_sm;

/* What the settings menu chose while the game runs (rsx_gfxset), -1 = nothing yet: getenv() in this file is
 * rsx_getenv_cache.h's and keeps answering what the game started with. */
static volatile int s_aa_pick = -1;
static int smaa_parse(const char* aa)
{
    return !_stricmp(aa, "fxaa") ? AA_FXAA : !_stricmp(aa, "smaa_medium") ? AA_SMAA_MED : !_stricmp(aa, "smaa_high") ? AA_SMAA_HIGH
         : !_stricmp(aa, "smaa_ultra") ? AA_SMAA_ULTRA : AA_OFF;
}
static int smaa_mode(void)
{
    static int env_on = -1;
    if (env_on < 0) { const char* e = getenv("SMAA"); env_on = (e && *e == '1') ? 1 : 0; }
    int m = AA_OFF;
    const char* aa = getenv("AA_MODE");
    if (s_aa_pick >= 0) m = s_aa_pick;
    else if (aa && *aa) m = smaa_parse(aa);
    else {
        const char* up = getenv("UPSCALER");
        if (env_on || (up && !_stricmp(up, "smaa"))) {
            const char* q = getenv("SMAA_QUALITY");
            if (q && !_stricmp(q, "medium")) m = AA_SMAA_MED;
            else if (q && !_stricmp(q, "ultra")) m = AA_SMAA_ULTRA;
            else m = AA_SMAA_HIGH;
        }
    }
#ifdef PS3RECOMP_DLSS
    if (m && rsx_dlss_active()) return AA_OFF;
#endif
    if (m) {   /* SMAA_PHASE=0/1: only in that PS3_AB phase */
        extern volatile int g_ab_phase; static int ph = -2;
        if (ph == -2) { const char* p = getenv("SMAA_PHASE"); ph = (p && *p) ? (atoi(p) & 1) : -1; }
        if (ph >= 0 && (g_ab_phase & 1) != ph) return AA_OFF;
    }
    return s_sm.init >= 0 ? m : AA_OFF;
}
static int smaa_on(void) { return smaa_mode() != AA_OFF; }
static void smaa_barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES* cur, D3D12_RESOURCE_STATES to)
{
    D3D12_RESOURCE_BARRIER b; memset(&b, 0, sizeof b);
    if (*cur == to) return;
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = *cur; b.Transition.StateAfter = to;
    s_d3d.cmd_list->lpVtbl->ResourceBarrier(s_d3d.cmd_list, 1, &b);
    *cur = to;
}
static int smaa_tex(int i, DXGI_FORMAT f, u32 w, u32 h, int uav, D3D12_RESOURCE_STATES st)
{
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC d; memset(&d, 0, sizeof d);
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = 1;
    d.Format = f; d.SampleDesc.Count = 1; d.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &d, st, NULL,
                                                             &IID_ID3D12Resource, (void**)&s_sm.t[i]))) return 0;
    s_sm.st[i] = st;
    return 1;
}
static int smaa_build_fxaa(void)
{
    if (s_sm.pso_fxaa) return 1;
    ID3DBlob *cs = NULL, *err = NULL;
    int ok = SUCCEEDED(D3DCompile(s_fxaa_cs, sizeof s_fxaa_cs - 1, "fxaa", NULL, NULL, "fxaa_cs", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err)) && cs;
    if (!ok && err) fprintf(stderr, "[FXAA] %s%c", (const char*)err->lpVtbl->GetBufferPointer(err), 10);
    if (err) err->lpVtbl->Release(err);
    if (!ok) return 0;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
    pd.pRootSignature = s_sm.rs; pd.CS.pShaderBytecode = cs->lpVtbl->GetBufferPointer(cs); pd.CS.BytecodeLength = cs->lpVtbl->GetBufferSize(cs);
    ok = SUCCEEDED(s_d3d.device->lpVtbl->CreateComputePipelineState(s_d3d.device, &pd, &IID_ID3D12PipelineState, (void**)&s_sm.pso_fxaa));
    cs->lpVtbl->Release(cs);
    return ok;
}
static int smaa_shaders(int preset)
{
    const char* ps = preset == AA_SMAA_MED ? "MEDIUM" : preset == AA_SMAA_ULTRA ? "ULTRA" : "HIGH";
    { const char* e = getenv("SMAA_SPLIT"); s_sm.split = e && *e == '1'; }
    for (int k = 0; k < 3; k++) {
        if (s_sm.pso[k]) { s_sm.pso[k]->lpVtbl->Release(s_sm.pso[k]); s_sm.pso[k] = NULL; }
    }
    const size_t cap = sizeof s_smaa_pre + sizeof s_smaa_lib + sizeof s_smaa_post + 64;
    char* src = (char*)malloc(cap);
    if (!src) return 0;
    const int n = snprintf(src, cap, "#define SMAA_PRESET_%s\n%s%s%s", ps, s_smaa_pre, s_smaa_lib, s_smaa_post);
    static const char* const entry[3] = { "edges_cs", "weights_cs", "blend_cs" };
    int ok = 1;
    for (int k = 0; ok && k < 3; k++) {
        ID3DBlob *cs = NULL, *err = NULL;
        ok = SUCCEEDED(D3DCompile(src, (SIZE_T)n, "smaa", NULL, NULL, entry[k], "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err)) && cs;
        if (!ok && err) fprintf(stderr, "[SMAA] %s: %s%c", entry[k], (const char*)err->lpVtbl->GetBufferPointer(err), 10);
        if (err) err->lpVtbl->Release(err);
        if (!ok) break;
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
        pd.pRootSignature = s_sm.rs; pd.CS.pShaderBytecode = cs->lpVtbl->GetBufferPointer(cs); pd.CS.BytecodeLength = cs->lpVtbl->GetBufferSize(cs);
        ok = SUCCEEDED(s_d3d.device->lpVtbl->CreateComputePipelineState(s_d3d.device, &pd, &IID_ID3D12PipelineState, (void**)&s_sm.pso[k]));
        cs->lpVtbl->Release(cs);
    }
    free(src);
    if (ok) { s_sm.smaa_preset = preset; fprintf(stderr, "[SMAA] ON (quality %s)%c", ps, 10); }
    return ok;
}
static int smaa_root(void)
{
    D3D12_DESCRIPTOR_RANGE r[2]; memset(r, 0, sizeof r);
    r[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r[0].NumDescriptors = 5;
    r[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; r[1].NumDescriptors = 3; r[1].OffsetInDescriptorsFromTableStart = 5;
    D3D12_ROOT_PARAMETER p[2]; memset(p, 0, sizeof p);
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 8;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p[1].DescriptorTable.NumDescriptorRanges = 2; p[1].DescriptorTable.pDescriptorRanges = r;
    D3D12_STATIC_SAMPLER_DESC s[2]; memset(s, 0, sizeof s);
    for (int i = 0; i < 2; i++) {
        s[i].Filter = i ? D3D12_FILTER_MIN_MAG_MIP_POINT : D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        s[i].AddressU = s[i].AddressV = s[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        s[i].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER; s[i].MaxLOD = D3D12_FLOAT32_MAX; s[i].ShaderRegister = (UINT)i;
    }
    D3D12_ROOT_SIGNATURE_DESC d; memset(&d, 0, sizeof d);
    d.NumParameters = 2; d.pParameters = p; d.NumStaticSamplers = 2; d.pStaticSamplers = s;
    ID3DBlob *sig = NULL, *err = NULL;
    HRESULT hr = D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (err) err->lpVtbl->Release(err);
    if (FAILED(hr) || !sig) return 0;
    hr = s_d3d.device->lpVtbl->CreateRootSignature(s_d3d.device, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
                                                   &IID_ID3D12RootSignature, (void**)&s_sm.rs);
    sig->lpVtbl->Release(sig);
    return SUCCEEDED(hr);
}
/* The two lookup tables: rows copied into an upload buffer, then into the textures on this command list. */
static int smaa_luts(void)
{
    enum { AP = 512, SP = 256, SO = AP * AREATEX_HEIGHT };   /* rows padded to 256 bytes; SO is 512-aligned */
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC bd; memset(&bd, 0, sizeof bd);
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = SO + SP * SEARCHTEX_HEIGHT; bd.Height = 1; bd.DepthOrArraySize = 1;
    bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    u8* m = NULL; D3D12_RANGE nr = {0, 0};
    if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                             NULL, &IID_ID3D12Resource, (void**)&s_sm.up)) ||
        FAILED(s_sm.up->lpVtbl->Map(s_sm.up, 0, &nr, (void**)&m))) return 0;
    for (u32 y = 0; y < AREATEX_HEIGHT; y++) memcpy(m + (size_t)y * AP, areaTexBytes + (size_t)y * AREATEX_PITCH, AREATEX_PITCH);
    for (u32 y = 0; y < SEARCHTEX_HEIGHT; y++) memcpy(m + SO + (size_t)y * SP, searchTexBytes + (size_t)y * SEARCHTEX_PITCH, SEARCHTEX_PITCH);
    s_sm.up->lpVtbl->Unmap(s_sm.up, 0, NULL);
    if (!smaa_tex(SMT_AREA, DXGI_FORMAT_R8G8_UNORM, AREATEX_WIDTH, AREATEX_HEIGHT, 0, D3D12_RESOURCE_STATE_COPY_DEST) ||
        !smaa_tex(SMT_SEARCH, DXGI_FORMAT_R8_UNORM, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 0, D3D12_RESOURCE_STATE_COPY_DEST)) return 0;
    for (int i = 0; i < 2; i++) {
        D3D12_TEXTURE_COPY_LOCATION d, s; memset(&d, 0, sizeof d); memset(&s, 0, sizeof s);
        d.pResource = s_sm.t[SMT_AREA + i]; d.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        s.pResource = s_sm.up; s.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        s.PlacedFootprint.Offset = i ? SO : 0;
        s.PlacedFootprint.Footprint.Format = i ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8_UNORM;
        s.PlacedFootprint.Footprint.Width = i ? SEARCHTEX_WIDTH : AREATEX_WIDTH;
        s.PlacedFootprint.Footprint.Height = i ? SEARCHTEX_HEIGHT : AREATEX_HEIGHT;
        s.PlacedFootprint.Footprint.Depth = 1; s.PlacedFootprint.Footprint.RowPitch = i ? SP : AP;
        s_d3d.cmd_list->lpVtbl->CopyTextureRegion(s_d3d.cmd_list, &d, 0, 0, 0, &s, NULL);
        smaa_barrier(s_sm.t[SMT_AREA + i], &s_sm.st[SMT_AREA + i], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    return 1;
}
static int smaa_alloc_size(u32 w, u32 h)
{
    const D3D12_RESOURCE_STATES ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    for (int i = 0; i < 4; i++) {
        if (s_sm.t[i]) { s_sm.t[i]->lpVtbl->Release(s_sm.t[i]); s_sm.t[i] = NULL; }
    }
    if (!smaa_tex(SMT_IN, DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 0, D3D12_RESOURCE_STATE_COPY_DEST) ||
        !smaa_tex(SMT_EDGES, DXGI_FORMAT_R8G8_UNORM, w, h, 1, ua) || !smaa_tex(SMT_BLEND, DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 1, ua) ||
        !smaa_tex(SMT_OUT, DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 1, ua)) return 0;
    D3D12_CPU_DESCRIPTOR_HANDLE c; RSX_D3D12_CPU_HEAP_START(s_sm.heap)(s_sm.heap, &c);
    static const u8 srv[5] = { SMT_IN, SMT_EDGES, SMT_AREA, SMT_SEARCH, SMT_BLEND }, uav[3] = { SMT_EDGES, SMT_BLEND, SMT_OUT };
    for (int i = 0; i < 5; i++, c.ptr += s_sm.inc) s_d3d.device->lpVtbl->CreateShaderResourceView(s_d3d.device, s_sm.t[srv[i]], NULL, c);
    for (int i = 0; i < 3; i++, c.ptr += s_sm.inc) s_d3d.device->lpVtbl->CreateUnorderedAccessView(s_d3d.device, s_sm.t[uav[i]], NULL, NULL, c);
    s_sm.w = w; s_sm.h = h;
    return 1;
}
static int smaa_init(u32 w, u32 h, int mode)
{
    if (s_sm.init < 0) return 0;
    if (s_sm.init > 0) {
        if (s_sm.w != w || s_sm.h != h) {
            rsx_late_wait();
            if (!smaa_alloc_size(w, h)) { s_sm.init = -1; return 0; }
        }
        if (mode == AA_FXAA) return smaa_build_fxaa();
        if (mode >= AA_SMAA_MED && s_sm.smaa_preset != mode) {
            rsx_late_wait();
            if (!smaa_shaders(mode)) { s_sm.init = -1; return 0; }
        }
        return 1;
    }
    s_sm.init = -1;
    D3D12_DESCRIPTOR_HEAP_DESC hd; memset(&hd, 0, sizeof hd);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 8; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (!smaa_root() || !smaa_build_fxaa() ||
        FAILED(s_d3d.device->lpVtbl->CreateDescriptorHeap(s_d3d.device, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_sm.heap)) ||
        !smaa_luts()) {
        fprintf(stderr, "[SMAA] could not be set up -- off%c", 10);
        return 0;
    }
    if (mode >= AA_SMAA_MED && !smaa_shaders(mode)) {
        fprintf(stderr, "[SMAA] could not be set up -- off%c", 10);
        return 0;
    }
    s_sm.inc = s_d3d.device->lpVtbl->GetDescriptorHandleIncrementSize(s_d3d.device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    if (!smaa_alloc_size(w, h)) {
        fprintf(stderr, "[SMAA] could not be set up -- off%c", 10);
        return 0;
    }
    s_sm.init = 1;
    return 1;
}

/* Index of the draw that puts the finished scene on the display buffer, 0xFFFFFFFF if this batch has none (menus,
 * loading screens, video): the first opaque full-screen triangle or quad without depth test after the last draw of
 * the main scene. The same rule as rsx_dlss_note_draw, from the records. */
static u32 smaa_find_composite(void)
{
    static int s_scene_open = 0;            /* a frame split left the scene in an earlier batch */
    const u32 n = s_rf_count < MAX_DRAWS ? s_rf_count : MAX_DRAWS, gw = s_d3d.width, gh = s_d3d.height;
    u32 at = n, found = 0xFFFFFFFFu; int scene = 0;
    while (at > 0) {
        const D3D12DrawRecord* r = &RFD(at - 1);
        if (r->is_vp && !r->is_clear && r->rt_off && r->rt_w == gw && r->rt_h == gh && r->zeta_off && r->zw == gw && r->zh == gh &&
            (r->cull & 0x100u) && (!r->vp_w || (r->vp_w == gw && r->vp_h == gh))) { scene = 1; break; }
        at--;
    }
    if (scene || s_scene_open)
        for (u32 i = at; i < n; i++) {
            const D3D12DrawRecord* r = &RFD(i);
            if (r->is_vp && !r->is_clear && !r->rt_off && !r->blend && !(r->cull & 0x100u) && r->vertex_count >= 3 && r->vertex_count <= 6 &&
                r->vp_w == gw && r->vp_h == gh) { found = i; break; }
        }
    s_scene_open = !s_rf_present && (scene || s_scene_open) && found == 0xFFFFFFFFu;
    return found;
}

/* Runs on the display buffer `res` (its state in *st, restored on return). The caller must set descriptor heaps and
 * graphics root tables again when this returns 1; the graphics root signature and the other bindings stay. */
static int smaa_run(ID3D12Resource* res, D3D12_RESOURCE_STATES* st)
{
    ID3D12GraphicsCommandList* cl = s_d3d.cmd_list;
    const u32 w = RBW, h = RBH;
    const int mode = smaa_mode();
    if (!mode || !smaa_init(w, h, mode)) return 0;
    const D3D12_RESOURCE_STATES orig = *st, rd = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, ua = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    smaa_barrier(res, st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    smaa_barrier(s_sm.t[SMT_IN], &s_sm.st[SMT_IN], D3D12_RESOURCE_STATE_COPY_DEST);
    cl->lpVtbl->CopyResource(cl, s_sm.t[SMT_IN], res);
    smaa_barrier(s_sm.t[SMT_IN], &s_sm.st[SMT_IN], rd);
    smaa_barrier(s_sm.t[SMT_OUT], &s_sm.st[SMT_OUT], ua);
    ID3D12DescriptorHeap* hs[1] = { s_sm.heap };
    cl->lpVtbl->SetDescriptorHeaps(cl, 1, hs);
    cl->lpVtbl->SetComputeRootSignature(cl, s_sm.rs);
    const float k[8] = { 1.0f / (float)w, 1.0f / (float)h, (float)w, (float)h, s_sm.split ? 1.0f : 0.0f, 0, 0, 0 };
    cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, 8, k, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE g; RSX_D3D12_GPU_HEAP_START(s_sm.heap)(s_sm.heap, &g);
    cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, g);
    if (mode == AA_FXAA) {
        cmd_pso(s_sm.pso_fxaa);
        cl->lpVtbl->Dispatch(cl, (w + 7) / 8, (h + 7) / 8, 1);
    } else {
        smaa_barrier(s_sm.t[SMT_EDGES], &s_sm.st[SMT_EDGES], ua);
        smaa_barrier(s_sm.t[SMT_BLEND], &s_sm.st[SMT_BLEND], ua);
        for (int p = 0; p < 3; p++) {
            cmd_pso(s_sm.pso[p]);
            cl->lpVtbl->Dispatch(cl, (w + 7) / 8, (h + 7) / 8, 1);
            if (p < 2) smaa_barrier(s_sm.t[SMT_EDGES + p], &s_sm.st[SMT_EDGES + p], rd);
        }
    }
    smaa_barrier(s_sm.t[SMT_OUT], &s_sm.st[SMT_OUT], D3D12_RESOURCE_STATE_COPY_SOURCE);
    smaa_barrier(res, st, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->lpVtbl->CopyResource(cl, res, s_sm.t[SMT_OUT]);
    smaa_barrier(res, st, orig);
    if (s_sm.logged != mode) {
        static const char* const nm[] = { "Off", "FXAA", "SMAA Medium", "SMAA High", "SMAA Ultra" };
        s_sm.logged = mode;
        fprintf(stderr, "[AA] %s active, %ux%u%c", nm[mode], w, h, 10);
    }
    return 1;
}
