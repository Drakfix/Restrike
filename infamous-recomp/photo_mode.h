/* photo_mode.h (part of trainer.cpp) -- Photo Mode: the world stands still and the camera is the player's.
 *
 * The world. The clock at 0x7BC650 multiplies 16 factors (+0x34..) into the world's speed (+0x10, func_00078558). The main loop
 * (func_00192C90) leaves out everything that moves when the world's step (+8) is 0, and goes on drawing and reading the pad: that is
 * how the pause menu stops the game, too. Factor 9 is not used by the game (it sets 0, 2, 3, 4, 6 and 10 to 15), so it is ours: 0 while this is on.
 * The speeds of the interface (factors 0 to 4) are not touched.
 *
 * The camera. func_00334D18(camera, matrix) is what both of the game's cameras call: rows forward, side, up, place to +0x70, then the
 * view is worked out. func_00332740(camera, angle) sets the lens: the height of the view in radians, kept at +0x294. The camera that follows Cole
 * goes on setting them in every frame, also with the world at rest (func_003248E0, the last thing before a frame is drawn). So ours is put in right
 * behind that and only for the drawing (ps3_pipe_ph 1), and the game's own is put back before anything is updated by it (9): the city, the people
 * and the missions never see where we are.
 *
 * Filters and frames. The menu (Cross or Tab) is moved here and drawn in rsx_ui_photo.h; rsx_photofx.h puts the choice over the picture.
 * It stays until the game is closed.
 *
 * It changes nothing in the game, so trophies stay on. PHOTO_KEY=off (or 0) = without it. */
#pragma once
#include "../ps3recomp/libs/input/photo_input.h"
#include <chrono>

extern "C" {
extern volatile int g_photo_on, g_photo_req, g_photo_text, g_photo_speed, g_photo_menu, g_photo_row, g_photo_look[]; extern volatile float g_photo_fov;   /* rsx_ui_photo.h */
extern volatile int g_fs_cutscene_open;
extern void (*volatile g_pipe_ph_fn)(int ph);   /* cellSpurs.c: photo_phase below */
int ps3_pad_photo_read(PhotoInput* in);   /* cellPad.c; 0 = the window is not in front */
}

namespace {
constexpr uint32_t kPhClock = 0x007BC650u, kPhFactor = kPhClock + 0x34u + 4u * 9u, kPhStep = kPhClock + 8u;
constexpr float kPhDeg = 57.2957795f;
/* The camera the picture is made with: the first of the game's list of them (next at +0x2E4). It is what func_0007A2B0 gives to the cameras that
 * follow Cole. The matrix at 0x8F8ED0 is only a copy of its place for the effects. */
constexpr uint32_t kPhCamPtr = 0x00914DBCu, kPhMat = 0x70u, kPhFov = 0x294u;
uint32_t s_ph_cam; bool s_ph_ours;   /* our view is in the camera now */
PhotoCam s_ph; uint32_t s_ph_was[16]; float s_ph_fov; unsigned s_ph_held; double s_ph_t; float s_ph_even; PhotoRepeat s_ph_rep;

#ifndef PH_NOW   /* seconds; whole milliseconds would make steps of 6, 7 and 8 ms out of a steady 7 */
#define PH_NOW() (std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count())
#endif
void ph_call(void (*fn)(ppu_context*), uint32_t a3, uint32_t a4, float f1)   /* as guest_call1 */
{
    ppu_context* caller = g_active_ctx;
    if (!caller) return;
    ppu_context ctx; std::memcpy(&ctx, caller, sizeof ctx);
    ctx.gpr[1] = ((uint32_t)caller->gpr[1] - 0x4000u) & ~0xFu; ctx.gpr[2] = kTitleToc; ctx.gpr[3] = a3; ctx.gpr[4] = a4; ctx.fpr[1] = f1;
    ctx.lr = 0; ctx.reserve_valid = 0;
    void (*saved)(void*) = g_trampoline_fn; g_trampoline_fn = 0; g_active_ctx = &ctx;
    fn(&ctx);
    while (g_trampoline_fn) { void (*tf)(void*) = g_trampoline_fn; g_trampoline_fn = 0; tf(&ctx); }
    g_active_ctx = caller; g_trampoline_fn = saved;
}
bool ph_cam_ok()   /* the main camera is there: its methods for the lens (+0x58) and the view (+0x5C) are */
{
    const uint32_t cam = vm_read32(kPhCamPtr);
    if (!(heap_ptr(cam) || data_ptr(cam)) || (g_photo_on && cam != s_ph_cam)) return false;
    s_ph_cam = cam;
    const uint32_t vt = vm_read32(cam);
    return vtable_ok(vt) && vtable_ok(vm_read32(vt + 0x58u)) && vtable_ok(vm_read32(vt + 0x5Cu));
}
void ph_world(float speed) { wrf(kPhFactor, speed); ph_call(func_00078558, kPhClock, 0, 0.0f); }
void ph_show()
{
    float r[3][3]; photo_axes(&s_ph, r[0], r[1], r[2]);
    const uint32_t m = s_ph_cam + kPhMat;
    for (uint32_t i = 0; i < 3; i++) { for (uint32_t k = 0; k < 3; k++) wrf(m + 16 * i + 4 * k, r[i][k]); wrf(m + 48 + 4 * i, s_ph.at[i]); }
    ph_call(func_00334D18, s_ph_cam, m, 0.0f);
    ph_call(func_00332740, s_ph_cam, 0, s_ph.fov / kPhDeg);   /* does nothing where it is the same */
    g_photo_fov = s_ph.fov; g_photo_speed = s_ph.speed;
}
const char* ph_open()   /* null = open now, else why not */
{
    if (!player_object()) return "Cole is not loaded";
    if (g_fs_cutscene_open) return "a film is running";
    if (!(rdf(kPhStep) > 0.0f)) return "the game is paused";
    if (rdf(kPhFactor) != 1.0f) return "the world's speed is not as expected";
    if (!ph_cam_ok()) { std::fprintf(stderr, "[PHOTO] camera 0x%08X\n", vm_read32(kPhCamPtr)); return "no camera"; }
    float m[16];
    for (uint32_t i = 0; i < 16; i++) { s_ph_was[i] = vm_read32(s_ph_cam + kPhMat + 4 * i); std::memcpy(&m[i], &s_ph_was[i], 4); }
    s_ph_fov = rdf(s_ph_cam + kPhFov);
    if (!photo_from(&s_ph, m, s_ph_fov * kPhDeg)) {
        std::fprintf(stderr, "[PHOTO] camera 0x%08X, lens %.3f, rows", s_ph_cam, s_ph_fov); for (float x : m) std::fprintf(stderr, " %.3f", x); std::fprintf(stderr, "\n");
        return "the camera is not as expected";
    }
    PhotoInput in; ps3_pad_photo_read(&in);   /* what is held now does not count, and the mouse starts here */
    s_ph_held = ~0u; s_ph_t = PH_NOW(); s_ph_even = 0.0f; s_ph_rep.held = PHOTO_B_DIRS; g_photo_menu = 0;
    ph_world(0.0f); g_photo_text = 1; g_photo_fov = s_ph.fov; g_photo_speed = s_ph.speed; g_photo_on = 1;
    return nullptr;
}
void ph_back()   /* the game's own view */
{
    if (!s_ph_ours) return;
    s_ph_ours = false;
    if (!ph_cam_ok()) return;
    for (uint32_t i = 0; i < 16; i++) vm_write32(s_ph_cam + kPhMat + 4 * i, s_ph_was[i]);
    ph_call(func_00334D18, s_ph_cam, s_ph_cam + kPhMat, 0.0f);
    ph_call(func_00332740, s_ph_cam, 0, s_ph_fov);
}
void photo_phase(int ph)   /* main thread, ps3_pipe_ph */
{
    if (ph == 9) ph_back();
    if (ph != 1 || !g_photo_on || s_ph_ours || !ph_cam_ok()) return;
    for (uint32_t i = 0; i < 16; i++) s_ph_was[i] = vm_read32(s_ph_cam + kPhMat + 4 * i);
    s_ph_fov = rdf(s_ph_cam + kPhFov); s_ph_ours = true;
    ph_show();
}
void ph_close(const char* why)
{
    ph_back();
    ph_world(1.0f);
    g_photo_on = 0;
    std::fprintf(stderr, "[PHOTO] closed (%s), %.1f m from where it was opened\n", why, std::sqrt((s_ph.at[0] - s_ph.home[0]) * (s_ph.at[0] - s_ph.home[0]) + (s_ph.at[1] - s_ph.home[1]) * (s_ph.at[1] - s_ph.home[1]) + (s_ph.at[2] - s_ph.home[2]) * (s_ph.at[2] - s_ph.home[2])) * 0.01f);
}
void photo_tick()   /* main thread, once per pad read */
{
    const int req = g_photo_req; g_photo_req = 0;
    if (!g_photo_on) {
        if (req) { const char* no = ph_open(); std::fprintf(stderr, no ? "[PHOTO] not now: %s\n" : "[PHOTO] open\n", no); }
        return;
    }
    if (req) { ph_close("key"); return; }
    if (g_fs_cutscene_open || !player_object() || !ph_cam_ok()) { ph_close("the scene ended"); return; }
    const double t = PH_NOW(); const float dt = photo_step(&s_ph_even, (float)(t - s_ph_t)); s_ph_t = t;
    PhotoInput in;
    if (!ps3_pad_photo_read(&in)) { s_ph_held = ~0u; s_ph_rep.held = PHOTO_B_DIRS; return; }
    if (s_ph_held == ~0u) s_ph_held = in.buttons;
    const unsigned down = in.buttons & ~s_ph_held; s_ph_held = in.buttons;
    const bool menu = g_photo_menu && g_photo_text;
    if (down & PHOTO_B_EXIT) { if (!menu) { ph_close("button"); return; } g_photo_menu = 0; }
    if (down & PHOTO_B_TEXT) g_photo_text = !g_photo_text;
    if (down & PHOTO_B_MENU) { g_photo_menu = !menu; g_photo_text = 1; }
    const unsigned dirs = photo_repeat(&s_ph_rep, in.buttons, (unsigned long long)(t * 1000.0));
    if (menu) {
        if (dirs & PHOTO_B_UP) g_photo_row = (g_photo_row + PHOTO_ROWS - 1) % PHOTO_ROWS;
        if (dirs & PHOTO_B_DOWN) g_photo_row = (g_photo_row + 1) % PHOTO_ROWS;
        const int d = ((dirs & PHOTO_B_RIGHT) != 0) - ((dirs & PHOTO_B_LEFT) != 0), row = g_photo_row;
        if (d) g_photo_look[row] = photo_row_step(row, g_photo_look[row], d);
        if (down & PHOTO_B_RESET) for (int i = 0; i < PHOTO_ROWS; i++) g_photo_look[i] = k_photo_row[i].first;
    } else {
        if ((down & PHOTO_B_UP) && s_ph.speed < PHOTO_SPEEDS - 1) s_ph.speed++;
        if ((down & PHOTO_B_DOWN) && s_ph.speed > 0) s_ph.speed--;
        in.roll = (float)((in.buttons & PHOTO_B_RIGHT) != 0) - (float)((in.buttons & PHOTO_B_LEFT) != 0);
    }
    if ((down & PHOTO_B_RESET) && !menu) { float m[16]; const int sp = s_ph.speed; std::memcpy(m, s_ph_was, sizeof m); photo_from(&s_ph, m, s_ph_fov * kPhDeg); s_ph.speed = sp; }
    photo_move(&s_ph, &in, dt);
}
} // namespace
