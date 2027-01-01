/* Numbered draw lists sent to method 0x100 (ps3emu/ps3_statdraw.h), on the word by word path:
 * a whole list draws, a damaged one is left out and does not spoil the next. */
#include "rsx_commands.h"
#include "ps3emu/ps3_statdraw.h"
#include <stdio.h>
#include <string.h>

void rsx_sd_packet(u32 n);
static u32 s_rows, s_old, s_sink; static int s_fail;
void rsx_pd_count_old(u32 n) { s_old += n; }
void rsx_sd_count_old(u32 n) { s_old += n; }

/* the parts of the runtime these paths do not reach */
uint8_t* vm_base; uint8_t* ppu_hle_inject_base; SdEnt g_sd_ent[SD_ENTS]; PdEnt g_pd_ent[PD_ENTS];
uint32_t (*volatile g_pd_rows)(const PdHead*, const PdEnt*, const uint8_t*, uint16_t*, uint16_t*, float (*)[4]);
void* cellGcmResolveLocated(void) { return 0; } int rsx_fp_decompile_ex(void) { return 0; } double ps3_ms(void) { return 0; } void vm_write32(void) { }

/* reads what the draw job's function reads for the registers in the head */
static uint32_t rows(const PdHead* h, const PdEnt* e, const uint8_t* it, uint16_t* reg, uint16_t* n, float (*o)[4])
{
    uint32_t nb = 0; float* v = o[0]; (void)e; (void)it;
    for (int i = 0; i < PDR_N; i++) {
        const uint16_t r = (uint16_t)(h->base[2 * i] << 8 | h->base[2 * i + 1]);
        if (r == 0xFFFFu) continue;
        if (i == PDR_MVP) s_sink += h->proj[63];
        if (i == PDR_EYE) s_sink += h->eye2[15];
        if (i == PDR_LIGHT) s_sink += h->light[51];
        reg[nb] = r; n[nb++] = k_pd_rows[i]; memset(v, 0, 16u * k_pd_rows[i]); v += 4 * k_pd_rows[i];
    }
    s_rows++; return nb;
}
static u32 w[PD_HEAD_WORDS + 1 + PD_ITEM_WORDS * PD_LIST_MAX];
static void half(u32 at, u32 v) { u32* p = &w[1 + at / 4]; if (at & 2) *p = (*p & 0xFFFF0000u) | v; else *p = (*p & 0xFFFFu) | v << 16; }
static u32 make(u32 flags, u32 n)   /* returns the packet's length */
{
    memset(w, 0, sizeof w); w[0] = PD_LIST | n;
    for (u32 i = 0; i < PDR_N; i++) half(2 * i, 0xFFFFu);
    if (flags & PDF_PROJ) half(2 * PDR_MVP, 256);
    if (flags & PDF_LIGHT) half(2 * PDR_LIGHT, 270);
    if (flags & PDF_EYE2) half(2 * PDR_EYE, 280);
    half(PDH_FLAGS, flags); w[1 + PDH_Q / 4] = 1u << 24;
    const u32 h = pd_head_words(flags), item = flags & PDF_ONE ? 1 : PD_ITEM_WORDS;
    for (u32 k = 0; k < n; k++) w[h + k * item] = 1 + k;
    return h + n * item;
}
static void send(rsx_state* st, u32 packet, u32 n) { rsx_sd_packet(packet); for (u32 i = 0; i < n; i++) rsx_process_method(st, 0x0100, w[i]); }
static void skip(rsx_state* st, u32 before, u32 n)
{
    rsx_sd_packet(before + n + 7);
    for (u32 i = 0; i < before; i++) rsx_process_method(st, 0x0100, i ? 0x3F800000u + i : 0x00080314u);
    for (u32 i = 0; i < n + 7; i++) rsx_process_method(st, 0x0100, i < n ? w[i] : 0);
}
static void check(const char* what, u32 want)
{
    const int ok = s_rows == want && s_old == want;
    printf("[%s] %s: %u draws\n", ok ? "PASS" : "FAIL", what, s_rows); s_fail += !ok; s_rows = s_old = 0;
}
int main(void)
{
    static rsx_state st; u32 n; rsx_state_init(&st); g_pd_rows = rows;
    for (u32 f = 0; f < 16; f++) { if ((f & PDF_ONE) && (f & PDF_EYE2)) continue; n = make(f, 3); send(&st, n, n); check("a whole list", 3); }
    n = make(PDF_PROJ, PD_LIST_MAX); send(&st, n, n); check("the longest list", PD_LIST_MAX);
    n = make(PDF_PROJ, 2); send(&st, 0, n); check("length of the packet not known", 2);

    n = make(0, 3); half(2 * PDR_MVP, 256); send(&st, n, n); check("matrix without the projection (the crash)", 0);
    n = make(0, 3); half(2 * PDR_MVP, 256); send(&st, 0, n); check("the same, length not known", 0);
    n = make(0, 3); half(2 * PDR_LIGHT, 256); send(&st, n, n); check("lights without the lights", 0);
    n = make(0, 3); half(2 * PDR_EYE, 256); send(&st, n, n); check("eye without the eye", 0);
    n = make(PDF_PROJ, 3); half(2 * PDR_MVP, 510); send(&st, n, n); check("registers that do not exist", 0);
    n = make(PDF_PROJ, 3); half(PDH_FLAGS, 0x815Au); send(&st, n, n); check("unknown flags", 0);
    n = make(PDF_PROJ, 3); send(&st, n + 4, n + 4); check("packet longer than its list", 0);
    w[0] = 0x815042A0u; send(&st, n, n); check("an overwritten first word", 0);

    /* the game's own use of 0x100: memory it skips, with words of earlier frames in it */
    n = make(PDF_PROJ, 3); skip(&st, 40, n); check("skipped memory with an old list in it", 0);
    n = make(0, 3); half(2 * PDR_MVP, 256); skip(&st, 40, n); check("skipped memory with half an old list in it (the crash)", 0);
    n = make(PDF_PROJ, 3); send(&st, n, n); check("a list right behind it", 3);

    n = make(PDF_PROJ, 3); send(&st, n, 20); check("a list cut short", 0);
    n = make(PDF_PROJ, 3); send(&st, n, n); check("the next list is whole again", 3);
    printf("%s\n", s_fail ? "FAILED" : "ALL PASS"); return s_fail != 0;
}
