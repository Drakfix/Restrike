/* local, inFamous: how people move, point by point, for the upscaler (PEOPLE_MV). Included by rsx_objmv.h.
 *
 * People's points come out of the SPU skinning in world space, into a new place every frame, and their index lists change with the
 * triangles that face away. But the number of a point stays the same: it also picks the texture coordinates, whose array never moves.
 * So each frame's points are kept, and the place of point n in the last frame is where it came from.
 *
 *   recording   pm_note   a person's draw: indices and points (as the game wrote them) go to an upload buffer
 *   replay      pm_pass   the same mesh in the last frame is looked up, and the draw is drawn into the motion buffer of rsx_objmv.h
 *                         with both places. What is not found keeps OM_MARK, FSR's mask */
#define PM_SLOTS 5u                                         /* frames recorded, waiting or on the GPU, and the one before each */
#define PM_BYTES (12u << 20)
#define PM_PAD 128u                                         /* points kept around the range a draw uses: the range changes a little */
#define PM_HEADS 1024u
typedef struct { u64 key; u32 ib, n, pos, lo, cnt, mn, mx, next; float zmin, zmax, c[16], epi[8]; } PmNote;
typedef struct { PmNote* v[2]; u32 n[2], cap[2]; } PmList;
static PmList s_pm_all[OM_LISTS]; static volatile LONG s_pm_nl; static __thread PmList* t_pm;
static ID3D12Resource* s_pm_buf[PM_SLOTS]; static u8* s_pm_map[PM_SLOTS]; static volatile LONG s_pm_used[PM_SLOTS];
static u32 s_pm_slot, s_pm_rslot, s_pm_serial; static volatile int s_pm_ready;     /* s_pm_ready: 0 not yet, 1, -1 no */
static ID3D12RootSignature* s_pm_rs; static ID3D12PipelineState* s_pm_pso;
static PmNote* s_pm_prev; static u32 s_pm_np, s_pm_capp, s_pm_pslot, s_pm_pserial, s_pm_head[PM_HEADS];

/* recording: any thread. t: the draw's state; epi: the words behind its constants; L: its indices, their ranges in bc->dc_bmn / dc_bmx */
static volatile LONG s_pm_no[4];                            /* for the log: not kept because of the program, the arrays, the range, the room */
static __declspec(noinline) void pm_keep(BackendCtx* bc, const VPVSEntry* ve, const D3D12DrawRecord* t, const float* epi, const rsx_state* st, const u32* L, u32 count, u32 nb)
{
    const float (*const c)[4] = (const float (*)[4])st->vertex_constants;
    if (s_pm_ready != 1 || t->blend || (t->cull & 0x8300u) != 0x8300u || c[259][3] == 1.0f) return;
    if ((ve->cuse[8] & 0x7FFu) != 15u || !bc->vpk) { InterlockedIncrement(&s_pm_no[0]); return; }
    VFAttr* const f = &bc->vfa[0]; const VFAttr* const g = bc->vpk > 9u && bc->vfa[9].mode == 1 ? &bc->vfa[9] : bc->vpk > 3u && bc->vfa[3].mode == 1 ? &bc->vfa[3] : NULL;
    if (!g || f->mode != 1 || f->type != 2 || f->n < 3 || f->freq || f->stride < 12u || g->off0 == f->off0) { InterlockedIncrement(&s_pm_no[1]); return; }
    u32 mn = 0xFFFFFFFFu, mx = 0; for (u32 b = 0; b < nb; b++) { if (bc->dc_bmn[b] < mn) mn = bc->dc_bmn[b]; if (bc->dc_bmx[b] > mx) mx = bc->dc_bmx[b]; }
    if (mx < mn || mx - mn > 65535u) { InterlockedIncrement(&s_pm_no[2]); return; }
    const u32 lo = mn > PM_PAD ? mn - PM_PAD : 0u, cnt = mx + PM_PAD + 1u - lo, bytes = count * 4u + cnt * 12u, slot = s_pm_slot;
    if ((u64)f->off0 + (u64)(lo + cnt) * f->stride > 0x7FFFFFFFull || s_pm_used[slot] > (LONG)PM_BYTES) { InterlockedIncrement(&s_pm_no[3]); return; }
    const u32 at = (u32)InterlockedExchangeAdd(&s_pm_used[slot], (LONG)bytes); if (at + bytes > PM_BYTES) { InterlockedIncrement(&s_pm_no[3]); return; }
    PmList* l = t_pm;
    if (!l) { const LONG i = InterlockedIncrement(&s_pm_nl) - 1; if (i >= OM_LISTS) return; l = t_pm = &s_pm_all[i]; }
    const int w = s_om_w;
    if (l->n[w] == l->cap[w]) { const u32 k = l->cap[w] ? l->cap[w] * 2u : 256u; PmNote* const v = (PmNote*)realloc(l->v[w], k * sizeof *v); if (!v) return; l->v[w] = v; l->cap[w] = k; }
    PmNote* const q = &l->v[w][l->n[w]++];
    q->key = vc_mix(vc_mix((u64)g->off0 << 32 | g->stride, (u64)t->tex[0].off << 32 | g->local), f->stride) | 1u;
    q->ib = at; q->n = count; q->pos = at + count * 4u; q->lo = lo; q->cnt = cnt; q->mn = mn; q->mx = mx; q->zmin = t->zmin; q->zmax = t->zmax;
    memcpy(q->c, c[256], 64); memcpy(q->epi, epi, 32);
    u32* o = (u32*)(s_pm_map[slot] + at); for (u32 i = 0; i < count; i++) o[i] = L[i] - lo;
    o += count;
    u32 off = f->off0 + lo * f->stride;
    for (u32 i = 0; i < cnt; ) {
        u32 k = 0x100000u - (off & 0xFFFFFu);                /* bytes up to the end of the page: the next one can lie anywhere */
        if (k < 12u) { u8 e[12]; u32 d[3]; for (u32 j = 0; j < 12u; j++) e[j] = *vf_ptr(f, off + j); memcpy(d, e, 12);
            for (u32 j = 0; j < 3u; j++) *o++ = __builtin_bswap32(d[j]); off += f->stride; i++; continue; }
        const u8* p = vf_ptr(f, off); k = (k - 12u) / f->stride + 1u; if (k > cnt - i) k = cnt - i;
        for (u32 j = 0; j < k; j++, p += f->stride, o += 3) { u32 d[3]; memcpy(d, p, 12); o[0] = __builtin_bswap32(d[0]); o[1] = __builtin_bswap32(d[1]); o[2] = __builtin_bswap32(d[2]); }
        off += k * f->stride; i += k; }
}
static void pm_note(BackendCtx* bc, const WfCtx* W, const rsx_state* st, const u32* L, u32 count, u32 nb) { pm_keep(bc, W->ve, &W->t, W->epi, st, L, count, nb); }
/* the same for a draw d3d12_draw_indexed is about to record (it works all of this out again) */
static __declspec(noinline) void pm_old(const rsx_state* st, u32 first, u32 count)
{
    BackendCtx* const bc = t_bc; const u32 nb = (count + 255u) >> 8;
    if (s_pm_ready != 1 || !st || st->primitive_type != RSX_PRIMITIVE_TRIANGLES || st->vertex_constants[259][3] == 1.0f || st->blend_enable || !st->depth_test_enable ||
        st->imm_active || !st->vertex_attribs[0].enabled || !count || nb > DC_MAXBLK) return;
    D3D12DrawRecord t; memset(&t, 0, sizeof t); t.cull = rsx_cull_key(st); if ((t.cull & 0x8300u) != 0x8300u) return;
    t.rt_off = current_rt_off(&t.rt_w, &t.rt_h, t.rt_mrt); rec_zeta(&t); rec_zrange(&t);
    if (!rsx_dlss_draw_qualifies(st->depth_test_enable, t.zeta_off, t.zw, t.zh, t.rt_off, t.rt_w, t.rt_h, st->viewport_w, st->viewport_h, s_d3d.width, s_d3d.height)) return;
    const int vi = vp_get_vs(st); if (vi < 0 || vi >= s_d3d.vp_vs_n) return;
    const VPVSEntry* const ve = &s_d3d.vp_vs[vi]; if (!ve->cvalid || ve->crel) return;
    vp_pack_begin(st); vf_plan(st, st->vertex_base_index); if (!bc->vf_ok) return;
    static __thread u32* L; static __thread u32 cap;
    if (cap < count) { u32* const v = (u32*)realloc(L, (size_t)count * 8u); if (!v) return; L = v; cap = count * 2u; }
    const int is16 = ((st->index_array_dma >> 4) & 0xFu) == 1u;
    wf_indices(vm_base + cellGcmResolveLocated((st->index_array_dma & 0xFu) == 0, st->index_array_offset) + (u64)first * (is16 ? 2u : 4u), is16, count, L, bc->dc_bmn, bc->dc_bmx);
    t.tex[0].off = bc->cur_texs[0].off;
    const float* const vs = st->viewport_scale; const float* const vo = st->viewport_offset; float e[8] = { 1, 1, 1, 1, 0, 0, 0, 0 };
    if (vs[2] != 0.0f) { e[2] = vs[2]; e[6] = vo[2]; }
    else if (zflat_on() && (vo[2] != 0.0f || st->clip_min == st->clip_max)) { float zo = vo[2] != 0.0f ? vo[2] : st->clip_min; if (!(zo >= 0.0f)) zo = 0.0f; if (zo > 1.0f) zo = 1.0f; e[2] = 0.0f; e[6] = zo; }
    rsx_dlss_jitter_ndc(&e[4], &e[5]);
    pm_keep(bc, ve, &t, e, st, L, count, nb);
}
/* every recording thread and the render thread idle; a presented frame ends (s_om_w has changed already) */
static void pm_frame_end(void)
{
    s_pm_rslot = s_pm_slot; s_pm_slot = (s_pm_slot + 1u) % PM_SLOTS; s_pm_used[s_pm_slot] = 0; s_pm_serial++;
    for (int i = 0; i < OM_LISTS; i++) s_pm_all[i].n[s_om_w] = 0;
}

/* ---- render thread ---- */
/* the place on the screen is worked out step by step as the game's programs do it: the depth test looks for the very same point */
static const char k_pm_hlsl[] =
    "cbuffer C : register(b0) { float4 c[4]; float4 q[4]; float4 scale; float4 offs; float4 dims; uint4 u; uint4 n; };\n"
    "ByteAddressBuffer A : register(t0); ByteAddressBuffer B : register(t1);\n"
    "float m1(float a, float b) { return (a == 0.0 || b == 0.0) ? 0.0 : a * b; }\n"
    "float4 mu(float a, float4 b) { return float4(m1(a, b.x), m1(a, b.y), m1(a, b.z), m1(a, b.w)); }\n"
    "float4 tr(float3 v, float4 a, float4 b, float4 d, float4 e) { float4 r = mu(v.y, b); r = mu(v.x, a) + r; r = mu(v.z, d) + r; return e + r; }\n"
    "struct O { float4 pos : SV_Position; float4 was : TEXCOORD0; float ok : TEXCOORD1; };\n"
    "O vs(uint i : SV_VertexID) {\n"
    "  O o; uint k = A.Load(u.x + 4 * i); int l = (int)k + (int)n.x;\n"
    "  float4 p = tr(asfloat(A.Load3(u.y + 12 * k)), c[0], c[1], c[2], c[3]);\n"
    "  o.pos = float4(p.xyz * scale.xyz + p.w * offs.xyz, p.w);\n"
    "  o.ok = l >= 0 && l < (int)n.y ? 1.0 : 0.0; o.was = float4(0, 0, 0, 1);\n"
    "  if (o.ok > 0.5) o.was = tr(asfloat(B.Load3(u.z + 12 * (uint)l)), q[0], q[1], q[2], q[3]);\n"
    "  return o;\n"
    "}\n"
    "float2 ps(O i) : SV_Target {\n"
    "  if (i.ok < 0.999 || i.was.w <= 1e-6) discard;\n"
    "  float2 a = i.was.xy / i.was.w;\n"
    "  float2 m = float2((a.x * 0.5 + 0.5) * dims.x, (0.5 - a.y * 0.5) * dims.y) - (i.pos.xy - dims.zw);\n"
    "  if (dot(m, m) > dims.x * dims.x * 0.0625) discard;\n"
    "  return m;\n"
    "}\n";
static void pm_init(void)
{
    ID3D12Device* const dv = s_d3d.device; ID3DBlob *vs = NULL, *ps = NULL, *e = NULL, *sig = NULL; HRESULT hr;
    D3D12_ROOT_PARAMETER rp[3]; memset(rp, 0, sizeof rp);
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; rp[1].ParameterType = rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; rp[2].Descriptor.ShaderRegister = 1;
    D3D12_ROOT_SIGNATURE_DESC rd; memset(&rd, 0, sizeof rd); rd.NumParameters = 3; rd.pParameters = rp;
    s_pm_ready = -1;
    hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &e);
    if (SUCCEEDED(hr)) hr = dv->lpVtbl->CreateRootSignature(dv, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig), &IID_ID3D12RootSignature, (void**)&s_pm_rs);
    if (SUCCEEDED(hr)) hr = cached_compile(k_pm_hlsl, sizeof k_pm_hlsl - 1, "people_mv", NULL, NULL, "vs", "vs_5_0", 0, 0, &vs, &e);
    if (SUCCEEDED(hr)) hr = cached_compile(k_pm_hlsl, sizeof k_pm_hlsl - 1, "people_mv", NULL, NULL, "ps", "ps_5_0", 0, 0, &ps, &e);
    if (e) { fprintf(stderr, "[PEOPLE_MV] %s%c", (const char*)e->lpVtbl->GetBufferPointer(e), 10); e->lpVtbl->Release(e); }
    if (SUCCEEDED(hr)) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd); pd.pRootSignature = s_pm_rs;
        pd.VS.pShaderBytecode = vs->lpVtbl->GetBufferPointer(vs); pd.VS.BytecodeLength = vs->lpVtbl->GetBufferSize(vs);
        pd.PS.pShaderBytecode = ps->lpVtbl->GetBufferPointer(ps); pd.PS.BytecodeLength = ps->lpVtbl->GetBufferSize(ps);
        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; pd.RasterizerState.DepthClipEnable = TRUE;
        pd.RasterizerState.DepthBias = -32;                  /* a rounding apart is still the same point */
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL; pd.SampleMask = UINT_MAX;
        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.NumRenderTargets = 1; pd.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT;
        pd.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT; pd.DepthStencilState.DepthEnable = TRUE; pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL; pd.SampleDesc.Count = 1;
        hr = dv->lpVtbl->CreateGraphicsPipelineState(dv, &pd, &IID_ID3D12PipelineState, (void**)&s_pm_pso); }
    for (u32 i = 0; i < PM_SLOTS && SUCCEEDED(hr); i++) if (!(s_pm_buf[i] = sd_buffer(PM_BYTES, 1, (void**)&s_pm_map[i])) || !s_pm_map[i]) hr = E_FAIL;
    if (vs) vs->lpVtbl->Release(vs); if (ps) ps->lpVtbl->Release(ps); if (sig) sig->lpVtbl->Release(sig);
    if (FAILED(hr)) { fprintf(stderr, "[PEOPLE_MV] off (0x%08lX)%c", (unsigned long)hr, 10); return; }
    _ReadWriteBarrier(); s_pm_ready = 1; fprintf(stderr, "[PEOPLE_MV] people get their own motion vectors%c", 10);
}
static const float* pm_point(u32 slot, const PmNote* q, u32 id) { return (const float*)(s_pm_map[slot] + q->pos + (size_t)(id - q->lo) * 12u); }
/* the motion buffer and the depth are bound; jw: size, jitter; go: the last frame counts */
static u32 pm_pass(ID3D12GraphicsCommandList* cl, const float* jw, int go)
{
    const int w = s_om_w ^ 1; const u32 slot = s_pm_rslot; u32 total = 0, drawn = 0, lost = 0;
    for (int i = 0; i < OM_LISTS; i++) total += s_pm_all[i].n[w];
    if (go && total && s_pm_np && s_pm_pserial + 1u == s_pm_serial) {
        cl->lpVtbl->SetGraphicsRootSignature(cl, s_pm_rs); cl->lpVtbl->SetPipelineState(cl, s_pm_pso); cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const u64 ga = s_pm_buf[slot]->lpVtbl->GetGPUVirtualAddress(s_pm_buf[slot]), gb = s_pm_buf[s_pm_pslot]->lpVtbl->GetGPUVirtualAddress(s_pm_buf[s_pm_pslot]);
        cl->lpVtbl->SetGraphicsRootShaderResourceView(cl, 1, ga); cl->lpVtbl->SetGraphicsRootShaderResourceView(cl, 2, gb);
        u32 at = ((u32)s_pm_used[slot] + 255u) & ~255u;
        for (int i = 0; i < OM_LISTS; i++) for (u32 j = 0; j < s_pm_all[i].n[w]; j++) {
            const PmNote* const q = &s_pm_all[i].v[w][j]; const PmNote* best = NULL; float bd = 200.0f * 200.0f; u32 bo = 0;
            for (u32 h = s_pm_head[(u32)(q->key >> 20) & (PM_HEADS - 1u)]; h; h = s_pm_prev[h - 1u].next) { const PmNote* const p = &s_pm_prev[h - 1u]; if (p->key != q->key) continue;
                const u32 a = p->mn > q->mn ? p->mn : q->mn, b = p->mx < q->mx ? p->mx : q->mx; if (a > b) continue;
                const float *x = pm_point(slot, q, a), *y = pm_point(s_pm_pslot, p, a); const float d = (x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2]);
                if (d < bd - 0.01f || (best && d < bd + 0.01f && b - a > bo)) { bd = d; bo = b - a; best = p; } }
            if (!best) { lost++; continue; }
            if (at + 256u > PM_BYTES) break;
            float* const cb = (float*)(s_pm_map[slot] + at);
            memcpy(cb, q->c, 64); memcpy(cb + 16, best->c, 64); memcpy(cb + 32, q->epi, 32); memcpy(cb + 40, jw, 16);
            { const u32 u[8] = { q->ib, q->pos, best->pos, 0, q->lo - best->lo, best->cnt, 0, 0 }; memcpy(cb + 44, u, 32); }
            const D3D12_VIEWPORT vp = { 0, 0, jw[0], jw[1], q->zmin, q->zmax > 0.0f || q->zmin > 0.0f ? q->zmax : 1.0f }; cl->lpVtbl->RSSetViewports(cl, 1, &vp);
            cl->lpVtbl->SetGraphicsRootConstantBufferView(cl, 0, ga + at); at += 256u;
            cl->lpVtbl->DrawInstanced(cl, q->n, 1, 0, 0); drawn++; }
    }
    if (total > s_pm_capp) { PmNote* const v = (PmNote*)realloc(s_pm_prev, (size_t)total * 2u * sizeof *v); if (!v) { s_pm_np = 0; return drawn; } s_pm_prev = v; s_pm_capp = total * 2u; }
    s_pm_np = 0; memset(s_pm_head, 0, sizeof s_pm_head);
    for (int i = 0; i < OM_LISTS; i++) for (u32 j = 0; j < s_pm_all[i].n[w]; j++) { PmNote* const p = &s_pm_prev[s_pm_np++]; *p = s_pm_all[i].v[w][j];
        u32* const h = &s_pm_head[(u32)(p->key >> 20) & (PM_HEADS - 1u)]; p->next = *h; *h = s_pm_np; }
    s_pm_pslot = slot; s_pm_pserial = s_pm_serial;
    { static int lg = -1; static u32 fr, sd, sl, st; static u64 sb; if (lg < 0) lg = getenv("OBJ_MV_LOG") != NULL;
      sd += drawn; sl += lost; st += total; sb += (u32)s_pm_used[slot];
      if (++fr == 600u) { if (lg) fprintf(stderr, "[PEOPLE_MV] per frame: %.1f draws, %.1f with their motion, %.1f not found, %.0f KB; not kept: program %.1f, arrays %.1f, range %.1f, room %.1f%c", st / 600.0, sd / 600.0, sl / 600.0, sb / 614400.0,
                                          s_pm_no[0] / 600.0, s_pm_no[1] / 600.0, s_pm_no[2] / 600.0, s_pm_no[3] / 600.0, 10); s_pm_no[0] = s_pm_no[1] = s_pm_no[2] = s_pm_no[3] = 0; fr = sd = sl = st = 0; sb = 0; } }
    return drawn;
}
