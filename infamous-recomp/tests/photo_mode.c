/* Standalone test of Photo Mode's camera and its controller shortcut: cc tests/photo_mode.c -lm -o photo_mode_test (tools/tests/test_photo_mode.py) */
#undef NDEBUG
#include "../../ps3recomp/libs/input/photo_input.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>
typedef uint16_t u16;
enum { CELL_PAD_CTRL_SELECT = 1, CELL_PAD_CTRL_TRIANGLE = 0x1000, CELL_PAD_CTRL_CIRCLE = 0x2000, CELL_PAD_CTRL_CROSS = 0x4000, CELL_PAD_CTRL_SQUARE = 0x8000 };
#include "../../ps3recomp/libs/input/pad_chord.h"

static int near_(float a, float b, float e) { return fabsf(a - b) < e; }
static float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

int main(void)
{
    /* a camera is read and written back the same, whichever way its side axis points and however it is tilted */
    for (int h = -1; h <= 1; h += 2) for (float yaw = -3.0f; yaw < 3.1f; yaw += 0.5f) for (float pitch = -1.4f; pitch < 1.5f; pitch += 0.35f) for (float roll = -1.0f; roll < 1.1f; roll += 0.5f) {
        PhotoCam a, b; float m[4][4] = { { 0 } }; memset(&a, 0, sizeof a);
        a.yaw = yaw; a.pitch = pitch; a.roll = roll; a.hand = (float)h; a.fov = 60; m[3][0] = 100; m[3][1] = -2000; m[3][2] = 300; m[3][3] = 1;
        photo_axes(&a, m[0], m[1], m[2]);
        assert(near_(dot(m[0], m[1]), 0, 1e-5f) && near_(dot(m[0], m[2]), 0, 1e-5f) && near_(dot(m[1], m[2]), 0, 1e-5f) && near_(dot(m[2], m[2]), 1, 1e-5f));
        assert(photo_from(&b, (const float (*)[4])m, 60));
        assert(b.hand == (float)h && near_(b.yaw, yaw, 1e-3f) && near_(b.pitch, pitch, 1e-3f) && near_(b.roll, roll, 2e-3f) && b.at[1] == -2000);
        float n[3][3]; photo_axes(&b, n[0], n[1], n[2]);
        for (int r = 0; r < 3; r++) for (int i = 0; i < 3; i++) assert(near_(n[r][i], m[r][i], 2e-3f));
    }
    /* something that is no camera is refused */
    { PhotoCam c; float z[4][4] = { { 0 } }; assert(!photo_from(&c, (const float (*)[4])z, 60));
      float i[4][4] = { { 1 }, { 0, 1 }, { 0, 0, 1 }, { NAN, 0, 0, 1 } }; assert(!photo_from(&c, (const float (*)[4])i, 60)); i[3][0] = 0; assert(photo_from(&c, (const float (*)[4])i, 60) && !photo_from(&c, (const float (*)[4])i, 0)); }
    /* looking along +x: forward goes there, right is -y, up is +z; it eases in and stays in reach */
    for (int h = -1; h <= 1; h += 2) {
        PhotoCam c; PhotoInput in; memset(&in, 0, sizeof in); float m[4][4] = { { 1 }, { 0, (float)h }, { 0, 0, 1 }, { 0, 0, 0, 1 } };
        assert(photo_from(&c, (const float (*)[4])m, 60) && c.hand == (float)h);
        in.fwd = 1; for (int i = 0; i < 60; i++) photo_move(&c, &in, 1 / 60.0f);
        assert(c.at[0] > 310 && c.at[0] < 400 && near_(c.at[1], 0, 0.01f) && near_(c.at[2], 0, 0.01f));
        in.fwd = 0; in.side = 1; for (int i = 0; i < 60; i++) photo_move(&c, &in, 1 / 60.0f);
        assert(c.at[1] < -300);
        in.side = 0; in.up = 1; for (int i = 0; i < 60; i++) photo_move(&c, &in, 1 / 60.0f);
        assert(c.at[2] > 300);
        in.fast = 1; c.speed = PHOTO_SPEEDS - 1; for (int i = 0; i < 1800; i++) photo_move(&c, &in, 1 / 60.0f);
        assert(sqrtf(dot(c.at, c.at)) > PHOTO_RANGE * 0.99f && sqrtf(dot(c.at, c.at)) < PHOTO_RANGE * 1.001f);
        memset(&in, 0, sizeof in); const float y0 = c.yaw; in.look_x = 1; photo_move(&c, &in, 0.1f); assert(c.yaw < y0);   /* right */
        in.look_x = 0; in.look_y = 1; for (int i = 0; i < 200; i++) photo_move(&c, &in, 0.05f); assert(c.pitch > 1.5f && c.pitch < 1.5708f);
        in.look_y = 0; in.zoom = 1; for (int i = 0; i < 200; i++) photo_move(&c, &in, 0.05f); assert(c.fov == PHOTO_FOV_MIN);
        in.zoom = -1; for (int i = 0; i < 200; i++) photo_move(&c, &in, 0.05f); assert(c.fov == PHOTO_FOV_MAX);
    }
    /* let go, it comes to rest soon and stays there; the same way at 30 and at 144 frames a second; a corner of the stick is not faster */
    { float way[2]; for (int q = 0; q < 2; q++) { const float dt = q ? 1 / 144.0f : 1 / 30.0f; PhotoCam c; PhotoInput in; memset(&in, 0, sizeof in); float m[4][4] = { { 1 }, { 0, 1 }, { 0, 0, 1 }, { 0, 0, 0, 1 } };
        photo_from(&c, (const float (*)[4])m, 60); in.fwd = 1; for (float t = 0; t < 0.999f; t += dt) photo_move(&c, &in, dt); way[q] = c.at[0];
        in.fwd = 0; for (float t = 0; t < 1; t += dt) photo_move(&c, &in, dt); const float x = c.at[0]; assert(x - way[q] < 60); photo_move(&c, &in, dt); assert(near_(c.at[0], x, 0.05f)); }
      assert(near_(way[0], way[1], 16.0f));
      PhotoCam c; PhotoInput in; memset(&in, 0, sizeof in); float m[4][4] = { { 1 }, { 0, 1 }, { 0, 0, 1 }, { 0, 0, 0, 1 } }; photo_from(&c, (const float (*)[4])m, 60);
      in.fwd = in.side = 1; for (int i = 0; i < 60; i++) photo_move(&c, &in, 1 / 60.0f); assert(near_(sqrtf(dot(c.at, c.at)), way[1], 12.0f)); }
    /* steps of 6, 7 and 8 ms become nearly equal ones, without losing time; a slow frame counts in full */
    { float e = 0, sum = 0, lo = 1, hi = 0; for (int i = 0; i < 600; i++) { const float d = photo_step(&e, (6 + i % 3) * 0.001f); sum += d; if (i > 60) { if (d < lo) lo = d; if (d > hi) hi = d; } }
      assert(near_(sum, 4.2f, 0.02f) && hi - lo < 0.0003f && near_(photo_step(&e, 0.05f), 0.05f, 1e-6f) && photo_step(&e, 3.0f) == 0.1f && photo_step(&e, 0) == 0); }
    /* View + A opens it and the game sees neither button; the other shortcuts are as before */
    { const u16 f[4] = { CELL_PAD_CTRL_CROSS, CELL_PAD_CTRL_TRIANGLE, CELL_PAD_CTRL_SQUARE, CELL_PAD_CTRL_CIRCLE }; const int want[4] = { PAD_CH_PHOTO, PAD_CH_MENU, PAD_CH_CHEATS, PAD_CH_FPS };
      for (int i = 0; i < 4; i++) { PadChord c; int req = 0; memset(&c, 0, sizeof c);
        assert(!pad_chord_step(&c, CELL_PAD_CTRL_SELECT, 1000, &req) && !req);
        assert(!pad_chord_step(&c, (u16)(CELL_PAD_CTRL_SELECT | f[i]), 1100, &req) && req == want[i]); req = 0;
        assert(!pad_chord_step(&c, f[i], 1200, &req) && !pad_chord_step(&c, 0, 1300, &req) && !req);
        assert(pad_chord_step(&c, f[i], 1400, &req) == f[i] && !req); } }
    /* the menu of filters and frames: names go round, per cent stop at the ends, a held direction repeats */
    for (int r = 0; r < PHOTO_ROWS; r++) { int v = k_photo_row[r].first; for (int i = 0; i < 100; i++) { v = photo_row_step(r, v, i % 7 ? 1 : -1); assert(v >= k_photo_row[r].lo && v <= k_photo_row[r].hi); } }
    assert(photo_row_step(PHOTO_R_FILTER, 0, -1) == PHOTO_FILTERS - 1 && photo_row_step(PHOTO_R_FRAME, PHOTO_FRAMES - 1, 1) == 0);
    assert(photo_row_step(PHOTO_R_STRENGTH, 100, 1) == 100 && photo_row_step(PHOTO_R_STRENGTH, 10, -1) == 10 && photo_row_step(PHOTO_R_GRAIN, 0, 1) == 10);
    { PhotoRepeat q = { 0, 0 }; assert(photo_repeat(&q, PHOTO_B_LEFT, 1000) == PHOTO_B_LEFT && !photo_repeat(&q, PHOTO_B_LEFT, 1300) && photo_repeat(&q, PHOTO_B_LEFT, 1400) == PHOTO_B_LEFT);
      assert(!photo_repeat(&q, PHOTO_B_LEFT, 1450) && !photo_repeat(&q, PHOTO_B_EXIT, 1500) && photo_repeat(&q, PHOTO_B_LEFT, 1510) == PHOTO_B_LEFT); }
    return 0;
}
