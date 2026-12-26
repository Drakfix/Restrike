/* local CMD_BUF_MB=<MB per frame> (default 10; 0 = the game's own memory; CMD_BUF_MB_PHASE=0|1: only on that PS3_AB phase): room for the drawing commands.
 * The game has two command buffers of 5 MB, one per frame in flight. A frame that needs more does not wait: func_00298288 hands out the last block
 * again and again, and func_001167C4 then throws the whole frame away and draws an empty one, for as long as the view stays that heavy (from about
 * 27,500 draw records). The game's own draw distance never gets there, LOD_CLASS_SCALE does: the picture stood still for seconds under the bridge
 * after the riot. While a film is ready to start it comes sooner: the film's pictures get the last 2.6 MB of one buffer, both end after 2.4 MB (func_00116570).
 * Here each frame's commands go to an own buffer. The game still starts the frame in its buffer, where one JUMP leads to ours; the film keeps its
 * share of the old one. Our buffers have the same distance between address and RSX offset as the game's memory, and offsets below 256 MB: the jobs count on both.
 * Display object D: +64/+68 the two buffers, +70 next free place, +854 the command context {begin, end, current, callback, &D+70, limit}.
 * CMD_BUF_FILM=1 (test): the game's buffers always end where they do with a film waiting. */
#include "ps3emu/region_addr.h"
extern "C" { int ps3_gcm_host_map(uint32_t ea, uint32_t size); uint32_t ps3_host_area(uint32_t size); extern volatile int g_ab_phase; }   /* cellGcmSys.c, sys_memory.c */
static void cmd_more(ppu_context* ctx)
{
    static const int mb = [] { const char* e = getenv("CMD_BUF_MB"); const int v = e ? atoi(e) : 10; return v <= 0 ? 0 : v < 5 ? 5 : v > 10 ? 10 : v; }();
    static const int ph = [] { const char* e = getenv("CMD_BUF_MB_PHASE"); return e && *e ? atoi(e) & 1 : -1; }();
    static const int film = [] { const char* e = getenv("CMD_BUF_FILM"); return e && *e == '1'; }();
    static uint32_t area = 0; static int st = 0;   /* st 1 = ours are there, -1 = not possible */
    static uint32_t peak = 0; static unsigned frames = 0, lost = 0, small = 0;
    const uint32_t c = (uint32_t)ctx->gpr[3], P = rd32(c + 0x10), D = P - 0x70;
    if (rd32(c) == 0 && c == D + 0x854) {       /* first piece of a frame */
        const uint32_t at = rd32(P), a = rd32(D + 0x64), b = rd32(D + 0x68), size = (uint32_t)mb << 20;
        const int k = at == a ? 0 : at == b ? 1 : -1;
        if (mb && st == 0) {
            area = ps3_host_area(2 * size); st = area && ps3_gcm_host_map(area, 2 * size) ? 1 : -1;
            fprintf(stderr, st > 0 ? "[CMDBUF] drawing commands: 2 x %d MB at 0x%X (the game's: 2 x 5 MB)\n" : "[CMDBUF] no room for 2 x %d MB (0x%X) -- the game's buffers stay\n", mb, area);
        }
        if (k >= 0) {
            if (film) vm_write32(c + 0x14, at + 0x25D * 0x1000u);
            small += rd32(c + 0x14) - at < (5u << 20);
            if (st > 0 && (ph < 0 || (g_ab_phase & 1) == ph)) {
                const uint32_t own = area + (uint32_t)k * size;
                vm_write32(at, 0x20000000u | (own + rd32(D + 0x74)));   /* +74: address -> RSX offset */
                vm_write32(c + 0x14, own + size); vm_write32(P, own);
            }
        }
        frames++;
    }
    func_00298288(ctx);
    if (c == D + 0x854) {
        const uint32_t used = rd32(P), lim = rd32(c + 0x14), base = rd32(c); static uint32_t over = 0;
        if (used > lim) { if (over != frames) { over = frames; lost++; if (lost <= 20 || lost % 1000 == 0) fprintf(stderr, "[CMDBUF] frame %u needs more than %u KB: the game drops it (at least %u so far)\n", frames, (lim - base) >> 10, lost); } }
        else if (used - base > peak) peak = used - base;
        static const int tel = [] { const char* e = getenv("PS3_TELEM"); return e && *e == '1'; }();
        static unsigned next = 1000;
        if (tel && frames >= next) { next = frames + 1000; fprintf(stderr, "[CMDBUF] %u frames: most used %u KB, %u with a film waiting, at least %u dropped\n", frames, peak >> 10, small, lost); peak = 0; small = 0; }
    }
}
extern "C" void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*));
extern "C" void cmd_buf_init(void) { ppu_register_function(PGM(0x298288), cmd_more); }   /* called through a pointer in the context only */
