/* SHC_SLIM=1 (default off): the same shader, compiled from shorter source.
 *
 * Every decompiled program declares and clears all guest registers (r[48] + h[48] in a fragment program, r[32] + o[16]
 * in a vertex program) and uses a handful. FXC unrolls the clears, tracks each array element and throws nearly all of it
 * away again. This turns the arrays into one variable per register that the program names. The bytecode is the same,
 * byte for byte; SHC_SLIM_CHECK=1 compiles both and compares. Measured: fragment programs 12-20 ms -> 3-10 ms, vertex
 * programs 24-50 -> 18-43 ms.
 *
 * SHC_SLIM=2 also shortens the rest of a vertex program (hlsl_lean): 42 -> 21 ms and 19 -> 8 ms. Same calculation in the same
 * order, but not the same bytes: operands of "== 0" change places and some multiplications are grouped differently.
 *
 * Returns a malloc'd text, or NULL when the source does not look exactly as expected (then the original is compiled). */
#ifndef RSX_SHADER_SLIM_H
#define RSX_SHADER_SLIM_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int shs_ident(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
/* is s[i] the start of "<name>[" for one of the register arrays? */
static int shs_at(const char* s, size_t i, const char* names)
{
    return s[i] && strchr(names, s[i]) && s[i + 1] == '[' && (i == 0 || (!shs_ident(s[i - 1]) && s[i - 1] != '.'));
}
static char* hlsl_slim(const char* src)
{
    static const char vs_v[] = "    float4 v[16];\n";
    static const char vs_d[] = "    float4 r[32]; float4 o[16];\n"
                               "    [unroll] for (int _i=0;_i<32;_i++) r[_i]=(float4)0;\n"
                               "    [unroll] for (int _j=0;_j<16;_j++) o[_j]=float4(0,0,0,1);\n";
    static const char ps_d[] = "    float4 r[48]; float4 h[48];\n"
                               "    [unroll] for (int _i = 0; _i < 48; _i++) { r[_i] = (float4)0; h[_i] = (float4)0; }\n";
    const char* d = strstr(src, vs_d); const char* v = NULL; const char* names; size_t dl;
    if (d) { names = "rov"; dl = sizeof vs_d - 1; v = strstr(src, vs_v); if (!v || v > d) return NULL; }
    else { d = strstr(src, ps_d); names = "rh"; dl = sizeof ps_d - 1; if (!d) return NULL; }
    const size_t n = strlen(src), at_d = (size_t)(d - src), at_v = v ? (size_t)(v - src) : (size_t)-1;
    unsigned char used[128][64]; memset(used, 0, sizeof used);
    size_t refs = 0;
    for (size_t i = 0; i < n; i++) {
        if (i == at_d) { i += dl - 1; continue; }
        if (i == at_v) { i += sizeof vs_v - 2; continue; }
        if (!shs_at(src, i, names)) continue;
        size_t k = i + 2; unsigned x = 0;
        while (src[k] >= '0' && src[k] <= '9' && x < 64) x = x * 10 + (unsigned)(src[k++] - '0');
        if (k == i + 2 || src[k] != ']' || x >= 48) return NULL;   /* indexed by a register: needs the array */
        used[(unsigned char)src[i]][x] = 1; refs++;
    }
    char* out = (char*)malloc(n + refs * 2 + 3 * 64 * 48 + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < n; ) {
        if (i == at_d) {
            for (const char* c = names; *c; c++) if (*c != 'v') for (int x = 0; x < 64; x++) if (used[(unsigned char)*c][x])
                o += (size_t)sprintf(out + o, "    float4 %c_%d = %s;\n", *c, x, *c == 'o' ? "float4(0,0,0,1)" : "(float4)0");
            i += dl; continue;
        }
        if (i == at_v) {
            for (int x = 0; x < 64; x++) if (used['v'][x]) o += (size_t)sprintf(out + o, "    float4 v_%d;\n", x);
            i += sizeof vs_v - 1; continue;
        }
        if (shs_at(src, i, names)) {
            out[o++] = src[i]; out[o++] = '_'; i += 2;
            while (src[i] != ']') out[o++] = src[i++];
            i++; continue;
        }
        out[o++] = src[i++];
    }
    out[o] = 0;
    return out;
}
/* Vertex programs, after hlsl_slim. Takes ownership of s; returns it unchanged when something is not as expected.
 *  - "float4 vp_c[512]" costs FXC about 9 ms, however many constants are read. Name only the ones that are read, at the same
 *    place in the buffer. Not possible when a program indexes the constants with a register.
 *  - vp_mul (0 * anything = 0) as one vector operation instead of four calls. */
static char* hlsl_lean(char* s)
{
    static const char mul_a[] = "float vp_mul1(float a, float b) { return (a == 0.0 || b == 0.0) ? 0.0 : a * b; }\n"
                                "float4 vp_mul(float4 a, float4 b) { return float4(vp_mul1(a.x, b.x), vp_mul1(a.y, b.y),"
                                " vp_mul1(a.z, b.z), vp_mul1(a.w, b.w)); }\n";
    static const char mul_b[] = "float4 vp_mul(float4 a, float4 b) { return (a == 0.0 || b == 0.0) ? (float4)0.0 : a * b; }\n";
    static const char cb_a[] = "    float4 vp_c[512];\n    float4 vp_posscale;\n    float4 vp_posoffset;\n";
    static const char cb_b[] = "    float4 vp_posscale : packoffset(c512);\n    float4 vp_posoffset : packoffset(c513);\n";
    char* m = s ? strstr(s, mul_a) : NULL;
    if (!m) return s;
    memcpy(m, mul_b, sizeof mul_b - 1);
    memmove(m + sizeof mul_b - 1, m + sizeof mul_a - 1, strlen(m + sizeof mul_a - 1) + 1);
    const char* c = strstr(s, cb_a);
    if (!c) return s;
    const size_t n = strlen(s), at = (size_t)(c - s);
    unsigned char used[512]; memset(used, 0, sizeof used);
    size_t refs = 0;
    for (const char* p = c + sizeof cb_a - 1; (p = strstr(p, "vp_c[")) != NULL; ) {
        unsigned x = 0; const char* q = p += 5;
        while (*q >= '0' && *q <= '9' && x < 512) x = x * 10 + (unsigned)(*q++ - '0');
        if (q == p || *q != ']' || x >= 512) return s;
        used[x] = 1; refs++;
    }
    size_t k = 0; for (int x = 0; x < 512; x++) k += used[x];
    char* out = (char*)malloc(n + refs * 2 + k * 48 + sizeof cb_b + 1);
    if (!out) return s;
    memcpy(out, s, at);
    size_t o = at;
    for (int x = 0; x < 512; x++) if (used[x]) o += (size_t)sprintf(out + o, "    float4 vp_c_%d : packoffset(c%d);\n", x, x);
    memcpy(out + o, cb_b, sizeof cb_b - 1); o += sizeof cb_b - 1;
    for (const char* p = c + sizeof cb_a - 1; *p; ) {
        if (strncmp(p, "vp_c[", 5) == 0) { memcpy(out + o, "vp_c_", 5); o += 5; p += 5; while (*p != ']') out[o++] = *p++; p++; }
        else out[o++] = *p++;
    }
    out[o] = 0;
    free(s);
    return out;
}
#endif
