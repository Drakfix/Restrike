#ifndef RSX_PARTICLE_RESOLUTION_H
#define RSX_PARTICLE_RESOLUTION_H
/* The game's fire and smoke target (FIRE_RES). Guest texture coordinates and
 * pitches stay in guest units; only GPU attachments/viewports are enlarged. */
/* 1 = the size is final */
static int rsx_particle_size(unsigned* w, unsigned* h, int mode, unsigned display_w, unsigned display_h,
                              unsigned render_w, unsigned render_h)
{
    if (!mode || *w != 512 || *h != 288 || display_w != 1280 || display_h != 720) return 0;
    if (mode == 2) { *w = display_w; *h = display_h; return 0; }   /* the scene's size: res_scale_dims does the rest */
    if (render_h <= display_h) return 0;
    *w = (512u * render_w / display_w + 1u) & ~1u; *h = (288u * render_h / display_h + 1u) & ~1u;
    return 1;
}
#endif
