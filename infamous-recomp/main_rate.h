/* main_rate.h -- things the game does once a FRAME that were meant for 30 frames a second. Part of main_native.cpp, after main_fade.h.
 * The list is SamiEnazi's (the other inFAMOUS port, MIT licence), and so are the ways to put them right; each one was looked up in the game's code
 * and measured here before it was taken over (2026-12-31). Looked up too and left out: nothing wrong was seen here with his cover, bursts, clouds
 * and rumble; burns and wander never came up. In frames of 1/30 s and longer everything is the game's own.
 * HIGH_FPS_FIX=0 = all as before; HIGH_FPS_OFF=looks,aims,... = these as before; HIGH_FPS_LOG=1 counts every 5 s how often each is asked and done.
 * The functions are called by name, so tools/call_hooks.py (GAME) gives ours the name and the lifted one becomes func_X_game. */
namespace rate {
enum What { HURTS, LOOKS, TURRET, AIMS, CHOICE, WHATS };
const char* const kName[WHATS] = { "hurts", "looks", "turret", "aims", "choice" };
bool s_on[WHATS]; unsigned s_asked[WHATS], s_done[WHATS];
/* The PS3's frames as a clock: a frame of 1/30 s or more is one, a shorter one is its part. Real time: in slow motion the PS3 had 30 a second too.
 * The clock's own stamp (+88, the time base at its last tick) tells that a new frame has begun. */
double s_before, s_now; bool s_whole = true; const void* s_main; thread_local char t_me;   /* its address tells the threads apart */
void tell(uint32_t K)
{
    static float s; s += rdf(K + 8); if (s < 5.0f) return;
    char t[600]; int n = snprintf(t, sizeof t, "[RATE] %.0f fps, a second asked/done:", 1.0f / rdf(K));
    for (int i = 0; i < WHATS; i++) { if (s_asked[i]) n += snprintf(t + n, sizeof t - n, " %s %.1f/%.1f", kName[i], s_asked[i] / s, s_done[i] / s); s_asked[i] = s_done[i] = 0; }
    fprintf(stderr, "%s\n", t); s = 0;
}
/* true: this is the game's main thread in a frame shorter than 1/30 s, and `what` is switched on */
bool begin(const ppu_context* ctx, What what)
{
    if (&t_me != s_main) return false; const uint32_t K = game_clock(ctx);
    static uint64_t stamp; const uint64_t is = (uint64_t)rd32(K + 0x88) << 32 | rd32(K + 0x8C);
    if (is != stamp) {
        stamp = is; const float s = rdf(K); s_whole = !(s > 1e-5f && s < 0.0299f); s_before = s_now; s_now += s_whole ? 1.0 : (double)s * 30.0;
        if (s_fps_log) tell(K);
    }
    s_asked[what]++;
    return s_on[what] && !s_whole;
}
/* of what is done `all` times in a PS3 frame: how many fall into this one. The same number over any time at any rate */
int32_t due(int32_t all) { return (int32_t)((int64_t)(s_now * all) - (int64_t)(s_before * all)); }
/* a question asked every frame: once in 1/30 s it is a new one */
struct Held {
    uint32_t who, whom; double at;
    bool again(uint32_t a, uint32_t b)   /* true: the same question, less than 1/30 s ago */
    {
        const double d = s_now - at; const bool same = who == a && whom == b; if (same && d >= 0.0 && d < 0.999) return true;
        at = same && d >= 0.0 && d < 2.0 ? at + 1.0 : s_now; who = a; whom = b; return false;   /* 30 a second on the average */
    }
};
uint32_t slot(uint32_t a, uint32_t b, int bits) { return ((a >> 4) * 31u + (b >> 4)) * 2654435761u >> (32 - bits); }
/* The game's random numbers: +40C the next one's place in a table of 256 at +410. A question asked again within 1/30 s finds the numbers it
 * drew the first time at the table's start; afterwards the generator is as if nobody had asked. */
struct Rolls { Held held; uint32_t n, v[2]; };
void same_rolls(ppu_context* ctx, Rolls& r, uint32_t a, uint32_t b, What what, void (*game)(ppu_context*))
{
    const uint32_t G = rd32(rd32((uint32_t)ctx->gpr[2] - 0x79F4) - 0x8000), T = G + 0x410, next = rd32(G + 0x40C);
    if (!r.held.again(a, b) || !r.n) {
        const uint32_t s = next < 256 ? next : 0; s_done[what]++; game(ctx); drain(ctx);
        const uint32_t d = rd32(G + 0x40C) - s; r.n = s + 2 <= 256 && d - 1 < 2 ? d : 0;
        for (uint32_t i = 0; i < r.n; i++) r.v[i] = rd32(T + 4 * (s + i));
        return;
    }
    uint32_t was[2]; for (uint32_t i = 0; i < r.n; i++) { was[i] = rd32(T + 4 * i); vm_write32(T + 4 * i, r.v[i]); }
    vm_write32(G + 0x40C, 0); game(ctx); drain(ctx);
    for (uint32_t i = 0; i < r.n; i++) vm_write32(T + 4 * i, was[i]);
    vm_write32(G + 0x40C, next);
}
}   /* namespace rate */

/* A mission script hurts somebody (r4: +0 the kind, +4 how much, +8 1 = it kills). The first mission takes 1 health in every frame, for 0.5 to 2 s,
 * from whoever goes where he should not: 15 or 60 at 30 frames a second, 120 or 480 at 240. Every other script hurts once, or by more. */
void func_0039DAF8_game(ppu_context*);
void func_0039DAF8(ppu_context* ctx)
{
    const uint32_t a = (uint32_t)ctx->gpr[4];
    if (rd32(a) == 8 && rd32(a + 4) == 1 && !rd8(a + 8)) { if (rate::begin(ctx, rate::HURTS) && !rate::due(1)) return; rate::s_done[rate::HURTS]++; }
    func_0039DAF8_game(ctx);
}
/* Does one person (r4) see another (r5)? -> 1 = yes. Asked in every frame for everybody near who is not the target yet, with dice and rays: half hidden,
 * Cole is found ten times as fast at 300 frames a second. Here the answer counts for 1/30 s. */
void func_00047DF8_game(ppu_context*);
void func_00047DF8(ppu_context* ctx)
{
    static struct { rate::Held held; uint32_t answer; } s[256];
    if (!rate::begin(ctx, rate::LOOKS)) { rate::s_done[rate::LOOKS]++; func_00047DF8_game(ctx); return; }
    const uint32_t a = (uint32_t)ctx->gpr[4], b = (uint32_t)ctx->gpr[5]; auto& e = s[rate::slot(a, b, 8)];
    if (e.held.again(a, b)) { ctx->gpr[3] = e.answer; return; }
    rate::s_done[rate::LOOKS]++; func_00047DF8_game(ctx); drain(ctx); e.answer = (uint32_t)ctx->gpr[3] & 0xFF;
}
/* A turret (r3 its skill) asks how good a target is (r7). One time in twenty it takes one it would refuse: ten times as often at 300 frames a second. */
void func_00319A48_game(ppu_context*);
void func_00319A48(ppu_context* ctx)
{
    static rate::Rolls s[64]; const uint32_t a = (uint32_t)ctx->gpr[3], b = (uint32_t)ctx->gpr[7];
    if (!rate::begin(ctx, rate::TURRET)) { rate::s_done[rate::TURRET]++; func_00319A48_game(ctx); return; }
    rate::same_rolls(ctx, s[rate::slot(a, b, 6)], a, b, rate::TURRET, func_00319A48_game);
}
static uint32_t rate_drawn(const ppu_context* ctx) { return rd32(rd32(rd32((uint32_t)ctx->gpr[2] - 0x79F4) - 0x8000) + 0x40C); }   /* for the log */
/* Where it aims: a random place in a circle around the target, a new one each frame. It turns towards it, so at a high rate the places average out and it
 * shoots straighter. */
void func_00317AE8_game(ppu_context*);
void func_00317AE8(ppu_context* ctx)
{
    static rate::Rolls s[64]; const uint32_t a = (uint32_t)ctx->gpr[3];
    const bool on = rate::begin(ctx, rate::AIMS);
    if (!rd32(a + 0x3A0)) { func_00317AE8_game(ctx); return; }   /* no target, no dice */
    if (s_fps_log) { static uint32_t last; const uint32_t now = rd32(game_clock(ctx) + 4); if (now - last > 1440) { last = now; alignas(16) ppu_context c = *ctx; func_00355188(&c); drain(&c);
        fprintf(stderr, "[RATE] turret %08X at %.0f %.0f %.0f has a target\n", a, vr2(c, 0), vr2(c, 1), vr2(c, 2)); } }
    if (!on) { const uint32_t n = rate_drawn(ctx); func_00317AE8_game(ctx); drain(ctx); if (rate_drawn(ctx) != n) rate::s_done[rate::AIMS]++; return; }
    rate::same_rolls(ctx, s[rate::slot(a, 0, 6)], a, 0, rate::AIMS, func_00317AE8_game);
}
/* main_list.h, func_002BA8B0: a third of the people look for the thing most worth looking at, in every frame. Here: as many a second as at 30. */
static int32_t rate_choices(ppu_context* ctx, int32_t all) { const bool on = rate::begin(ctx, rate::CHOICE); const int32_t n = on ? rate::due(all) : all; rate::s_done[rate::CHOICE] += n; return n; }
void rate_main_thread(void) { rate::s_main = &rate::t_me; }   /* from trainer_tick */
static void rate_init(void)
{
    const char* off = getenv("HIGH_FPS_OFF");
    for (int i = 0; i < rate::WHATS; i++) {
        const size_t n = strlen(rate::kName[i]); rate::s_on[i] = s_high_fps;
        for (const char* p = off; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : nullptr) if (!strncmp(p, rate::kName[i], n) && (!p[n] || p[n] == ',')) rate::s_on[i] = false;
    }
}
