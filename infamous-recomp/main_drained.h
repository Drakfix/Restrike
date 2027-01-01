/* main_drained.h -- something Cole drains is taken away while its current still flows (the fight with Alden, and anywhere else a lamp, a car or a socket
 * goes at that moment). Part of main_native.cpp, after main_rate.h. Found and explained by SamiEnazi (the other inFAMOUS port, MIT licence, 0.1.7); looked up
 * in this program's code before it was taken over (2027-01-01). The fault is the game's own, on the PS3 too.
 * Each such thing has nodes of 128 bytes, and one manager keeps two lists of them: a chain of those that are switched on (+28 and +2C of a node, its last one
 * at +30 of the manager) and an array of those that do something now (+38 of the manager, the place in it at +24 of the node). When a thing goes, 000D4A88 is
 * called for each node, but it does nothing for one that is not in the chain. One that was switched off and started again is in the array only: it stays there,
 * its memory is given back (000D2510), and every later frame steps a node in memory that is somebody else's.
 * DRAINED_FIX=0 = as the game has it. Called by name: tools/call_hooks.py (GAME) gives ours the name and the lifted ones become func_X_game. */
void func_000D4A88_game(ppu_context*); void func_000D2510_game(ppu_context*);
namespace drained {
uint32_t s_manager;   /* as the game hands it to 000D4A88, which comes before 000D2510 */
bool on() { static const bool is = [] { const char* e = getenv("DRAINED_FIX"); return !(e && *e == '0'); }(); return is; }
void said(const char* what) { static unsigned n; if (++n <= 20 || n % 100 == 0) fprintf(stderr, "[DRAINED] a source of power went while in use: %s (%u so far)\n", what, n); }
/* the place of `whose` in the array (address, count), or 0 if it is not there */
uint32_t place(uint32_t array, uint32_t number, uint32_t whose)
{
    if (number >= rd32(array + 4)) return 0;
    const uint32_t at = rd32(array) + 4 * number; return rd32(at) == whose ? at : 0;
}
}
void func_000D4A88(ppu_context* ctx)
{
    const uint32_t M = (uint32_t)ctx->gpr[3], node = (uint32_t)ctx->gpr[4]; drained::s_manager = M;
    if (drained::on() && !rd32(node + 0x28) && rd32(M + 0x30) != node && drained::place(M + 0x38, rd32(node + 0x24), node)) {
        const ppu_context keep = *ctx;   /* the three calls the game makes for a node in the chain */
        for (auto f : { func_000D4520, func_0020E7A8, func_000D1DC0 }) { ctx->gpr[3] = node; ctx->gpr[4] = 0; f(ctx); drain(ctx); }
        *ctx = keep; drained::said("stopped first");
    }
    func_000D4A88_game(ctx);
}
void func_000D2510(ppu_context* ctx)   /* r3 a thing: +8 its place in the array at +1C of the manager, +C its nodes, +10 how many */
{
    const uint32_t M = drained::s_manager, thing = (uint32_t)ctx->gpr[3];
    if (M && drained::on()) {
        const uint32_t nodes = rd32(thing + 0xC), count = rd32(thing + 0x10); int n = 0;
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t node = nodes + i * 0x80, at = drained::place(M + 0x38, rd32(node + 0x24), node);
            if (at) { vm_write32(at, 0); vm_write32(node + 0x24, 0xFFFFFFFFu); n++; }
        }
        if (const uint32_t at = drained::place(M + 0x1C, rd32(thing + 8), thing)) { vm_write32(at, 0); vm_write32(thing + 8, 0xFFFFFFFFu); n++; }
        if (n) drained::said("taken out of the list before its memory is given back");
    }
    func_000D2510_game(ctx);
}
