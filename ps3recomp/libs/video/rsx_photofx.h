/* rsx_photofx.h (part of rsx_d3d12_backend.c) -- Photo Mode's filters and frames, over the finished picture and below the overlay.
 *
 * Called like rsx_colorfix_apply: render_targets[fi] holds the picture, in D3D12_RESOURCE_STATE_RENDER_TARGET. Two passes, the filter
 * (with brightness, color, vignette and grain) and the frame, each from a copy of the picture; what is not chosen costs nothing. Every filter and frame is a
 * small program of its own (LOOK or FRAME = its number), made by a thread when Photo Mode is first opened, the chosen ones first.
 *
 * Everything is worked out in the shader, there are no pictures: own drawings after the look of the game's menus and comics. Sizes are in
 * points of a picture 720 high, as in the overlay, so they look the same in every resolution; the words on a frame are written there
 * (rsx_ui_photo.h photo_words). The choice: g_photo_look, photo_input.h. */
#pragma once
#include "../input/photo_input.h"

extern volatile int g_photo_on, g_photo_look[PHOTO_ROWS];   /* rsx_ui_photo.h */
#define PFX_N (PHOTO_FILTERS > PHOTO_FRAMES ? PHOTO_FILTERS : PHOTO_FRAMES)
static int s_pfx_state = 0;                                  /* 0 not started, 1 ready, -1 off after an error */
static ID3D12RootSignature* s_pfx_rs; static ID3D12DescriptorHeap* s_pfx_heap; static ID3D12Resource* s_pfx_tex;
static unsigned s_pfx_w, s_pfx_h;
static ID3D12PipelineState* volatile s_pfx_pso[2][PFX_N];    /* written by the thread, once each */

static const char s_pfx_vs[] =
    "float4 main(uint id : SV_VertexID) : SV_POSITION { float2 uv = float2((id << 1) & 2, id & 2); return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0); }\n";
static const char s_pfx_ps[] =
    "cbuffer c : register(b0) { float4 a, b, d; };   // a: the filter's strength, vignette, grain, -; b: -, variation, width of the picture in points (720 high), pixels per point; d: brightness, contrast, color (1 = as it is), warmth (0 = as it is)\n"
    "Texture2D<float4> tx : register(t0); SamplerState sm : register(s0);\n"
    "static const float H = 720.0;\n"
    "float lum(float3 v) { return dot(v, float3(0.2126, 0.7152, 0.0722)); }\n"
    "float h1(float2 p) { float3 q = frac(float3(p.xyx) * 0.1031); q += dot(q, q.yzx + 33.33); return frac((q.x + q.y) * q.z); }\n"
    "float vn(float2 p) {\n"
    "    float2 i = floor(p), f = frac(p); f = f * f * (3.0 - 2.0 * f);\n"
    "    return lerp(lerp(h1(i), h1(i + float2(1, 0)), f.x), lerp(h1(i + float2(0, 1)), h1(i + float2(1, 1)), f.x), f.y);\n"
    "}\n"
    "float fbm(float2 p) { float s = 0.0, w = 0.5; for (int i = 0; i < 4; i++) { s += w * vn(p); p = p * 2.03 + 17.7; w *= 0.5; } return s / 0.9375; }\n"
    "float step1(float e, float v) { return saturate((v - e) * b.w + 0.5); }          // an edge one pixel wide\n"
    "float3 tex(float2 p) { return saturate(tx.SampleLevel(sm, p / float2(b.z, H), 0).rgb); }   // p in points\n"
    "float3 grade(float3 v, float3 dark, float3 mid, float3 light) { float l = lum(v); return l < 0.5 ? lerp(dark, mid, l * 2.0) : lerp(mid, light, l * 2.0 - 1.0); }\n"
    "float curve(float v, float k) { v = saturate(v); return v < 0.5 ? 0.5 * pow(2.0 * v + 1e-5, k) : 1.0 - 0.5 * pow(2.0 - 2.0 * v + 1e-5, k); }\n"
    "float3 curve3(float3 v, float k) { return float3(curve(v.x, k), curve(v.y, k), curve(v.z, k)); }\n"
    "float3 sat(float3 v, float k) { return saturate(lerp(lum(v).xxx, v, k)); }\n"
    "float3 open3(float3 v) { return pow(abs(v) + 1e-5, 0.72); }                             // the city is dark: more light before an effect\n"
    "float dots(float2 p, float size, float ang, float v) {                            // printed dots: 1 = ink; v = how light\n"
    "    float s = sin(ang), k = cos(ang); float2 q = float2(p.x * k - p.y * s, p.x * s + p.y * k) / size, f = frac(q) - 0.5;\n"
    "    return saturate((sqrt(saturate(1.0 - v) * 0.52) - length(f)) * size * b.w + 0.5);\n"
    "}\n"
    "float ink(float2 p, float r) {                                                     // how much of an outline is here\n"
    "    float l[9]; int n = 0;\n"
    "    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) l[n++] = pow(abs(lum(tex(p + float2(x, y) * r))) + 1e-5, 0.6);\n"
    "    float gx = l[2] + 2.0 * l[5] + l[8] - l[0] - 2.0 * l[3] - l[6], gy = l[6] + 2.0 * l[7] + l[8] - l[0] - 2.0 * l[1] - l[2];\n"
    "    return sqrt(gx * gx + gy * gy);\n"
    "}\n"
    "float3 paint(float2 p, float r) {                                                  // flat areas with clean edges: the calmest of four neighbours\n"
    "    float3 best = 0.0; float calm = 1e9;\n"
    "    for (int q = 0; q < 4; q++) {\n"
    "        float2 d = float2(q & 1 ? 1.0 : -1.0, q & 2 ? 1.0 : -1.0); float3 m = 0.0, m2 = 0.0;\n"
    "        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) { float3 t = tex(p + d * float2(x, y) * r); m += t; m2 += t * t; }\n"
    "        m /= 16.0; float v = dot(abs(m2 / 16.0 - m * m), float3(1, 1, 1)); if (v < calm) { calm = v; best = m; }\n"
    "    }\n"
    "    return best;\n"
    "}\n"
    "float3 look(int f, float2 p, float3 v) {\n"
    "    float2 mid = float2(b.z, H) * 0.5; float l = lum(v), o = lum(open3(v)); float3 r = v;\n"
    "    if (f == 1) {        // Comic\n"
    "        float3 t = open3(paint(p, 0.9)); float tl = lum(t) + 1e-4, q = (floor(tl * 6.0) + smoothstep(0.35, 0.65, frac(tl * 6.0))) / 6.0;\n"
    "        r = sat(saturate(t * (q / tl)), 1.55); r = lerp(r, r * float3(0.42, 0.45, 0.62), dots(p, 4.6, 0.6, saturate(tl * 2.1 + 0.12)) * 0.75);\n"
    "        r = lerp(r, float3(0.03, 0.03, 0.05), smoothstep(0.34, 0.62, ink(p, 0.9)));\n"
    "    } else if (f == 2) { // Ink Wash\n"
    "        float t = lum(open3(paint(p, 1.1))) + (fbm(p * 0.05) - 0.5) * 0.05; float q = smoothstep(0.225, 0.25, t) * 0.34 + smoothstep(0.36, 0.385, t) * 0.33 + smoothstep(0.55, 0.58, t) * 0.33;\n"
    "        r = lerp(float3(0.05, 0.05, 0.06), float3(0.95, 0.93, 0.88), q); r = lerp(r, float3(0.03, 0.03, 0.04), smoothstep(0.30, 0.55, ink(p, 1.0)));\n"
    "        r *= 0.92 + 0.08 * vn(p * 0.9);\n"
    "    } else if (f == 3) { // Hero\n"
    "        r = grade(curve3(open3(v), 1.35), float3(0.01, 0.03, 0.09), float3(0.25, 0.46, 0.68), float3(0.93, 0.99, 1.0)); r = lerp(r, curve3(open3(v), 1.3) * float3(0.86, 1.0, 1.16), 0.42);\n"
    "    } else if (f == 4) { // Infamous\n"
    "        float t = curve(o, 1.7); r = grade(t.xxx, float3(0.02, 0.0, 0.01), float3(0.56, 0.05, 0.03), float3(1.0, 0.82, 0.68)); r = lerp(r, t.xxx, 0.16);\n"
    "    } else if (f == 5) { // Front Page\n"
    "        r = lerp(float3(0.93, 0.90, 0.82), float3(0.10, 0.09, 0.09), dots(p, 3.4, 0.785, pow(saturate(o * 1.45) + 1e-5, 0.85))) * (0.95 + 0.05 * vn(p * 1.7));\n"
    "    } else if (f == 6) { // Pirate TV\n"
    "        float2 q = p; float tear = step(0.93, h1(float2(floor(p.y / 9.0), b.y))); q.x += tear * 14.0 * (h1(float2(floor(p.y / 9.0), b.y + 3.0)) - 0.5) + sin(p.y * 0.045 + b.y) * 0.9;\n"
    "        r = open3(float3(tex(q + float2(2.6, 0)).r, tex(q).g, tex(q - float2(2.6, 0)).b)); r = sat(r, 0.72) * float3(0.92, 1.04, 1.06);\n"
    "        r *= 0.80 + 0.20 * sin(p.y * 2.0944); r += (h1(floor(p * 0.66) + b.y * 7.0) - 0.5) * 0.15 + tear * 0.07;\n"
    "    } else if (f == 7) { // Surveillance\n"
    "        float t = curve(o, 1.25); t = t * (0.82 + 0.18 * sin(p.y * 1.5708)) + (h1(floor(p * 0.75) + b.y) - 0.5) * 0.11; r = saturate(t) * float3(0.52, 1.0, 0.60) + float3(0.0, 0.025, 0.01);\n"
    "    } else if (f == 8) { // Old Photo\n"
    "        r = grade((o * 0.86 + 0.06).xxx, float3(0.13, 0.08, 0.05), float3(0.58, 0.43, 0.29), float3(0.97, 0.89, 0.72)); float s = fbm(p * 0.011 + b.y * 9.0); r *= 0.90 + 0.18 * s;\n"
    "        float2 g = float2(p.x / 7.0, p.y / 260.0); r += step(0.9965, h1(floor(g + float2(0, h1(float2(floor(g.x), 2.0 + b.y)))))) * step1(0.0, 0.5 - abs(frac(g.x) * 7.0 - 3.5)) * 0.22;\n"
    "    } else if (f == 9) { // Noir\n"
    "        r = curve(o, 1.85).xxx * float3(0.98, 0.99, 1.02);\n"
    "    } else if (f == 10) { // Ray Sphere\n"
    "        float d = length((p - mid) / H); float2 q = normalize(p - mid + 1e-3) * d * d * 9.0; float3 t = open3(float3(tex(p + q).r, v.g, tex(p - q).b));\n"
    "        r = grade(curve3(t, 1.3), float3(0.05, 0.01, 0.13), float3(0.46, 0.30, 0.78), float3(1.0, 0.95, 0.82)); r = lerp(r, t, 0.30); r += float3(0.45, 0.35, 0.85) * saturate(0.55 - d) * 0.22;\n"
    "    } else if (f == 11) { // The Warren\n"
    "        r = curve3(open3(v), 1.15); r = sat(r, 0.38) * float3(1.0, 0.98, 0.64) + float3(0.035, 0.035, 0.0);\n"
    "    } else if (f == 12) { // Neon District\n"
    "        r = sat(open3(v), 1.5); r = lerp(r, grade(r, float3(0.13, 0.0, 0.24), float3(0.62, 0.12, 0.62), float3(0.55, 1.0, 1.0)), 0.55); r = curve3(r, 1.25);\n"
    "    } else if (f == 13) { // Historic District\n"
    "        r = curve3(open3(v), 1.12); r = r * float3(1.17, 0.99, 0.76) + float3(0.055, 0.02, 0.0) * (1.0 - r); r += float3(0.30, 0.15, 0.03) * saturate(1.0 - p.y / H * 1.3) * 0.32;\n"
    "    } else if (f == 14 || f == 15) { // Only Blue, Only Red\n"
    "        float3 t = open3(v); float want = f == 14 ? min(t.b, t.g + 0.25) - t.r : t.r - max(t.g, t.b); float s = smoothstep(0.045, 0.15, want);\n"
    "        r = lerp(curve(lum(t), 1.4).xxx, sat(t, 1.7), s);\n"
    "    } else if (f == 16) { // Stencil\n"
    "        float t = lum(open3(paint(p, 1.3))) + (vn(p * 1.3) - 0.5) * 0.05; r = float3(0.055, 0.05, 0.05);\n"
    "        r = lerp(r, float3(0.72, 0.12, 0.07), smoothstep(0.258, 0.282, t)); r = lerp(r, float3(0.95, 0.62, 0.12), smoothstep(0.458, 0.482, t)); r = lerp(r, float3(0.95, 0.91, 0.80), smoothstep(0.668, 0.692, t));\n"
    "    } else if (f == 17) { // Bleached\n"
    "        float3 t = curve3(open3(v), 1.3); float k = lum(t); r = k < 0.5 ? 2.0 * t * k : 1.0 - 2.0 * (1.0 - t) * (1.0 - k); r = lerp(sat(t, 0.45), r, 0.62);\n"
    "    }\n"
    "    return saturate(r);\n"
    "}\n"
    "// where p is beside the edges: x = along the nearest one, y = how far from it\n"
    "float2 side(float2 p) { float2 q = min(p, float2(b.z, H) - p); return q.x < q.y ? float2(p.y + (p.x < b.z * 0.5 ? 2000.0 : 5000.0), q.x) : float2(p.x + (p.y < H * 0.5 ? 0.0 : 9000.0), q.y); }\n"
    "float box(float2 p, float2 m, float2 s, float r) { float2 d = abs(p - m) - s + r; return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - r; }\n"
    "void over(inout float3 v, float3 col, float k) { v = lerp(v, col, saturate(k)); }\n"
    "float bolt(float along, float off, float seed, float amp) {                        // one arc along an edge\n"
    "    float y = (fbm(float2(along * 0.011, seed * 7.3)) - 0.5) * amp + (fbm(float2(along * 0.06, seed * 3.1 + 9.0)) - 0.5) * amp * 0.42;\n"
    "    return abs(off - y);\n"
    "}\n"
    "float arcs(float2 p, float seed) {\n"
    "    float g = 0.0; float2 W = float2(b.z, H);\n"
    "    for (int e = 0; e < 4; e++) {\n"
    "        float s = e == 0 ? p.y : e == 1 ? W.y - p.y : e == 2 ? p.x : W.x - p.x, t = (e < 2 ? p.x : p.y) + e * 3100.0;\n"
    "        if (s > 110.0) continue;\n"
    "        for (int n = 0; n < 3; n++) { float d = bolt(t, s - 15.0 - n * 8.0, seed + n * 2.7, 34.0 + n * 32.0); float k = 0.55 + 0.45 * vn(float2(t * 0.02, seed + n)); g += k * (0.9 / (0.55 + d * d * 0.55) + 2.2 / (7.0 + d * d * 0.22)) * saturate((110.0 - s) / 40.0); }\n"
    "    }\n"
    "    return g;\n"
    "}\n"
    "float blots(float2 p, float seed, float cell, float reach, float big, out float rim) {   // stains with a frayed edge, as in the game's menus. 1 = ink\n"
    "    float k = 0.0; rim = 0.0; float2 g = floor(p / cell);\n"
    "    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {\n"
    "        float2 i = g + float2(x, y), m = (i + 0.15 + 0.7 * float2(h1(i + seed), h1(i + seed + 41.0))) * cell; float s = min(m.y, H - m.y), near = pow(saturate(1.0 - s / reach) + 1e-5, 0.6);\n"
    "        float r = cell * big * (0.12 + 0.88 * h1(i + seed + 7.0)) * near; if (h1(i + seed + 90.0) > 0.25 + 0.6 * near || r < 1.3) continue;\n"
    "        float2 d = p - m; float an = atan2(d.y, d.x), l = length(d) + (vn(p * 0.25) - 0.5) * r * 0.10, w = r * (1.13 + 0.07 * sin(an * 15.0 + i.x * 3.0) + 0.05 * sin(an * 26.0 + i.y));\n"
    "        k = max(k, smoothstep(r * 0.86, r * 0.70, l)); rim = max(rim, step1(l, w) * 0.42); rim = max(rim, step1(l, w) * step1(w - 1.4, l) * 0.8);\n"
    "    }\n"
    "    return k;\n"
    "}\n"
    "float3 frame(int f, float2 p, float3 v) {\n"
    "    float W = b.z, sd = b.y; float2 e = side(p), q = p; float d = e.y;\n"
    "    if (f == 1) {        // Comic Panel\n"
    "        float w = (vn(float2(e.x * 0.03, sd)) - 0.5) * 5.0; over(v, float3(0.02, 0.02, 0.025), step1(d, 29.0 + w)); over(v, float3(0.965, 0.955, 0.93) * (0.97 + 0.03 * vn(p * 1.5)), step1(d, 24.0 + w * 0.35));\n"
    "    } else if (f == 2) { // Comic Page\n"
    "        float s1 = (q.x - W * (0.345 + 0.03 * sin(sd * 2.1))) + (q.y - 360.0) * 0.17, s2 = (q.x - W * (0.675 + 0.03 * sin(sd * 1.3))) - (q.y - 360.0) * 0.13, g = min(min(abs(s1), abs(s2)) * 0.985, d - 15.0);\n"
    "        if (s2 > 0.0) g = min(g, abs(q.y - 375.0 - (q.x - W * 0.84) * 0.08 - 40.0 * sin(sd * 1.7)));\n"
    "        g += (vn(p * 0.05 + sd) - 0.5) * 1.8; over(v, float3(0.02, 0.02, 0.025), step1(g, 11.0)); over(v, float3(0.965, 0.955, 0.93), step1(g, 7.0));\n"
    "    } else if (f == 3) { // Brush\n"
    "        float n = fbm(float2(e.x * 0.006, d * 0.16 + sd * 5.0)) * 0.7 + fbm(float2(e.x * 0.05, d * 0.05 + sd)) * 0.3, k = 74.0 * (n - 0.16) + 9.0; over(v, float3(0.025, 0.025, 0.03), smoothstep(k + 1.8, k - 1.8, d)); \n"
    "        over(v, float3(0.025, 0.025, 0.03), step(0.63, vn(float2(e.x * 0.012, d * 0.9 + sd))) * smoothstep(72.0, 30.0, d) * 0.85);\n"
    "    } else if (f == 4) { // Ink Stains\n"
    "        float y = min(p.y, H - p.y), r1, r2, r3; float2 m = float2(p.x, y); float w = (vn(float2(p.x * 0.05, sd + (p.y > 360.0 ? 9.0 : 0.0))) - 0.5) * 3.0;\n"
    "        float k1 = blots(p, sd * 13.0, 128.0, 118.0, 0.60, r1), k2 = blots(p + 31.0, sd * 29.0 + 5.0, 44.0, 150.0, 0.44, r2), k3 = blots(p + 11.0, sd * 7.0 + 3.0, 19.0, 175.0, 0.28, r3), dark = max(max(k1, k2), k3), rim = max(max(r1, r2), r3);\n"
    "        over(v, float3(0.34, 0.34, 0.33), rim); over(v, float3(0.035, 0.035, 0.04) + 0.16 * smoothstep(0.55, 0.85, vn(p * 0.8)) * float3(1, 1, 1), dark);\n"
    "        over(v, float3(0.9, 0.9, 0.88), step1(m.y, 53.0 + w) * 0.9); over(v, float3(0.02, 0.02, 0.02), step1(m.y, 50.5 + w * 1.5)); over(v, float3(0.02, 0.02, 0.02), step1(abs(m.y - 57.0), 0.6) * 0.7);\n"
    "    } else if (f == 5 || f == 6 || f == 7) { // Blue Lightning, Red Lightning, Two Karmas\n"
    "        float g = arcs(p, sd), t = f == 5 ? 0.0 : f == 6 ? 1.0 : smoothstep(W * 0.47, W * 0.53, p.x); float3 hue = lerp(float3(0.22, 0.58, 1.0), float3(1.0, 0.13, 0.05), t);\n"
    "        v *= 1.0 - 0.72 * smoothstep(95.0, 0.0, d); v = 1.0 - (1.0 - v) * exp(-g * hue * 1.15) ; v = saturate(v + saturate(g - 1.0) * 0.5);\n"
    "    } else if (f == 8) { // Torn Paper\n"
    "        float k = 30.0 + 26.0 * (fbm(float2(e.x * 0.012, sd)) - 0.5) + 9.0 * (fbm(float2(e.x * 0.11, sd + 4.0)) - 0.5), w = k - 4.5 - 5.0 * vn(float2(e.x * 0.09, sd + 8.0));\n"
    "        v *= 1.0 - 0.55 * smoothstep(k + 15.0, k - 2.0, d); over(v, float3(0.99, 0.98, 0.95), step1(d, k)); over(v, float3(0.80, 0.75, 0.64) * (0.86 + 0.22 * fbm(p * 0.045)) * (0.95 + 0.07 * vn(p * 1.3)), step1(d, w));\n"
    "    } else if (f == 9) { // Instant Photo\n"
    "        float2 s = float2(W - 76.0, 566.0) * 0.5, m = float2(W * 0.5, 34.0 + s.y); float k = box(p, m, s, 3.0); float3 pap = float3(0.945, 0.935, 0.905) * (0.975 + 0.03 * fbm(p * 0.35)) * (1.0 - 0.05 * p.y / H);\n"
    "        v *= 1.0 - 0.45 * smoothstep(-16.0, 0.0, k) * step(p.y, m.y + s.y); over(v, pap * (1.0 - 0.14 * smoothstep(3.0, 0.0, k)), step1(0.0, k));\n"
    "    } else if (f == 10) { // Film Strip\n"
    "        float y = min(p.y, H - p.y); float2 c = float2((frac((p.x - W * 0.5) / 44.0 + 0.5) - 0.5) * 44.0, y - 25.0); over(v, float3(0.035, 0.03, 0.028), step1(y, 62.0));\n"
    "        over(v, float3(0.93, 0.91, 0.86), step1(box(c, float2(0, 0), float2(12.0, 9.0), 4.0), 0.0)); over(v, float3(0.035, 0.03, 0.028), step1(min(p.x, W - p.x), 11.0) * step1(62.0, y));\n"
    "    } else if (f == 11) { // Front Page\n"
    "        float2 s = float2(W - 96.0, 506.0) * 0.5, m = float2(W * 0.5, 126.0 + s.y); float k = box(p, m, s, 0.0); float3 pap = float3(0.90, 0.87, 0.79) * (0.93 + 0.10 * fbm(p * 0.03 + sd)) * (0.97 + 0.04 * vn(p * 1.4));\n"
    "        over(v, pap, step1(0.0, k)); over(v, float3(0.08, 0.08, 0.08), step1(abs(k - 1.0), 1.0)); float in_ = step1(48.0, p.x) * step1(p.x, W - 48.0);\n"
    "        over(v, float3(0.08, 0.08, 0.08), in_ * (step1(abs(p.y - 12.0), 1.6) + step1(abs(p.y - 61.0), 0.6) + step1(abs(p.y - 79.0), 0.6)));\n"
    "        float2 cl = float2(frac((p.x - 48.0) / ((W - 96.0) / 5.0)), p.y); float cw = h1(float2(floor((p.x - 48.0) / ((W - 96.0) / 5.0)), floor(p.y / 8.0))) ;\n"
    "        over(v, float3(0.34, 0.33, 0.31), in_ * step1(644.0, p.y) * step1(p.y, 708.0) * step1(frac(p.y / 8.0) * 8.0, 3.4) * step(0.02, cl.x) * step(cl.x, 0.86 + 0.1 * cw) * step(0.22, vn(float2(p.x * 0.42, floor(p.y / 8.0) * 9.0))));\n"
    "    } else if (f == 12) { // Viewfinder\n"
    "        float2 c = float2(min(p.x, W - p.x), min(p.y, H - p.y)) - 34.0, m = abs(p - float2(W, H) * 0.5), th = abs(m - float2(W, H) / 6.0); float k = max(step1(abs(c.x), 1.2) * step1(0.0, c.y + 1.2) * step1(c.y, 46.0), step1(abs(c.y), 1.2) * step1(0.0, c.x + 1.2) * step1(c.x, 46.0));\n"
    "        k = max(k, 0.28 * max(step1(th.x, 0.45), step1(th.y, 0.45)) * step1(0.0, min(c.x, c.y)));\n"
    "        float2 af = m - float2(46.0, 30.0); k = max(k, step1(abs(max(af.x, af.y)), 1.0) * step1(14.0, af.x + 46.0 - 20.0 + (af.y + 30.0 - 10.0) * 0.0 + 0.0) * step1(16.0, af.y + 30.0)); k = max(k, max(step1(m.x, 7.0) * step1(m.y, 0.6), step1(m.y, 7.0) * step1(m.x, 0.6)));\n"
    "        float2 bt = p - float2(W - 86.0, 58.0); k = max(k, step1(abs(box(bt, float2(0, 0), float2(17.0, 8.0), 1.0)), 0.8)); k = max(k, step1(box(bt, float2(19.5, 0), float2(1.8, 3.6), 0.0), 0.0)); k = max(k, step1(box(bt, float2(-4.0, 0), float2(10.0, 5.0), 0.0), 0.0));\n"
    "        v *= 1.0 - 0.35 * smoothstep(60.0, 0.0, d); over(v, float3(0.96, 0.97, 0.95), k * 0.92);\n"
    "    } else if (f == 13) { // Old TV\n"
    "        float2 m = float2(W, H) * 0.5, n = (p - m) / m; float2 c = n * (1.0 + 0.035 * (n.yx * n.yx)); float k = box(c * m, float2(0, 0), m - 26.0, 64.0);\n"
    "        v *= 1.0 - 0.60 * smoothstep(-130.0, 0.0, k); v += 0.07 * smoothstep(0.75, 0.0, length(c - float2(-0.55, -0.62))); over(v, float3(0.018, 0.018, 0.02), smoothstep(-2.5, 1.0, k)); over(v, float3(0.10, 0.10, 0.105), smoothstep(7.0, 0.0, abs(k - 9.0)) * 0.7);\n"
    "    } else if (f == 14) { // Wanted\n"
    "        float k = d + 9.0 * (fbm(float2(e.x * 0.03, sd)) - 0.5), bd = fbm(p * 0.02 + sd * 3.0); float2 s = float2(W - 150.0, 486.0) * 0.5, m = float2(W * 0.5, 130.0 + s.y); float bx = box(p, m, s, 0.0);\n"
    "        float3 pap = float3(0.83, 0.71, 0.50) * (0.72 + 0.42 * bd) * (0.96 + 0.05 * vn(p * 1.1)) * (1.0 - 0.55 * smoothstep(34.0, 0.0, k)); v = lerp(v, lum(v) * float3(1.04, 0.90, 0.68), 0.55);\n"
    "        over(v, pap, step1(0.0, bx)); over(v, float3(0.14, 0.09, 0.06), step1(abs(bx - 2.0), 1.8)); over(v, float3(0.14, 0.09, 0.06), step1(abs(bx - 7.5), 0.6)); over(v, float3(0.03, 0.025, 0.02), step1(k, 7.0));\n"
    "    } else if (f == 15) { // Quarantine\n"
    "        for (int i = 0; i < 2; i++) { float2 t = float2(p.x, i ? H - p.y : p.y); float s = t.y - 37.0 - (t.x - W * 0.5) * (i ? -0.014 : 0.018), ss = frac((t.x + t.y * (i ? -0.9 : 0.9)) / 58.0); v *= 1.0 - 0.45 * smoothstep(32.0, 21.0, abs(s - 3.0));\n"
    "            float3 tp = lerp(float3(0.97, 0.74, 0.07), float3(0.05, 0.05, 0.05), step1(abs(ss - 0.5) * 58.0, 14.5)); tp *= 0.90 + 0.14 * fbm(float2(t.x * 0.02, s * 0.06 + sd)) - 0.12 * smoothstep(17.0, 21.0, abs(s)); over(v, tp, step1(abs(s), 21.0)); }\n"
    "    } else if (f == 16) { // Burnt\n"
    "        float k = 46.0 * fbm(p * 0.017 + sd * 11.0) + 15.0 * fbm(p * 0.07 + sd) - 6.0; float u = d - k; v *= 1.0 - 0.75 * smoothstep(46.0, 3.0, u); v += float3(1.0, 0.36, 0.05) * smoothstep(5.0, 0.0, abs(u - 1.5)) * (0.45 + 0.8 * vn(p * 0.10)); over(v, float3(0.03, 0.02, 0.018) * (0.5 + vn(p * 0.5)), smoothstep(1.0, -1.5, u));\n"
    "    } else if (f == 17) { // Taped Print\n"
    "        float2 s = float2(W - 84.0, H - 84.0) * 0.5, m = float2(W, H) * 0.5; float k = box(p, m, s, 0.0), o = box(p, m, s + 19.0, 0.0); float3 wall = float3(0.19, 0.185, 0.18) * (0.72 + 0.55 * fbm(p * 0.03 + sd));\n"
    "        over(v, float3(0.94, 0.93, 0.90), step1(0.0, k)); over(v, wall * (1.0 - 0.6 * smoothstep(13.0, 0.0, o)), step1(0.0, o));\n"
    "        float2 t = float2(min(p.x, W - p.x), min(p.y, H - p.y)) - 34.0, r = float2(t.x + t.y, t.y - t.x) * 0.7071; float2 bxr = float2(r.y, r.x); float id = (p.x < W * 0.5 ? 0.0 : 1.0) + (p.y < 360.0 ? 0.0 : 2.0), jag = (vn(float2(bxr.y * 0.9, id)) - 0.5) * 3.0;\n"
    "        over(v, float3(0.80, 0.77, 0.62) * (0.90 + 0.14 * vn(float2(bxr.x * 0.1, bxr.y * 0.9 + id))), step1(abs(bxr.y), 13.0) * step1(abs(bxr.x) + jag, 46.0) * 0.86);\n"
    "    } else if (f == 18) { // Cinema\n"
    "        over(v, float3(0, 0, 0), step1(min(p.y, H - p.y), max(0.0, (H - W / 2.39) * 0.5)));\n"
    "    } else if (f == 19) { // Mission Report: black with red light at both ends\n"
    "        float y = min(p.y, H - p.y), rim; float n = fbm(p * 0.02 + sd); over(v, float3(0.02, 0.018, 0.016), smoothstep(150.0, 40.0, y + 40.0 * (n - 0.5)) * 0.95 + smoothstep(46.0, 0.0, min(p.x, W - p.x) + 30.0 * (n - 0.5)) * 0.9);\n"
    "        v += float3(0.78, 0.06, 0.025) * smoothstep(118.0, 66.0, y + 10.0 * (n - 0.5)) * step1(62.0, y) * (0.75 + 0.4 * vn(p * 0.35)); float r2, k = blots(p, sd * 17.0, 46.0, 120.0, 0.50, rim), k2 = blots(p + 9.0, sd * 5.0, 20.0, 125.0, 0.4, r2); k = max(max(k, k2), max(rim, r2) * 0.9) * step1(y, 92.0); over(v, float3(0.02, 0.018, 0.016), max(step1(y, 62.0), k));\n"
    "        over(v, float3(0.17, 0.165, 0.155), max(rim * 0.5, 0.0) * step1(y, 60.0) * vn(p * 0.8));\n"
    "    }\n"
    "    return saturate(v);\n"
    "}\n"
    "// LOOK or FRAME is the number of one filter or frame, so that each is a small program of its own\n"
    "float4 main(float4 pos : SV_POSITION) : SV_TARGET {\n"
    "    float2 p = pos.xy / b.w; float3 v = saturate(tx.Load(int3(int2(pos.xy), 0)).rgb);\n"
    "#ifdef FRAME\n"
    "    v = frame(FRAME, p, v);\n"
    "#else\n"
    "    if (LOOK > 0) v = lerp(v, look(LOOK, p, v), a.x);\n"
    "    v *= d.x; v = max((v - 0.35) * d.y + 0.35, 0.0); v = max(lerp(lum(v).xxx, v, d.z), 0.0); v *= 1.0 + d.w * float3(0.22, 0.03, -0.24);\n"
    "    float2 n = (p - float2(b.z, H) * 0.5) / (float2(b.z, H) * 0.5); v *= 1.0 - a.y * smoothstep(0.35, 1.45, length(n * float2(0.95, 0.9)));\n"
    "    if (a.z > 0.0) { float g = h1(floor(p * 1.25) + b.y * 31.0) + h1(floor(p * 1.25) + 57.0) - 1.0; v += g * a.z * 0.30 * (1.0 - 0.6 * lum(v)); }\n"
    "#endif\n"
    "    return float4(saturate(v + (h1(pos.xy) - 0.5) / 255.0), 1.0);\n"
    "}\n";

static void pfx_off(const char* what, HRESULT hr)
{
    fprintf(stderr, "[photofx] %s failed (0x%08lX), no filters and frames%c", what, (unsigned long)hr, 10);
    s_pfx_state = -1;
}
static ID3D12PipelineState* pfx_make(ID3D12Device* dev, ID3DBlob* vb, int kind, int i)
{
    char num[8]; snprintf(num, sizeof num, "%d", i);
    const D3D_SHADER_MACRO defs[2] = { { kind ? "FRAME" : "LOOK", num }, { NULL, NULL } };
    ID3DBlob *pb = NULL, *err = NULL; ID3D12PipelineState* pso = NULL;
    HRESULT hr = D3DCompile(s_pfx_ps, sizeof s_pfx_ps - 1, "photofx_ps", defs, NULL, "main", "ps_5_0", 0, 0, &pb, &err);
    if (SUCCEEDED(hr)) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
        pd.pRootSignature = s_pfx_rs;
        pd.VS.pShaderBytecode = vb->lpVtbl->GetBufferPointer(vb); pd.VS.BytecodeLength = vb->lpVtbl->GetBufferSize(vb);
        pd.PS.pShaderBytecode = pb->lpVtbl->GetBufferPointer(pb); pd.PS.BytecodeLength = pb->lpVtbl->GetBufferSize(pb);
        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pd.BlendState.RenderTarget[0].LogicOp = D3D12_LOGIC_OP_NOOP; pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pd.SampleMask = UINT_MAX; pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.NumRenderTargets = 1; pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; pd.SampleDesc.Count = 1;
        hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void**)&pso);
        pb->lpVtbl->Release(pb);
    }
    if (FAILED(hr)) { pso = NULL; fprintf(stderr, "[photofx] %s %d failed (0x%08lX) %.300s%c", defs[0].Name, i, (unsigned long)hr, err ? (const char*)err->lpVtbl->GetBufferPointer(err) : "", 10); }
    if (err) err->lpVtbl->Release(err);
    return pso;
}
static DWORD WINAPI pfx_thread(LPVOID a)
{
    ID3D12Device* dev = (ID3D12Device*)a; ID3DBlob *vb = NULL, *err = NULL; static char tried[2][PFX_N]; int n = 0;
    const HRESULT hr = D3DCompile(s_pfx_vs, sizeof s_pfx_vs - 1, "photofx_vs", NULL, NULL, "main", "vs_5_0", 0, 0, &vb, &err);
    if (err) err->lpVtbl->Release(err);
    if (FAILED(hr)) { fprintf(stderr, "[photofx] vertex shader failed (0x%08lX)%c", (unsigned long)hr, 10); return 0; }
    for (;;) {
        int kind = -1, i = 0;
        const int look = g_photo_look[PHOTO_R_FILTER], frame = g_photo_look[PHOTO_R_FRAME];
        if (!tried[0][look]) { kind = 0; i = look; } else if (!tried[1][frame]) { kind = 1; i = frame; }
        for (int k = 0; kind < 0 && k < 2; k++) for (int j = 0; j < (k ? PHOTO_FRAMES : PHOTO_FILTERS); j++) if (!tried[k][j]) { kind = k; i = j; break; }
        if (kind < 0) break;
        tried[kind][i] = 1;
        if (kind && !i) continue;   /* no frame */
        ID3D12PipelineState* p = pfx_make(dev, vb, kind, i);
        if (p) { n++; MemoryBarrier(); s_pfx_pso[kind][i] = p; }
    }
    vb->lpVtbl->Release(vb);
    fprintf(stderr, "[photofx] %d filters and frames ready%c", n, 10);
    return 0;
}
static int pfx_init(ID3D12Device* dev)
{
    if (s_pfx_state) return s_pfx_state > 0;
    HRESULT hr;
    D3D12_DESCRIPTOR_RANGE rg = {0};
    rg.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg.NumDescriptors = 1; rg.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp);
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 12; rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable.NumDescriptorRanges = 1; rp[1].DescriptorTable.pDescriptorRanges = &rg;
    rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sd = {0};
    sd.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sd.MaxLOD = D3D12_FLOAT32_MAX; sd.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd = {0};
    rd.NumParameters = 2; rd.pParameters = rp; rd.NumStaticSamplers = 1; rd.pStaticSamplers = &sd;
    ID3DBlob *sig = NULL, *err = NULL;
    hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (err) err->lpVtbl->Release(err);
    if (FAILED(hr)) { pfx_off("root signature serialize", hr); return 0; }
    hr = dev->lpVtbl->CreateRootSignature(dev, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig), &IID_ID3D12RootSignature, (void**)&s_pfx_rs);
    sig->lpVtbl->Release(sig);
    if (FAILED(hr)) { pfx_off("root signature", hr); return 0; }
    D3D12_DESCRIPTOR_HEAP_DESC hd = {0};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 1; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = dev->lpVtbl->CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_pfx_heap);
    if (FAILED(hr)) { pfx_off("descriptor heap", hr); return 0; }
    s_pfx_state = 1;
    HANDLE t = CreateThread(NULL, 0, pfx_thread, dev, 0, NULL);
    if (!t) { pfx_off("thread", E_FAIL); return 0; }
    SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(t);
    return 1;
}
static int pfx_copy_tex(ID3D12Device* dev, unsigned w, unsigned h)
{
    if (s_pfx_tex && s_pfx_w == w && s_pfx_h == h) return 1;
    if (s_pfx_tex) { rsx_late_wait(); s_pfx_tex->lpVtbl->Release(s_pfx_tex); s_pfx_tex = NULL; }   /* the last frame may still use it */
    D3D12_HEAP_PROPERTIES hp = {0}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td = {0};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width = w; td.Height = h; td.DepthOrArraySize = 1; td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    const HRESULT hr = dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, NULL, &IID_ID3D12Resource, (void**)&s_pfx_tex);
    if (FAILED(hr)) { s_pfx_tex = NULL; pfx_off("copy texture", hr); return 0; }
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {0};
    sv.Format = td.Format; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE ch; RSX_D3D12_CPU_HEAP_START(s_pfx_heap)(s_pfx_heap, &ch);
    dev->lpVtbl->CreateShaderResourceView(dev, s_pfx_tex, &sv, ch);
    s_pfx_w = w; s_pfx_h = h;
    return 1;
}
static void pfx_pass(ID3D12GraphicsCommandList* cl, ID3D12Resource* rt, D3D12_CPU_DESCRIPTOR_HANDLE rtv, ID3D12PipelineState* pso, const float c[12])
{
    D3D12_RESOURCE_BARRIER b[2]; memset(b, 0, sizeof b);
    for (int i = 0; i < 2; i++) { b[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b[i].Transition.pResource = i ? s_pfx_tex : rt; b[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES; }
    b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;         b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    b[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE; b[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    cl->lpVtbl->ResourceBarrier(cl, 2, b);
    cl->lpVtbl->CopyResource(cl, s_pfx_tex, rt);
    for (int i = 0; i < 2; i++) { const D3D12_RESOURCE_STATES s = b[i].Transition.StateBefore; b[i].Transition.StateBefore = b[i].Transition.StateAfter; b[i].Transition.StateAfter = s; }
    cl->lpVtbl->ResourceBarrier(cl, 2, b);
    const D3D12_VIEWPORT vp = { 0, 0, (float)s_pfx_w, (float)s_pfx_h, 0, 1 }; const D3D12_RECT sc = { 0, 0, (LONG)s_pfx_w, (LONG)s_pfx_h };
    cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
    cl->lpVtbl->RSSetViewports(cl, 1, &vp); cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
    cl->lpVtbl->SetGraphicsRootSignature(cl, s_pfx_rs); cl->lpVtbl->SetDescriptorHeaps(cl, 1, &s_pfx_heap);
    cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 12, c, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE gh; RSX_D3D12_GPU_HEAP_START(s_pfx_heap)(s_pfx_heap, &gh);
    cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, gh);
    cl->lpVtbl->SetPipelineState(cl, pso); cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
}
static void rsx_photofx_apply(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, ID3D12Resource* rt, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned w, unsigned h)
{
    if (!g_photo_on || s_pfx_state < 0 || !w || !h || !pfx_init(dev)) return;
    int v[PHOTO_ROWS]; for (int i = 0; i < PHOTO_ROWS; i++) v[i] = g_photo_look[i];
    ID3D12PipelineState* const look = v[PHOTO_R_FILTER] || v[PHOTO_R_VIGNETTE] || v[PHOTO_R_GRAIN] || v[PHOTO_R_BRIGHT] != 100 || v[PHOTO_R_CONTRAST] != 100 || v[PHOTO_R_COLOR] != 100 || v[PHOTO_R_WARMTH] != 50 ? s_pfx_pso[0][v[PHOTO_R_FILTER]] : NULL;
    ID3D12PipelineState* const frame = v[PHOTO_R_FRAME] ? s_pfx_pso[1][v[PHOTO_R_FRAME]] : NULL;
    if ((!look && !frame) || !pfx_copy_tex(dev, w, h)) return;
    const float k = h / 720.0f, c[12] = { v[PHOTO_R_STRENGTH] * 0.01f, v[PHOTO_R_VIGNETTE] * 0.01f, v[PHOTO_R_GRAIN] * 0.01f, 0, 0, (float)v[PHOTO_R_SHAPE], w / k, k,
        v[PHOTO_R_BRIGHT] * 0.01f, v[PHOTO_R_CONTRAST] * 0.01f, v[PHOTO_R_COLOR] * 0.01f, (v[PHOTO_R_WARMTH] - 50) * 0.02f };
    if (look) pfx_pass(cl, rt, rtv, look, c);
    if (frame) pfx_pass(cl, rt, rtv, frame, c);
}
