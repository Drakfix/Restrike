/* LATPROF=1 (default off): input delay, frame by frame. Follows each guest frame through
 *   pad    the last cellPadGetData before the flip call (the input this frame was made from)
 *   flip   the game's flip call (main thread done)
 *   walk   the command walker reaches the flip note
 *   hand   the finished frame goes to the render thread
 *   pres   Present is called
 *   gpu    the GPU has finished it
 * and prints the mean, 95th and 99th percentile of each step for every A/B phase. Included by cellGcmSys.c only. */
#ifndef RSX_LATPROF_H
#define RSX_LATPROF_H
#define LP_N 64u
enum { LP_PAD, LP_FLIP, LP_WALK, LP_HAND, LP_PRES, LP_GPU, LP_STAGES };
static u64 s_lp_t[LP_N][LP_STAGES];
static u32 s_lp_id[LP_N];
static volatile u64 s_lp_last_pad;
static volatile u32 s_lp_flips, s_lp_walked;
int g_latprof = -1;
int lp_on(void)
{
    if (g_latprof < 0) { const char* e = getenv("LATPROF"); g_latprof = (e && *e == '1') ? 1 : 0; }
    return g_latprof;
}
void lp_pad(void) { if (lp_on()) s_lp_last_pad = get_timestamp_ns(); }
static void lp_flip(void)
{
    if (!lp_on()) return;
    const u32 n = s_lp_flips + 1u, i = n % LP_N;
    memset(s_lp_t[i], 0, sizeof s_lp_t[i]);
    s_lp_id[i] = n; s_lp_t[i][LP_PAD] = s_lp_last_pad; s_lp_t[i][LP_FLIP] = get_timestamp_ns();
    s_lp_flips = n;
}
static void lp_walk(void)
{
    if (!lp_on() || s_lp_walked >= s_lp_flips) return;
    const u32 n = ++s_lp_walked;
    s_lp_t[n % LP_N][LP_WALK] = get_timestamp_ns();
}
u32 lp_hand(void)   /* the newest frame the walker has finished */
{
    if (!lp_on()) return 0;
    const u32 n = s_lp_walked; u64* t = s_lp_t[n % LP_N];
    if (!n || t[LP_HAND]) return 0;
    t[LP_HAND] = get_timestamp_ns();
    return n;
}
void lp_stamp(u32 n, int stage) { if (n && s_lp_id[n % LP_N] == n) s_lp_t[n % LP_N][stage] = get_timestamp_ns(); }
static int lp_cmp(const void* a, const void* b) { const float x = *(const float*)a, y = *(const float*)b; return (x > y) - (x < y); }
static void lp_report(float (*v)[2048], u32 k, int phase)
{
    enum { C = LP_STAGES + 1 };
    static const char* nm[C] = { "pad>flip", "flip>walk", "walk>hand", "hand>present", "present>gpu", "TOTAL", "interval" };
    char b[640]; int o = snprintf(b, sizeof b, "[LATPROF] phase %d %u frames, ms mean/p95/p99:", phase, k);
    double m = 0, d = 0;
    for (u32 i = 1; i < k; i++) { const double x = (double)v[LP_STAGES][i] - v[LP_STAGES][i - 1]; d += x < 0 ? -x : x; }
    for (int c = 0; c < C; c++) {
        double s = 0; for (u32 i = 0; i < k; i++) s += v[c][i];
        m = s / k;
        qsort(v[c], k, sizeof(float), lp_cmp);
        o += snprintf(b + o, sizeof b - (size_t)o, " %s %.2f/%.2f/%.2f", nm[c], m, v[c][k * 95 / 100], v[c][k * 99 / 100]);
    }
    fprintf(stderr, "%s | frame-to-frame change %.2f%c", b, d / k, 10);   /* pacing: mean |interval - previous interval| */
}
void lp_done(u32 n)   /* one line per A/B phase, or per 2,048 frames */
{
    static float v[LP_STAGES + 1][2048]; static u32 k; static u64 prev; static int ph = -1;
    extern volatile int g_ab_phase;
    if (!n || s_lp_id[n % LP_N] != n) return;
    u64* t = s_lp_t[n % LP_N];
    t[LP_GPU] = get_timestamp_ns();
    for (int i = 0; i < LP_STAGES; i++) if (!t[i]) return;
    if (g_ab_phase != ph || k == 2048) {
        if (k > 60) lp_report(v, k, ph);
        ph = g_ab_phase; k = 0;
    }
    for (int i = 1; i < LP_STAGES; i++) v[i - 1][k] = (float)((double)(long long)(t[i] - t[i - 1]) * 1e-6);
    v[LP_STAGES - 1][k] = (float)((double)(long long)(t[LP_GPU] - t[LP_PAD]) * 1e-6);
    v[LP_STAGES][k] = prev ? (float)((double)(long long)(t[LP_GPU] - prev) * 1e-6) : 0.f;
    prev = t[LP_GPU]; k++;
}
#endif
