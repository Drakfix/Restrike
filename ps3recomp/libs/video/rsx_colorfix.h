#pragma once
/* Post-frame colour correction pass (brightness, contrast, saturation).
 *
 * Included once by rsx_d3d12_backend.c and called right before uiov_render() on
 * presented frames (s_rf_present), while render_targets[fi] holds the finished
 * game picture + game HUD in D3D12_RESOURCE_STATE_RENDER_TARGET.
 *
 * When all three settings are at 100 (original), returns immediately without
 * creating, copying or binding anything. */

volatile int g_ui_color_bright   = -1;   /* rsx_ui_overlay.c, -1 = not set there */
volatile int g_ui_color_contrast = -1;
volatile int g_ui_color_sat      = -1;

extern void rsx_late_wait(void);

static int                   s_cf_state = 0;   /* 0 = idle, 1 = ready, -1 = disabled after error */
static ID3D12RootSignature*  s_cf_rs    = NULL;
static ID3D12PipelineState*  s_cf_pso   = NULL;
static ID3D12DescriptorHeap* s_cf_heap  = NULL;
static ID3D12Resource*       s_cf_tex   = NULL;
static unsigned              s_cf_w     = 0;
static unsigned              s_cf_h     = 0;

static int cf_setting(volatile int* ui, int* env_cache, const char* key)
{
    if (*env_cache == -2) {
        const char* e = getenv(key);
        *env_cache = (e && *e) ? atoi(e) : 100;
    }
    int v = *ui >= 0 ? *ui : *env_cache;
    if (v < 50) v = 50;
    if (v > 150) v = 150;
    return v;
}

static int cf_ab_split(void)
{
    static int ab = -1;
    if (ab < 0) {
        const char* e = getenv("COLOR_AB");
        ab = (e && *e && *e != '0') ? 1 : 0;
    }
    return ab;
}

static void cf_disable(const char* what, HRESULT hr)
{
    fprintf(stderr, "[colorfix] %s failed (0x%08lX), disabled for this run\n", what, (unsigned long)hr);
    if (s_cf_tex)  { s_cf_tex->lpVtbl->Release(s_cf_tex);   s_cf_tex  = NULL; }
    if (s_cf_heap) { s_cf_heap->lpVtbl->Release(s_cf_heap); s_cf_heap = NULL; }
    if (s_cf_pso)  { s_cf_pso->lpVtbl->Release(s_cf_pso);   s_cf_pso  = NULL; }
    if (s_cf_rs)   { s_cf_rs->lpVtbl->Release(s_cf_rs);     s_cf_rs   = NULL; }
    s_cf_w = s_cf_h = 0;
    s_cf_state = -1;
}

static int cf_init(ID3D12Device* dev)
{
    if (s_cf_state) return s_cf_state > 0;
    HRESULT hr;

    /* Root signature: 4 PS 32-bit constants (1/B, K, S, splitX) + 1 SRV table (t0). */
    D3D12_DESCRIPTOR_RANGE rg = {0};
    rg.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    rg.NumDescriptors = 1;
    rg.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER rp[2];
    memset(rp, 0, sizeof rp);
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rp[0].Constants.ShaderRegister = 0;
    rp[0].Constants.Num32BitValues = 4;
    rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp[1].DescriptorTable.NumDescriptorRanges = 1;
    rp[1].DescriptorTable.pDescriptorRanges = &rg;
    rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rd = {0};
    rd.NumParameters = 2;
    rd.pParameters = rp;
    rd.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

    ID3DBlob *sig = NULL, *err = NULL;
    hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (err) { err->lpVtbl->Release(err); err = NULL; }
    if (FAILED(hr)) { cf_disable("root signature serialize", hr); return 0; }
    hr = dev->lpVtbl->CreateRootSignature(
        dev, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
        &IID_ID3D12RootSignature, (void**)&s_cf_rs);
    sig->lpVtbl->Release(sig);
    if (FAILED(hr)) { cf_disable("root signature", hr); return 0; }

    static const char vs[] =
        "struct O { float4 p : SV_POSITION; };\n"
        "O main(uint id : SV_VertexID) {\n"
        "    O o;\n"
        "    float2 uv = float2((id << 1) & 2, id & 2);\n"
        "    o.p = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);\n"
        "    return o;\n"
        "}\n";
    static const char ps[] =
        "cbuffer c : register(b0) { float4 p; };\n"
        "Texture2D<float4> tx : register(t0);\n"
        "float4 main(float4 pos : SV_POSITION) : SV_TARGET {\n"
        "    float4 col = tx.Load(int3(int2(pos.xy), 0));\n"
        "    if (p.w > 0.0 && pos.x >= p.w) return col;\n"
        "    float3 c = saturate(col.rgb);\n"
        "    c = (c > 0.0) ? pow(abs(c), p.x) : 0.0;\n"
        "    float3 lo = (c > 0.0) ? 0.5 * pow(abs(2.0 * c), p.y) : 0.0;\n"
        "    float3 hi = (c < 1.0) ? (1.0 - 0.5 * pow(abs(2.0 * (1.0 - c)), p.y)) : 1.0;\n"
        "    c = (c < 0.5) ? lo : hi;\n"
        "    float g = dot(c, float3(0.2126, 0.7152, 0.0722));\n"
        "    c = saturate(lerp(g.xxx, c, p.z));\n"
        "    float n = frac(52.9829189 * frac(dot(floor(pos.xy), float2(0.06711056, 0.00583715))));\n"
        "    c = saturate(c + (n - 0.5) / 255.0);\n"
        "    return float4(c, col.a);\n"
        "}\n";

    ID3DBlob *vb = NULL, *pb = NULL;
    hr = D3DCompile(vs, sizeof vs - 1, "colorfix_vs", NULL, NULL, "main", "vs_5_0", 0, 0, &vb, &err);
    if (err) { err->lpVtbl->Release(err); err = NULL; }
    if (SUCCEEDED(hr)) {
        hr = D3DCompile(ps, sizeof ps - 1, "colorfix_ps", NULL, NULL, "main", "ps_5_0", 0, 0, &pb, &err);
        if (err) { err->lpVtbl->Release(err); err = NULL; }
    }
    if (FAILED(hr)) {
        if (vb) vb->lpVtbl->Release(vb);
        if (pb) pb->lpVtbl->Release(pb);
        cf_disable("shader compile", hr);
        return 0;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd;
    memset(&pd, 0, sizeof pd);
    pd.pRootSignature = s_cf_rs;
    pd.VS.pShaderBytecode = vb->lpVtbl->GetBufferPointer(vb);
    pd.VS.BytecodeLength  = vb->lpVtbl->GetBufferSize(vb);
    pd.PS.pShaderBytecode = pb->lpVtbl->GetBufferPointer(pb);
    pd.PS.BytecodeLength  = pb->lpVtbl->GetBufferSize(pb);
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = FALSE;
    pd.BlendState.RenderTarget[0].BlendEnable = FALSE;
    pd.BlendState.RenderTarget[0].LogicOp = D3D12_LOGIC_OP_NOOP;
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = UINT_MAX;
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1;
    pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pd.SampleDesc.Count = 1;
    hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void**)&s_cf_pso);
    vb->lpVtbl->Release(vb);
    pb->lpVtbl->Release(pb);
    if (FAILED(hr)) { cf_disable("pipeline state", hr); return 0; }

    D3D12_DESCRIPTOR_HEAP_DESC hd = {0};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 1;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = dev->lpVtbl->CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_cf_heap);
    if (FAILED(hr)) { cf_disable("descriptor heap", hr); return 0; }

    s_cf_state = 1;
    return 1;
}

static int cf_ensure_tex(ID3D12Device* dev, unsigned w, unsigned h)
{
    if (s_cf_tex && s_cf_w == w && s_cf_h == h) return 1;
    if (s_cf_tex) {
        rsx_late_wait();   /* wait for the previous frame before releasing the old copy texture */
        s_cf_tex->lpVtbl->Release(s_cf_tex);
        s_cf_tex = NULL;
        s_cf_w = s_cf_h = 0;
    }

    D3D12_HEAP_PROPERTIES hp = {0};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td = {0};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = w;
    td.Height = h;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    HRESULT hr = dev->lpVtbl->CreateCommittedResource(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &td,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, NULL,
        &IID_ID3D12Resource, (void**)&s_cf_tex);
    if (FAILED(hr)) { cf_disable("copy texture", hr); return 0; }

    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {0};
    sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE ch;
    RSX_D3D12_CPU_HEAP_START(s_cf_heap)(s_cf_heap, &ch);
    dev->lpVtbl->CreateShaderResourceView(dev, s_cf_tex, &sv, ch);
    s_cf_w = w;
    s_cf_h = h;
    return 1;
}

static void rsx_colorfix_apply(
    ID3D12Device* dev, ID3D12GraphicsCommandList* cl, ID3D12Resource* rt,
    D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned w, unsigned h)
{
    static int env_b = -2, env_k = -2, env_s = -2;
    if (s_cf_state < 0 || !w || !h) return;
    const int b = cf_setting(&g_ui_color_bright,   &env_b, "COLOR_BRIGHT");
    const int k = cf_setting(&g_ui_color_contrast, &env_k, "COLOR_CONTRAST");
    const int s = cf_setting(&g_ui_color_sat,      &env_s, "COLOR_SAT");
    if (b == 100 && k == 100 && s == 100) return;

    if (!cf_init(dev) || !cf_ensure_tex(dev, w, h)) return;

    D3D12_RESOURCE_BARRIER bb[2];
    memset(bb, 0, sizeof bb);
    bb[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    bb[0].Transition.pResource = rt;
    bb[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    bb[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    bb[0].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    bb[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    bb[1].Transition.pResource = s_cf_tex;
    bb[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    bb[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    bb[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_DEST;
    cl->lpVtbl->ResourceBarrier(cl, 2, bb);

    cl->lpVtbl->CopyResource(cl, s_cf_tex, rt);

    bb[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    bb[0].Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    bb[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    bb[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    cl->lpVtbl->ResourceBarrier(cl, 2, bb);

    D3D12_VIEWPORT vp = { 0, 0, (float)w, (float)h, 0, 1 };
    D3D12_RECT sc = { 0, 0, (LONG)w, (LONG)h };
    cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
    cl->lpVtbl->RSSetViewports(cl, 1, &vp);
    cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
    cl->lpVtbl->SetGraphicsRootSignature(cl, s_cf_rs);
    cl->lpVtbl->SetDescriptorHeaps(cl, 1, &s_cf_heap);
    float params[4] = {
        100.0f / (float)b,
        (float)k / 100.0f,
        (float)s / 100.0f,
        cf_ab_split() ? (float)w * 0.5f : 0.0f
    };
    cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 4, params, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE gh;
    RSX_D3D12_GPU_HEAP_START(s_cf_heap)(s_cf_heap, &gh);
    cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, gh);
    cl->lpVtbl->SetPipelineState(cl, s_cf_pso);
    cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
}
