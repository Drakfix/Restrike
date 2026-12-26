/* ============================================================================================================
 * ROLL_SMOOTH -- smoother forward roll (included once from stubs.cpp).
 *
 * The forward roll (dodge trait 129) is three clips played in a row. This is in the game's own data, it is not a
 * recompiler fault: in the second clip (9 keys, 0.267 s) the last key takes Cole from a low crouch to almost standing,
 * about 49 cm per joint in one source frame (19 cm in the roll to the right), so he pops upright. That key is the first
 * pose of the third clip, so it is meant to be reached, only faster than the eye likes.
 *
 * The clips also end with the right hand held up beside his head.
 *
 * Two parts:
 *  1. The play rate of that clip is eased down over its last part, from the game's 0.8 to 35% of it. The roll takes about
 *     0.10 s longer (the game lets go of the roll when the third clip starts).
 *  2. The finished pose of each frame is corrected before the game uses it: the right arm comes down while he gets up,
 *     and all joints follow the clip through a short spring (roll_pose.h).
 * Rolls to the side and back are not touched.
 *
 * RE (EBOOT BCES00220):
 *  * "step hero" object S, vtable 0x00727E40; virtual per-frame update func_001491F0(S) -> func_00147538 (states).
 *    S+0x24 current action (class 0x0072CB68 in a roll), S+0x524 state (5 = dodge), S+0x73C dodge trait.
 *  * action+0x3C clip sequence (class 0x00721E48): +0x60 clip pointers, +0x64 count, +0x74 index, +0x8C control;
 *    control +0x28 local time, +0x2C duration, +0x30 play rate; clip+0x20 = its play rate in the game's data.
 *  * func_0001B2A0(sequence, f1 rate) = the game's setter for the play rate. Each clip starts with its own rate, so
 *    nothing has to be put back.
 *
 *  * character S+0x1C (Cole: class 0x00727A28): +0xF8 world bone matrices, +0xFC count (247), +0x160 animation object,
 *    +0x188 index of the current skin palette, slot +0x190 + 0x60*index: +0x44 game clock (1440 Hz) of the job, +0x48
 *    palette, +0x4C count (246). palette[i] = inverse bind[i] * world[i+1].
 *  * An SPU job writes both. func_0027FDF0(character) is polled until the job is done (animation object: +0x694 job
 *    running, func_004015D8(+0x684) = done), then hands the pose on. It is only reached through vtables, directly or by
 *    the thunk 0x004BBFA8 (r3 - 0xA0). The pose is corrected right there, once per job.
 *
 * Env: ROLL_SMOOTH=0 = the original roll. Default on. Settings menu: "Forward Roll" (live). */
#pragma once
#include "ps3emu/region_addr.h"
#include <atomic>
#include "roll_pose.h"
#include "anim_par.h"   /* func_004015D8_par */
void func_004BBFA8_nat(ppu_context* ctx);   /* main_native.cpp */
extern "C" {
extern PPU_THREAD_LOCAL ppu_context* g_active_ctx;          /* ppu_loader.cpp */
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);     /* lifted code */
}
extern "C" volatile int g_set_roll_smooth;   /* rsx_ui_overlay.c: -1 not set (env), 0, 1 */
namespace roll_smooth {
constexpr uint32_t kFnUpdate = PGM(0x001491F0u), kFnSetRate = 0x0001B2A0u;
constexpr uint32_t kSigUpdate = 0xF821FF41u /* stdu r1,-0xC0(r1) */, kSigSetRate = 0x8003008Cu /* lwz r0,0x8C(r3) */;
constexpr uint32_t kVtStepHero = PGM(0x00727E40u), kVtAction = PGM(0x0072CB68u), kVtSequence = PGM(0x00721E48u);
constexpr uint32_t kFnFinish = PGM(0x0027FDF0u), kFnFinishThunk = PGM(0x004BBFA8u), kFnJobDone = PGM(0x004015D8u);
constexpr uint32_t kSigFinish = 0xF821FF61u /* stdu r1,-0xA0(r1) */, kSigThunk = 0x3863FF60u /* addi r3,r3,-0xA0 */, kSigJobDone = 0xF821FF81u /* stdu r1,-0x80(r1) */;
constexpr uint32_t kVtCole = PGM(0x00727A28u);
constexpr float kArmFrom = 0.50f, kArmTo = 0.82f;   /* share of the second clip over which the right arm comes down */
constexpr uint32_t kStateDodge = 5u, kTraitForward = 129u, kToc = PGM(0x0078BFC0u);
constexpr float kEaseFrom = 0.525f;   /* share of the clip played at the game's rate */
constexpr float kEaseTo   = 0.35f;    /* share of the game's rate at the end of the clip */

inline float rdf(uint32_t a) { const uint32_t u = vm_read32(a); float f; std::memcpy(&f, &u, 4); return f; }
inline void wrf(uint32_t a, float f) { uint32_t u; std::memcpy(&u, &f, 4); vm_write32(a, u); }
inline bool ptr_ok(uint32_t p) { return p >= 0x10000u && p < 0x50000000u && !(p & 3u); }

/* calls a game function from inside a hook; the caller's registers stay as they are */
inline uint32_t guest(ppu_context* caller, void (*fn)(ppu_context*), uint32_t cia, uint32_t a3, double f1 = 0.0)
{
    ppu_context ctx;
    std::memcpy(&ctx, caller, sizeof ctx);
    ctx.gpr[1] = ((uint32_t)caller->gpr[1] - 0x4000u) & ~0xFu;   /* scratch frame, as in trainer.cpp guest_call */
    ctx.gpr[2] = kToc; ctx.gpr[3] = a3; ctx.fpr[1] = f1;
    ctx.lr = 0; ctx.cia = cia; ctx.reserve_valid = 0;
    ppu_context* saved_ctx = g_active_ctx;
    void (*saved_tramp)(void*) = g_trampoline_fn;
    g_trampoline_fn = 0; g_active_ctx = &ctx;
    fn(&ctx);
    while (g_trampoline_fn) { void (*tf)(void*) = g_trampoline_fn; g_trampoline_fn = 0; tf(&ctx); }
    g_active_ctx = saved_ctx; g_trampoline_fn = saved_tramp;
    return (uint32_t)ctx.gpr[3];
}
inline void set_rate(ppu_context* caller, uint32_t seq, float rate) { guest(caller, func_0001B2A0, kFnSetRate, seq, (double)rate); }

inline bool enabled()
{
    static int env = -1;
    if (env < 0) { const char* e = std::getenv("ROLL_SMOOTH"); env = !(e && *e == '0'); }
    const int m = g_set_roll_smooth;
    return m < 0 ? env != 0 : m != 0;
}

/* what the pose correction needs to know, from the last update of Cole's step object */
struct Shared { std::atomic<uint32_t> cole{ 0 }, age{ 0 }; std::atomic<bool> rolling{ false }; std::atomic<float> arm{ 0.0f }; };
inline Shared g_roll;
constexpr uint32_t kStale = 4u;       /* poses without an update in between: scene change, drop the correction */

inline void tick(ppu_context* ctx, uint32_t S)
{
    g_roll.rolling = false; g_roll.age = 0;
    static uint32_t s_seq = 0; static float s_last = 0.0f;
    const uint32_t was = s_seq; s_seq = 0;
    if (!ptr_ok(S) || vm_read32(S) != kVtStepHero || vm_read32(S + 0x524u) != kStateDodge ||
        vm_read32(S + 0x73Cu) != kTraitForward || !enabled()) return;
    const uint32_t act = vm_read32(S + 0x24u);
    if (!ptr_ok(act) || vm_read32(act) != kVtAction) return;
    const uint32_t seq = vm_read32(act + 0x3Cu);
    if (!ptr_ok(seq) || vm_read32(seq) != kVtSequence) return;
    const uint32_t part = vm_read32(seq + 0x74u);
    if (vm_read32(seq + 0x64u) != 3u || part > 2u) return;
    g_roll.cole = vm_read32(S + 0x1Cu); g_roll.arm = part == 2u ? 1.0f : 0.0f; g_roll.rolling = true;
    if (part != 1u) return;                                                          /* the rest is for the second clip */
    const uint32_t clips = vm_read32(seq + 0x60u), ctl = vm_read32(seq + 0x8Cu);
    if (!ptr_ok(clips) || !ptr_ok(ctl)) return;
    const uint32_t clip = vm_read32(clips + 4u);
    if (!ptr_ok(clip)) return;
    const float t = rdf(ctl + 0x28u), dur = rdf(ctl + 0x2Cu), base = rdf(clip + 0x20u);
    if (!(dur > 0.1f && dur < 1.0f) || !(base > 0.1f && base < 4.0f) || !(t >= 0.0f && t <= dur)) return;
    /* the rate counts for the coming frame, so take it for the middle of that frame (same length at 30 and 100 FPS) */
    float step = was == seq ? t - s_last : 0.0f;
    if (!(step > 0.0f)) step = 0.0f; else if (step > 0.04f) step = 0.04f;
    s_seq = seq; s_last = t;
    const float a = (t / dur - kArmFrom) / (kArmTo - kArmFrom);
    g_roll.arm = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
    const float from = kEaseFrom * dur;
    float k = (t + 0.5f * step - from) / (dur - from);
    if (k <= 0.0f) return;
    if (k > 1.0f) k = 1.0f;
    set_rate(ctx, seq, base * (1.0f - (1.0f - kEaseTo) * k));
    static bool said = false;
    if (!said) { said = true; std::fprintf(stderr, "[ROLL] smoothing the forward roll\n"); }
}

inline void update_hook(ppu_context* ctx)
{
    const uint32_t S = (uint32_t)ctx->gpr[3];
    func_001491F0(ctx);
    tick(ctx, S);
}

/* corrects the pose the job just wrote; false = left as it was */
inline bool correct(uint32_t cole)
{
    static roll_pose::State st; static uint32_t s_cole = 0, s_clock = 0;
    const bool stale = g_roll.age.fetch_add(1) >= kStale;
    const bool rolling = g_roll.rolling && !stale;
    if (cole != s_cole || stale) { st = roll_pose::State(); s_cole = cole; }
    if (!rolling && st.arm <= 0 && st.soft <= 0) { st = roll_pose::State(); return false; }
    const uint32_t bones = vm_read32(cole + 0xF8u), idx = vm_read32(cole + 0x188u);
    if (idx > 1u || vm_read32(cole + 0xFCu) != (uint32_t)roll_pose::kBones || !ptr_ok(bones)) return false;
    const uint32_t slot = cole + 0x190u + 0x60u * idx, pal = vm_read32(slot + 0x48u), clock = vm_read32(slot + 0x44u);
    if (!ptr_ok(pal) || vm_read32(slot + 0x4Cu) != (uint32_t)roll_pose::kBones - 1u) return false;
    const uint32_t ticks = st.arm > 0 || st.soft > 0 ? clock - s_clock : 24u;
    s_clock = clock;
    constexpr int N = roll_pose::kBones * 16;
    static float old[N], now[N];
    for (int i = 0; i < N; ++i) old[i] = rdf(bones + 4u * i);
    std::memcpy(now, old, sizeof now);
    if (!roll_pose::apply(st, now, rolling, g_roll.arm, ticks < 1440u ? ticks / 1440.0 : 0.0)) return false;
    for (int i = 16; i < N; ++i) if (!std::isfinite(now[i])) { st = roll_pose::State(); return false; }
    for (int d = 1; d < roll_pose::kBones; ++d) {
        const float *o = old + 16 * d, *n = now + 16 * d;
        float w[12];
        if (!std::memcmp(o, n, 64) || !roll_pose::delta(o, n, w)) continue;
        const uint32_t to = bones + 64u * d, sk = pal + 64u * (d - 1);
        for (int i = 0; i < 4; ++i) {
            const float x = rdf(sk + 16u * i), y = rdf(sk + 16u * i + 4u), z = rdf(sk + 16u * i + 8u);
            for (int j = 0; j < 3; ++j) {
                wrf(sk + 16u * i + 4u * j, x * w[j] + y * w[3 + j] + z * w[6 + j] + (i == 3 ? w[9 + j] : 0.0f));
                wrf(to + 16u * i + 4u * j, n[4 * i + j]);
            }
        }
    }
    return true;
}

inline void finish(ppu_context* ctx, uint32_t who, void (*original)(ppu_context*))
{
    if (g_roll.cole && who == g_roll.cole && ptr_ok(who) && vm_read32(who) == kVtCole && !vm_read32(who + 0x258u)) {
        const uint32_t anim = vm_read32(who + 0x160u);
        if (ptr_ok(anim) && vm_read8(anim + 0x694u)) {
            if (!(guest(ctx, func_004015D8_par, kFnJobDone, anim + 0x684u) & 0xFFu)) { ctx->gpr[3] = 0; return; }   /* not done: what the game answers too */
            correct(who);
        }
    }
    original(ctx);
}
inline void finish_hook(ppu_context* ctx) { finish(ctx, (uint32_t)ctx->gpr[3], func_0027FDF0); }
inline void finish_thunk_hook(ppu_context* ctx) { finish(ctx, (uint32_t)ctx->gpr[3] - 0xA0u, func_004BBFA8_nat); }

inline void install()
{
    if (vm_read32(kFnUpdate) != kSigUpdate || vm_read32(kFnSetRate) != kSigSetRate) {
        std::fprintf(stderr, "[ROLL] not installed: EBOOT words differ (0x%08X 0x%08X)\n", vm_read32(kFnUpdate), vm_read32(kFnSetRate));
        return;
    }
    ppu_register_function(kFnUpdate, update_hook);
    if (vm_read32(kFnFinish) == kSigFinish && vm_read32(kFnFinishThunk) == kSigThunk && vm_read32(kFnJobDone) == kSigJobDone) {
        ppu_register_function(kFnFinish, finish_hook);
        ppu_register_function(kFnFinishThunk, finish_thunk_hook);
    } else std::fprintf(stderr, "[ROLL] pose correction not installed: EBOOT words differ\n");
    std::fprintf(stderr, "[ROLL] forward roll smoothing ready (%s)\n", enabled() ? "on" : "off");
}
} // namespace roll_smooth
