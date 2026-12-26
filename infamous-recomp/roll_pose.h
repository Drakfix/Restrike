/* ============================================================================================================
 * Pose correction for the forward roll (used by roll_smooth.h; pure math, no guest memory, so it can be tested offline).
 *
 * Input: Cole's world bone matrices of one frame (247, row vectors, row 3 = position; B[0] = his place in the world) as
 * the animation job wrote them, and where the roll is. Two changes, both faded in and out:
 *  * right arm: the game's clip ends the roll with the right hand held up beside the head, from a sharp bend in the
 *    elbow. While he gets up, elbow and wrist take the bend of the left arm, which hangs down, and the upper arm turns
 *    part of the way to the mirror image of the left one. (Right = -(left) * mirror holds exactly on this rig.)
 *  * motion filter: every body joint follows the clip through a critically damped spring, so the straight lines between
 *    the 30 keys a second and the jumps at the clip borders are rounded off. Legs get less of it, or the feet would slide.
 *    The body is lifted by what the filter would push into the ground.
 * Joints are changed as rotations against their parent, so limbs keep their length. Sleeves, fingers, face, bag straps
 * and the other extra bones move with the body bone they hang on. */
#pragma once
#include <cmath>
#include <cstring>
namespace roll_pose {
constexpr int kBones = 247;
struct V3 { double x, y, z; };
struct Q  { double w, x, y, z; };
struct R3 { double m[3][3]; };
inline V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 operator*(V3 a, double s) { return { a.x * s, a.y * s, a.z * s }; }
/* row vectors: v * R; rotations chain left to right */
inline V3 mul(V3 v, const R3& r) { return { v.x * r.m[0][0] + v.y * r.m[1][0] + v.z * r.m[2][0], v.x * r.m[0][1] + v.y * r.m[1][1] + v.z * r.m[2][1],
                                            v.x * r.m[0][2] + v.y * r.m[1][2] + v.z * r.m[2][2] }; }
inline R3 mul(const R3& a, const R3& b) { R3 r; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j]; return r; }
inline R3 tr(const R3& a) { R3 r; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[i][j] = a.m[j][i]; return r; }
inline Q norm(Q q) { const double l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z); return { q.w / l, q.x / l, q.y / l, q.z / l }; }
inline Q mul(Q a, Q b) { return { a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                                  a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w }; }
inline Q conj(Q q) { return { q.w, -q.x, -q.y, -q.z }; }
/* column-convention quaternion of the transposed (row-vector) matrix */
inline Q to_q(const R3& r)
{
    const double a = r.m[0][0], b = r.m[1][1], c = r.m[2][2], t = a + b + c; Q q;
    if (t > 0) { const double s = std::sqrt(t + 1) * 2; q = { s / 4, (r.m[1][2] - r.m[2][1]) / s, (r.m[2][0] - r.m[0][2]) / s, (r.m[0][1] - r.m[1][0]) / s }; }
    else if (a > b && a > c) { const double s = std::sqrt(1 + a - b - c) * 2; q = { (r.m[1][2] - r.m[2][1]) / s, s / 4, (r.m[1][0] + r.m[0][1]) / s, (r.m[2][0] + r.m[0][2]) / s }; }
    else if (b > c) { const double s = std::sqrt(1 + b - a - c) * 2; q = { (r.m[2][0] - r.m[0][2]) / s, (r.m[1][0] + r.m[0][1]) / s, s / 4, (r.m[2][1] + r.m[1][2]) / s }; }
    else { const double s = std::sqrt(1 + c - a - b) * 2; q = { (r.m[0][1] - r.m[1][0]) / s, (r.m[2][0] + r.m[0][2]) / s, (r.m[2][1] + r.m[1][2]) / s, s / 4 }; }
    return norm(q);
}
inline R3 to_r(Q q)
{
    const double w = q.w, x = q.x, y = q.y, z = q.z;
    return { { { 1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y) },
               { 2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x) },
               { 2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y) } } };
}
inline V3 to_rv(Q q)   /* shortest rotation vector */
{
    if (q.w < 0) q = { -q.w, -q.x, -q.y, -q.z };
    const double s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    const double k = s < 1e-9 ? 2.0 : 2.0 * std::atan2(s, q.w) / s;
    return { q.x * k, q.y * k, q.z * k };
}
inline Q from_rv(V3 v)
{
    const double a = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), k = a < 1e-9 ? 0.5 : std::sin(a / 2) / a;
    return norm({ std::cos(a / 2), v.x * k, v.y * k, v.z * k });
}
inline Q slerp(Q a, Q b, double t) { const V3 d = to_rv(mul(b, conj(a))); return mul(from_rv(d * t), a); }

/* body joints in parent-first order; soft = share of the filter; mirror = the left-hand twin of a right arm bone */
struct Joint { int bone, parent; double soft; int mirror; };
constexpr Joint kJ[] = {
    { 8, -1, 0.45, 0 }, { 9, 8, 0.45, 0 }, { 10, 9, 1, 0 }, { 11, 10, 1, 0 }, { 64, 11, 1, 0 }, { 65, 64, 1, 0 },
    { 12, 11, 1, 0 }, { 13, 12, 1, 0 }, { 14, 13, 1, 0 }, { 15, 14, 1, 0 },
    { 38, 11, 1, 0 }, { 39, 38, 1, 13 }, { 40, 39, 1, 14 }, { 41, 40, 1, 15 },
    { 100, 9, 0.45, 0 }, { 101, 100, 0.45, 0 }, { 102, 101, 0.45, 0 }, { 4, 102, 0.45, 0 },
    { 105, 9, 0.45, 0 }, { 106, 105, 0.45, 0 }, { 107, 106, 0.45, 0 }, { 6, 107, 0.45, 0 } };
constexpr int kJn = (int)(sizeof kJ / sizeof kJ[0]);

/* the body bone an extra bone moves with: >0 bone, 0 = left alone, <0 = joint cap, half way between that bone and its parent */
inline int follow(int d)
{
    if (d >= 16 && d <= 37) return 15;                       /* left hand */
    if (d >= 42 && d <= 63) return 41;                       /* right hand */
    if (d >= 66 && d <= 99) return 65;                       /* head */
    if (d >= 159 && d <= 203) return 65;                     /* face */
    if (d >= 138 && d <= 142) return 15;
    if (d >= 150 && d <= 154) return 41;
    if (d >= 135 && d <= 137) return -14;                    /* elbows */
    if (d >= 147 && d <= 149) return -40;
    if (d >= 205 && d <= 207) return -101;                   /* knees */
    if (d >= 211 && d <= 213) return -106;
    if (d >= 232 && d <= 235) return 11;                     /* bag straps */
    if (d >= 236 && d <= 246) return 10;
    switch (d) {
    case 5: case 103: case 104: case 128: return 4;
    case 7: case 108: case 109: case 129: return 6;
    case 122: case 226: return 102;   case 124: case 229: return 107;
    case 123: case 208: case 227: case 228: return 101;
    case 125: case 214: case 230: case 231: return 106;
    case 209: case 210: return 100;   case 215: case 216: return 105;
    case 120: case 143: case 220: case 221: return 14;
    case 121: case 155: case 222: case 223: return 40;
    case 144: case 145: return 13;    case 156: case 157: return 39;
    case 134: return 12;              case 146: return 38;
    case 131: return 8;               case 204: return 9;
    case 132: case 133: case 217: return 10;
    case 158: case 224: case 225: return 64;
    default: return 0;                                       /* 0-3, 110-119, 126, 127, 130, 218, 219: aim and IK helpers */
    }
}

constexpr int kUpperArmR = 39, kForearmR = 40;
#ifndef ROLL_UPPER_ARM
#define ROLL_UPPER_ARM 0.35
#endif
#ifndef ROLL_STRAIGHT
#define ROLL_STRAIGHT 0.7
#endif
constexpr double kStraight = ROLL_STRAIGHT;    /* how much straighter than the left elbow */
constexpr double kUpperArm = ROLL_UPPER_ARM;   /* all the way would put the elbow into his side */

/* parts that touch the ground in the roll: the lowest of them may not end up lower than in the clip */
constexpr int kContact[] = { 4, 103, 6, 108, 15, 20, 14, 41, 46, 40, 67, 11, 9 };
inline double lowest(const float* B) { double z = 1e30; for (int b : kContact) if (B[16 * b + 14] < z) z = B[16 * b + 14]; return z; }

struct State {
    bool live = false;
    double arm = 0, soft = 0;             /* current weights, 0..1 */
    Q q[kJn]; V3 w[kJn]; V3 p, v;         /* filtered joint rotations, their speeds, pelvis position and speed */
    V3 up{}, upv{};                       /* lift out of the ground (z only) and its speed */
};
#ifndef ROLL_LIFT
#define ROLL_LIFT 0.02
#endif
#ifndef ROLL_HALF
#define ROLL_HALF 0.045
#endif
constexpr double kLiftHalf = ROLL_LIFT;   /* s, how gradually the ground guard lifts */
constexpr double kHalfLife = ROLL_HALF;       /* s, for the joints with soft = 1 */

/* spring of the given half-life toward x = 0 (critically damped, exact for any dt) */
inline void spring(V3& x, V3& v, double half, double dt)
{
    if (half < 1e-4) { x = { 0, 0, 0 }; return; }
    const double y = 2.0 * 0.69314718056 / half, e = std::exp(-y * dt);
    const V3 j = v + x * y;
    x = (x + j * dt) * e; v = (v - j * (y * dt)) * e;
}
inline double toward(double a, double b, double step) { return a < b ? (a + step < b ? a + step : b) : (a - step > b ? a - step : b); }

inline bool body(const float* m, R3& r, double len[3], V3& p)     /* matrix -> rotation, row lengths, position; false if not a sane one */
{
    for (int i = 0; i < 3; ++i) {
        const double x = m[4 * i], y = m[4 * i + 1], z = m[4 * i + 2], l = std::sqrt(x * x + y * y + z * z);
        if (!(l > 0.05 && l < 20.0)) return false;
        len[i] = l; r.m[i][0] = x / l; r.m[i][1] = y / l; r.m[i][2] = z / l;
    }
    const auto dot = [&](int a, int b) { return r.m[a][0] * r.m[b][0] + r.m[a][1] * r.m[b][1] + r.m[a][2] * r.m[b][2]; };
    if (std::fabs(dot(0, 1)) > 0.02 || std::fabs(dot(0, 2)) > 0.02 || std::fabs(dot(1, 2)) > 0.02) return false;
    const double det = r.m[0][0] * (r.m[1][1] * r.m[2][2] - r.m[1][2] * r.m[2][1]) - r.m[0][1] * (r.m[1][0] * r.m[2][2] - r.m[1][2] * r.m[2][0]) + r.m[0][2] * (r.m[1][0] * r.m[2][1] - r.m[1][1] * r.m[2][0]);
    p = { m[12], m[13], m[14] };
    return det > 0.9 && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

/* w = inverse(from) * to as 3 rows + position; false if from cannot be inverted */
inline bool delta(const float* from, const float* to, float w[12])
{
    const double a = from[0], b = from[1], c = from[2], d = from[4], e = from[5], f = from[6], g = from[8], h = from[9], i = from[10];
    const double det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(std::fabs(det) > 1e-9)) return false;
    const double n[3][3] = { { (e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det },
                             { (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det },
                             { (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det } };
    double m[3][3];
    for (int r = 0; r < 3; ++r) for (int k = 0; k < 3; ++k) { m[r][k] = n[r][0] * to[k] + n[r][1] * to[4 + k] + n[r][2] * to[8 + k]; w[3 * r + k] = (float)m[r][k]; }
    for (int k = 0; k < 3; ++k) w[9 + k] = (float)(to[12 + k] - (from[12] * m[0][k] + from[13] * m[1][k] + from[14] * m[2][k]));
    return true;
}

/* B: kBones matrices of 16 floats, changed in place. rolling: the forward roll is on; arm_goal 0..1; dt in game seconds.
 * Returns false when nothing was changed (weights at 0 or unexpected matrices). */
inline bool apply(State& s, float* B, bool rolling, double arm_goal, double dt)
{
    if (dt < 0) dt = 0;
    if (dt > 0.1) dt = 0.1;
    s.soft = toward(s.soft, rolling ? 1 : 0, dt / (rolling ? 0.12 : 0.30));
    s.arm  = toward(s.arm, rolling ? arm_goal : 0, dt / (rolling ? 0.15 : 0.35));
    if (s.soft <= 0 && s.arm <= 0) { s.live = false; return false; }

    static int slot[kBones]; static bool init = false;
    if (!init) { init = true; for (int& i : slot) i = -1; for (int i = 0; i < kJn; ++i) slot[kJ[i].bone] = i; }

    R3 H; V3 hp; double l0[3];
    if (!body(B, H, l0, hp)) { s.live = false; return false; }
    const R3 Ht = tr(H);
    R3 r0[kJn], r1[kJn]; V3 p0[kJn], p1[kJn]; double len[kJn][3];
    for (int i = 0; i < kJn; ++i) if (!body(B + 16 * kJ[i].bone, r0[i], len[i], p0[i])) { s.live = false; return false; }

    const double ground = lowest(B);
    /* wanted rotations, world space, with the arm relaxed */
    R3 want[kJn];
    const double aw = s.arm * s.arm * (3 - 2 * s.arm);
    for (int i = 0; i < kJn; ++i) {
        want[i] = r0[i];
        if (kJ[i].parent < 0 || aw <= 0) continue;
        const int par = slot[kJ[i].parent];
        if (!kJ[i].mirror) continue;
        const int tw = slot[kJ[i].mirror];
        if (kJ[i].bone == kUpperArmR) {                               /* part of the way to the mirror image of the left one */
            R3 m = mul(r0[tw], Ht);                                   /* seen from where he stands: his chest leans here */
            for (int a = 0; a < 3; ++a) { m.m[a][0] = -m.m[a][0]; m.m[a][2] = -m.m[a][2]; }   /* -(m) * diag(1,-1,1) */
            want[i] = mul(to_r(slerp(to_q(mul(r0[i], Ht)), to_q(m), aw * kUpperArm)), H);
        } else {                                                      /* elbow, wrist: the bend of the left one (same numbers on this rig) */
            const Q now = to_q(mul(r0[i], tr(r0[par]))), left = to_q(mul(r0[tw], tr(r0[slot[kJ[tw].parent]])));
            const Q ease = kJ[i].bone == kForearmR ? slerp(left, Q{ 1, 0, 0, 0 }, kStraight) : left;
            want[i] = mul(to_r(slerp(now, ease, aw)), want[par]);
        }
    }
    /* filter and rebuild from the pelvis outwards */
    for (int i = 0; i < kJn; ++i) {
        const int par = kJ[i].parent < 0 ? -1 : slot[kJ[i].parent];
        const Q goal = to_q(mul(want[i], par < 0 ? Ht : tr(want[par])));
        const V3 off = mul(p0[i] - (par < 0 ? hp : p0[par]), par < 0 ? Ht : tr(r0[par]));   /* position against the parent, unchanged */
        const double half = kHalfLife * kJ[i].soft * s.soft;
        V3 at = off;
        if (!s.live) { s.q[i] = goal; s.w[i] = { 0, 0, 0 }; if (par < 0) { s.p = off; s.v = { 0, 0, 0 }; } }
        else {
            V3 e = to_rv(mul(s.q[i], conj(goal)));
            const Q before = s.q[i];
            spring(e, s.w[i], half, dt);
            s.q[i] = mul(from_rv(e), goal);
            if (half < 1e-4 && dt > 1e-5) s.w[i] = to_rv(mul(s.q[i], conj(before))) * (1 / dt);
            if (par < 0) { const V3 was = s.p; V3 d = s.p - off; spring(d, s.v, half, dt); s.p = off + d; if (half < 1e-4 && dt > 1e-5) s.v = (s.p - was) * (1 / dt); at = s.p; }
        }
        const R3 L = to_r(s.q[i]);
        if (par < 0) { r1[i] = mul(L, H); p1[i] = hp + mul(at, H); }
        else         { r1[i] = mul(L, r1[par]); p1[i] = p1[par] + mul(at, r1[par]); }
    }
    const bool fresh = !s.live;
    s.live = true;
    /* extra bones: turn and move with the body bone they hang on */
    for (int d = 1; d < kBones; ++d) {
        if (slot[d] >= 0) continue;
        const int f = follow(d); if (!f) continue;
        const int i = slot[f < 0 ? -f : f];
        R3 turn = mul(tr(r0[i]), r1[i]);
        if (f < 0) { const int par = slot[kJ[i].parent]; turn = to_r(slerp(to_q(mul(tr(r0[par]), r1[par])), to_q(turn), 0.5)); }
        float* m = B + 16 * d;
        for (int a = 0; a < 3; ++a) { const V3 x = mul(V3{ m[4 * a], m[4 * a + 1], m[4 * a + 2] }, turn); m[4 * a] = (float)x.x; m[4 * a + 1] = (float)x.y; m[4 * a + 2] = (float)x.z; }
        const V3 x = p1[i] + mul(V3{ m[12], m[13], m[14] } - p0[i], turn);
        m[12] = (float)x.x; m[13] = (float)x.y; m[14] = (float)x.z;
    }
    for (int i = 0; i < kJn; ++i) {
        float* m = B + 16 * kJ[i].bone;
        for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) m[4 * a + b] = (float)(r1[i].m[a][b] * len[i][a]);
        m[12] = (float)p1[i].x; m[13] = (float)p1[i].y; m[14] = (float)p1[i].z;
    }
    const double sunk = ground - lowest(B), goal_up = sunk > 0 ? sunk : 0;
    if (fresh) { s.up = { 0, 0, goal_up }; s.upv = { 0, 0, 0 }; }
    else { V3 d = { 0, 0, s.up.z - goal_up }; spring(d, s.upv, kLiftHalf, dt); s.up.z = goal_up + d.z; }   /* gradual: a hard limit would jerk the body */
    const float lift = (float)(s.up.z * s.soft);
    if (lift > 0.0f) for (int d = 1; d < kBones; ++d) if (slot[d] >= 0 || follow(d)) B[16 * d + 14] += lift;
    return true;
}
} // namespace roll_pose
