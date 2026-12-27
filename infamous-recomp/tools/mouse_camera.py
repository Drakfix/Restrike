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
    source = source.replace(decl, 'extern "C" void ps3_pad_mouse_camera(uint32_t out_x, uint32_t out_y);\n' + decl)
    for site in ('73FEC', '856F0'):
        pattern = (rf'(        ps3_pad_rstick_read\(0x{site}u,.*\n)'
                   r'(        ctx->lr = 0x[0-9A-F]+; func_[0-9A-F]+\(ctx\);(?: DRAIN_TRAMPOLINE\(ctx\);)?)')
        source, count = re.subn(pattern,
            r'\1' + '        { const uint32_t mouse_x = ctx->gpr[4] ? (uint32_t)ctx->gpr[5] : 0;\n'
            '        const uint32_t mouse_y = ctx->gpr[4] ? (uint32_t)ctx->gpr[6] : 0;\n'
            r'\2' + '\n        if (mouse_x && mouse_y) ps3_pad_mouse_camera(mouse_x, mouse_y); }', source)
        if count != 1:
            raise ValueError(f'Expected one camera read at {site}, found {count}')
    return source


if __name__ == '__main__':
    src, dst = map(Path, sys.argv[1:])
    dst.write_text(hook(src.read_text(encoding='latin1')), encoding='latin1')
