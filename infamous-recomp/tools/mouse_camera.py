"""Hook the two camera reads in a build copy, leaving the verified lift intact."""
from pathlib import Path
import re
import sys


def hook(source):
    # The disc and PSN builds use different addresses but the same v236 markers.
    # Save r4/r5 before the getter can clobber them. Keep its other outputs and
    # side effects, then replace only the two camera-local floats for mouse input.
    decl = 'extern "C" void ps3_pad_rstick_read('
    if source.count(decl) != 1 or 'ps3_pad_mouse_camera(' in source:
        raise ValueError('Expected the original camera hooks in ppu_recomp_000.cpp')
    source = source.replace(decl, 'extern "C" void ps3_pad_mouse_camera(uint32_t out_x, uint32_t out_y, int aim);\n' + decl)
    for site, aim in (('73FEC', 0), ('856F0', 1)):
        pattern = (rf'(        ps3_pad_rstick_read\(0x{site}u,.*\n)'
                   r'(        ctx->lr = 0x[0-9A-F]+; func_[0-9A-F]+\(ctx\);(?: DRAIN_TRAMPOLINE\(ctx\);)?)')
        source, count = re.subn(pattern,
            r'\1' + '        { const uint32_t mouse_x = ctx->gpr[4] ? (uint32_t)ctx->gpr[5] : 0;\n'
            '        const uint32_t mouse_y = ctx->gpr[4] ? (uint32_t)ctx->gpr[6] : 0;\n'
            r'\2' + f'\n        if (mouse_x && mouse_y) ps3_pad_mouse_camera(mouse_x, mouse_y, {aim}); }}', source)
        if count != 1:
            raise ValueError(f'Expected one camera read at {site}, found {count}')
    # Aiming camera (loc_00085A0C): bypass yaw/pitch velocity ramps (cam+0x250 / +0x254)
    # when raw mouse turn is active so aiming stops immediately with no momentum.
    if 'vm_write32(ctx->gpr[31] + 0x250, tmp);' in source:
        aim_pat = (
            r'(        ctx->fpr\[2\] = ctx->fpr\[27\];\n'
            r'        ctx->gpr\[9\] = \(int64_t\)\(int32_t\)\(0\);\n'
            r'        \{ uint32_t tmp = vm_read32\(ctx->gpr\[22\] \+ 0x18\); float ftmp; memcpy\(&ftmp, &tmp, 4\); ctx->fpr\[3\] = ftmp; \}\n)'
            r'(        ctx->lr = 0x[0-9A-F]+; func_[0-9A-F]+\(ctx\);(?: DRAIN_TRAMPOLINE\(ctx\);)?)'
            r'(\n        /\* nop \*/;\n'
            r'        ctx->fpr\[2\] = ctx->fpr\[31\];\n'
            r'        [^\n]+\n'
            r'        \{ float ftmp = \(float\)ctx->fpr\[1\]; uint32_t tmp; memcpy\(&tmp, &ftmp, 4\); vm_write32\(ctx->gpr\[31\] \+ 0x250, tmp\); \}\n'
            r'        ctx->gpr\[9\] = \(int64_t\)\(int32_t\)\(0\);\n'
            r'        \{ uint32_t tmp = vm_read32\(ctx->gpr\[22\] \+ 0x18\); float ftmp; memcpy\(&ftmp, &tmp, 4\); ctx->fpr\[3\] = ftmp; \}\n'
            r'        \{ uint32_t tmp = vm_read32\(ctx->gpr\[31\] \+ 0x254\); float ftmp; memcpy\(&ftmp, &tmp, 4\); ctx->fpr\[1\] = ftmp; \}\n)'
            r'(        ctx->lr = 0x[0-9A-F]+; func_[0-9A-F]+\(ctx\);(?: DRAIN_TRAMPOLINE\(ctx\);)?)'
        )
        source, count = re.subn(
            aim_pat,
            r'\1        if (ps3_pad_mouse_raw_turn()) { ctx->fpr[1] = ctx->fpr[2]; } else { \2 }'
            r'\3        if (ps3_pad_mouse_raw_turn()) { ctx->fpr[1] = ctx->fpr[2]; } else { \4 }',
            source,
        )
        if count != 1:
            raise ValueError(f'Expected one aiming camera velocity ramp block, found {count}')
    return source


if __name__ == '__main__':
    src, dst = map(Path, sys.argv[1:])
    dst.write_text(hook(src.read_text(encoding='latin1')), encoding='latin1')
