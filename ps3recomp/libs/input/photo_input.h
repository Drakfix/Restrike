/* photo_input.h -- Photo Mode: what the player does, and the numbers it needs (cellPad.c, infamous-recomp/photo_mode.h,
 * libs/video/rsx_ui_photo.h). Plain C, so that tests/photo_mode.c can include it.
 *
 * Who does what: the overlay (render thread) opens it with its key and draws the help; the game's main thread reads the input, moves
 * the camera and stops the world's clock, once per pad read; the renderer leaves out the HUD while it is on. */
#pragma once
#include <math.h>

enum { PHOTO_B_EXIT = 1, PHOTO_B_RESET = 2, PHOTO_B_TEXT = 4, PHOTO_B_MENU = 8, PHOTO_B_UP = 16, PHOTO_B_DOWN = 32, PHOTO_B_LEFT = 64, PHOTO_B_RIGHT = 128, PHOTO_B_DIRS = 240 };
typedef struct {
    float fwd, side, up;      /* -1..1, side: right is + */
    float look_x, look_y;     /* the stick, -1..1, right and up are + */
    float mouse_x, mouse_y;   /* the mouse, radians, right and up are + */
    float zoom;               /* -1..1, in is + */
    int fast;
    float roll;               /* -1..1, clockwise is +; left and right, from the buttons, photo_mode.h */
    unsigned buttons;         /* PHOTO_B_* held now */
} PhotoInput;

/* The camera. Places in cm, angles in radians; z is up in this game. hand: +1 or -1, which side its "side" axis points to. */
typedef struct { float at[3], yaw, pitch, roll, fov; float vel[3]; float home[3]; float hand; int speed;
    float turn[4], run; } PhotoCam;   /* how fast it turns now: yaw, pitch, roll, lens; how long it has been flying */
#define PHOTO_SPEEDS 6
#define PHOTO_RANGE 60000.0f   /* cm from where it started. The city blocks stay those around Cole (full detail for about 180 m), further out are the game's stand-ins */
#define PHOTO_FOV_MIN 10.0f
#define PHOTO_FOV_MAX 100.0f
static const float k_photo_speed[PHOTO_SPEEDS] = { 50.0f, 150.0f, 400.0f, 1000.0f, 2500.0f, 6000.0f };   /* cm/s */

static float photo_clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* forward, side, up of a camera (unit length, right angles) */
static void photo_axes(const PhotoCam* c, float f[3], float s[3], float u[3])
{
    const float cp = cosf(c->pitch), sp = sinf(c->pitch), cy = cosf(c->yaw), sy = sinf(c->yaw), cr = cosf(c->roll), sr = sinf(c->roll);
    const float l[3] = { -sy, cy, 0.0f }, t[3] = { -sp * cy, -sp * sy, cp };   /* left and up without roll */
    f[0] = cp * cy; f[1] = cp * sy; f[2] = sp;
    for (int i = 0; i < 3; i++) { u[i] = t[i] * cr - l[i] * sr; s[i] = (l[i] * cr + t[i] * sr) * c->hand; }
}
/* the camera the game has now, 4 by 4: rows forward, side, up, place. 0 = these are no camera's axes */
static int photo_from(PhotoCam* c, const float* m, float fov)
{
    const float *f = m, *s = m + 4, *u = m + 8;
    for (int r = 0; r < 4; r++) for (int i = 0; i < 3; i++) if (!(fabsf(m[4 * r + i]) < (r < 3 ? 1.01f : 1.0e7f))) return 0;
    for (int r = 0; r < 3; r++) { const float* a = m + 4 * r; if (!(fabsf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2] - 1.0f) < 0.02f)) return 0; }
    if (!(fabsf(f[0] * s[0] + f[1] * s[1] + f[2] * s[2]) < 0.02f) || !(fabsf(f[0] * u[0] + f[1] * u[1] + f[2] * u[2]) < 0.02f) || !(fov > 1.0f && fov < 170.0f)) return 0;
    /* up x forward = left */
    const float l[3] = { u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0] };
    c->hand = l[0] * s[0] + l[1] * s[1] + l[2] * s[2] < 0.0f ? -1.0f : 1.0f;
    c->pitch = asinf(photo_clamp(f[2], -1.0f, 1.0f)); c->yaw = atan2f(f[1], f[0]);
    { const float sy = sinf(c->yaw), cy = cosf(c->yaw), lz = (l[0] * -sy + l[1] * cy), uz = (u[0] * -sy + u[1] * cy); c->roll = atan2f(-uz, lz); }
    for (int i = 0; i < 3; i++) { c->at[i] = c->home[i] = m[12 + i]; c->vel[i] = 0.0f; }
    c->fov = fov; c->speed = 2; c->run = 0.0f; for (int i = 0; i < 4; i++) c->turn[i] = 0.0f;
    return 1;
}
static float photo_ease(float dt, float t) { return 1.0f - expf(-dt / t); }
/* One step of the flight, dt in real seconds. Nothing is solid for this camera. What the player does is eased in and out, so that a start, a stop
 * and a turn look like a camera's; the mouse turns it at once. Who keeps going gets faster after a moment, up to twice: the city is large. */
static void photo_move(PhotoCam* c, const PhotoInput* in, float dt)
{
    const float zoomed = c->fov / 60.0f, fine = zoomed < 1.0f ? zoomed : 1.0f;   /* slower turns when zoomed in */
    float f[3], s[3], u[3], d2 = 0.0f;
    c->turn[0] += (in->look_x * fabsf(in->look_x) * 2.4f * fine - c->turn[0]) * photo_ease(dt, 0.06f);
    c->turn[1] += (in->look_y * fabsf(in->look_y) * 1.9f * fine - c->turn[1]) * photo_ease(dt, 0.06f);
    c->yaw = remainderf(c->yaw - c->turn[0] * dt - in->mouse_x * fine, 6.28318531f);
    c->pitch = photo_clamp(c->pitch + c->turn[1] * dt + in->mouse_y * fine, -1.55f, 1.55f);
    c->turn[2] += (in->roll * 0.7f - c->turn[2]) * photo_ease(dt, 0.10f);
    c->roll = photo_clamp(c->roll + c->turn[2] * dt, -1.5708f, 1.5708f);
    if (in->roll == 0.0f && fabsf(c->roll) < 0.02f) c->roll -= c->roll * photo_ease(dt, 0.15f);   /* nearly level: level */
    c->turn[3] += (in->zoom - c->turn[3]) * photo_ease(dt, 0.12f);
    c->fov = photo_clamp(c->fov * expf(-c->turn[3] * 0.9f * dt), PHOTO_FOV_MIN, PHOTO_FOV_MAX);
    photo_axes(c, f, s, u);
    const float push = sqrtf(in->fwd * in->fwd + in->side * in->side), held = push > 0.9f || in->up > 0.9f || in->up < -0.9f;
    c->run = held ? c->run + dt : 0.0f;
    const float k = push > 0.0f ? (push < 1.0f ? push : 1.0f) * sqrtf(push < 1.0f ? push : 1.0f) / push : 0.0f;   /* a little stick is slow; a corner is not faster */
    const float pace = k_photo_speed[c->speed] * (in->fast ? 3.0f : 1.0f) * (1.0f + photo_clamp((c->run - 1.0f) / 2.0f, 0.0f, 1.0f));
    for (int i = 0; i < 3; i++) {
        const float want = ((f[i] * in->fwd - s[i] * c->hand * in->side) * k + (i == 2 ? in->up : 0.0f)) * pace;
        c->vel[i] += (want - c->vel[i]) * photo_ease(dt, fabsf(want) > fabsf(c->vel[i]) ? 0.16f : 0.11f);
        c->at[i] += c->vel[i] * dt;
        d2 += (c->at[i] - c->home[i]) * (c->at[i] - c->home[i]);
    }
    if (d2 > PHOTO_RANGE * PHOTO_RANGE) { const float q = PHOTO_RANGE / sqrtf(d2); for (int i = 0; i < 3; i++) c->at[i] = c->home[i] + (c->at[i] - c->home[i]) * q; }
}
/* the length of a step: the clock's, evened out. A frame is shown for the same time whether the main thread came by a little early or late */
static float photo_step(float* even, float dt)
{
    if (!(dt > 0.0f)) return 0.0f;
    if (dt > 0.1f) dt = 0.1f;
    *even = *even <= 0.0f || dt >= *even * 2.0f || dt <= *even * 0.5f ? dt : *even + (dt - *even) * 0.12f;
    return *even;
}

/* The filters and frames (rsx_photofx.h draws them, rsx_ui_photo.h names them): what is chosen, and the menu that changes it. */
enum { PHOTO_R_FILTER, PHOTO_R_STRENGTH, PHOTO_R_FRAME, PHOTO_R_SHAPE, PHOTO_R_BRIGHT, PHOTO_R_CONTRAST, PHOTO_R_COLOR, PHOTO_R_WARMTH, PHOTO_R_VIGNETTE, PHOTO_R_GRAIN, PHOTO_ROWS };
#define PHOTO_LOOK_FIRST { 0, 100, 0, 1, 100, 100, 100, 50, 0, 0 }
#define PHOTO_FILTERS 18   /* with "None" */
#define PHOTO_FRAMES 20
static const struct { int lo, hi, step, first; } k_photo_row[PHOTO_ROWS] = {   /* step 1: goes round, 10: per cent, stops at the ends */
    { 0, PHOTO_FILTERS - 1, 1, 0 }, { 10, 100, 10, 100 }, { 0, PHOTO_FRAMES - 1, 1, 0 }, { 1, 9, 1, 1 },
    { 50, 150, 10, 100 }, { 50, 150, 10, 100 }, { 0, 200, 10, 100 }, { 0, 100, 10, 50 }, { 0, 100, 10, 0 }, { 0, 100, 10, 0 } };
static int photo_row_step(int row, int v, int d)
{
    const int lo = k_photo_row[row].lo, hi = k_photo_row[row].hi, st = k_photo_row[row].step;
    v += d * st;
    if (st == 1) return v > hi ? lo : v < lo ? hi : v;
    return v > hi ? hi : v < lo ? lo : v;
}
typedef struct { unsigned held; unsigned long long next; } PhotoRepeat;
/* the directions that count now: a press, and again and again while it is held */
static unsigned photo_repeat(PhotoRepeat* r, unsigned dirs, unsigned long long now)
{
    dirs &= PHOTO_B_DIRS;
    const unsigned down = dirs & ~r->held; r->held = dirs;
    if (down) { r->next = now + 380; return down; }
    if (dirs && now >= r->next) { r->next = now + 110; return dirs; }
    return 0;
}
