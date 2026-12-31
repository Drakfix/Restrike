"""Exercise the camera pass without a game dump: the camera reads from both patch sets, the code around them in short."""
from pathlib import Path
import re
import sys
import unittest

PORT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PORT / 'tools'))
from mouse_camera import hook

FLOAT = '{{ uint32_t tmp = vm_read32({}); float ftmp; memcpy(&ftmp, &tmp, 4); ctx->fpr[{}] = ftmp; }}'
# the lines the pass looks for; %s = the camera read of the patch
ORBIT = '''
void func_00073AB8(ppu_context* ctx) {
        ''' + FLOAT.format('ctx->gpr[24] + 0x18', 0) + '''
        { double a = ctx->fpr[0]; double b = ctx->fpr[31]; ctx->cr = 4; }
        ctx->gpr[26] = vm_read32(ctx->gpr[1] + 0x730);
        if ((!((ctx->cr >> 0) & 4))) goto loc_00075658;
%s
        { float a[4],b[4],c[4],d[4]; ppu_vldf4(&ctx->vr[26],a); ppu_vldf4(&ctx->vr[27],b); ppu_vldf4(&ctx->vr[2],c); ppu_vstf4(&ctx->vr[2],d); }
        ctx->lr = 0x000740EC; func_0006D9A0(ctx); DRAIN_TRAMPOLINE(ctx);
}
'''
AIM = '''
void func_00085440(ppu_context* ctx) {
%s
        switch ((uint32_t)ctx->ctr) { case 0x00085878u: goto loc_00085878;case 0x00085EF0u: goto loc_00085EF0; }
loc_00085878:
        ''' + FLOAT.format('ctx->gpr[30] + -0x7F18', 0) + '''
        { double a = ctx->fpr[25]; double b = ctx->fpr[0]; ctx->cr = 8; }
        if (((ctx->cr >> 0) & 8)) goto loc_00085A80;
        { int64_t a = (int32_t)ctx->gpr[10]; int64_t b = (int64_t)1; ctx->cr = 2; }
loc_00085EF0:
        ''' + FLOAT.format('ctx->gpr[30] + -0x7F18', 0) + '''
        { double a = ctx->fpr[25]; double b = ctx->fpr[0]; ctx->cr = 8; }
        if (((ctx->cr >> 0) & 8)) goto loc_00085A80;
        ctx->gpr[9] = 0;
}
'''
PLACE = '''
void func_00072E30(ppu_context* ctx) {
        g(9) = vm_read32(g(28) + 0x930);
        g(9) = vm_read32(g(31) + 0x298) + vm_read32(g(31) + 0x29C) + vm_read32(g(31) + 0x1B0);
        g(0) = (uint64_t)ppc_rlwinm((uint32_t)g(24), 0, 24, 31);
        { int64_t a = (int32_t)g(0); int64_t b = (int64_t)0; CR = 2; }
        if ((!((CR >> 0) & 2))) goto loc_000738C4;
        ctx->lr = 0x00073160; func_0020D168(ctx);
loc_000738C4:
        ppu_vstf4(&ctx->vr[2],d);
        ctx->lr = 0x000738DC; func_000700E8(ctx); DRAIN_TRAMPOLINE(ctx);
        g(9) = vm_read32(g(1) + 0x7FC);
}
'''


def camera_lines(version):
    patch = PORT.parent / 'installer' / version / 'infamous-recomp/recompiled/ppu_recomp_000.cpp.patch'
    lines = patch.read_text(encoding='latin1').splitlines()
    result = {}
    for i, line in enumerate(lines):
        if line.startswith('+') and 'ps3_pad_rstick_read(' in line:
            if 'ctx->' not in line:
                result['decl'] = line[1:]
            else:
                result['0x73FECu' if '0x73FECu' in line else '0x856F0u'] = line[1:] + '\n' + lines[i + 1][1:]
    return result


def style(text, cached):
    """The build keeps the registers of most functions in locals (rc_g24); a build without that leaves ctx->gpr[24]."""
    for n in (0, 1, 9, 24, 28, 31):
        text = text.replace(f'g({n})', f'rc_g{n}' if cached else f'ctx->gpr[{n}]')
    return text.replace('CR', 'rc_cr' if cached else 'ctx->cr')


def source(version='base-patches', cached=True, place=PLACE):
    line = camera_lines(version)
    return line['decl'] + '\n' + style(place, cached) + ORBIT % line['0x73FECu'] + AIM % line['0x856F0u']


class CameraTest(unittest.TestCase):
    def test_all_hooks(self):
        for version in ('base-patches', 'versions/NPUA80480'):
            for cached in (True, False):
                for drain in (True, False):
                    with self.subTest(version=version, cached=cached, drain=drain):
                        text = source(version, cached)
                        if not drain:
                            text = text.replace(' DRAIN_TRAMPOLINE(ctx);', '')
                        out = hook(text)
                        self.assertEqual(out.count('if (mouse_x && mouse_y) ps3_pad_mouse_camera(mouse_ctrl, mouse_x, mouse_y, 0);'), 1)
                        self.assertEqual(out.count('if (mouse_x && mouse_y) ps3_pad_mouse_camera(mouse_ctrl, mouse_x, mouse_y, 1);'), 1)
                        self.assertEqual(out.count('ctx->gpr[4] ? (uint32_t)ctx->gpr[5] : 0'), 2)
                        self.assertEqual(out.count('ctx->gpr[4] ? (uint32_t)ctx->gpr[6] : 0'), 2)
                        self.assertIn('if (!mouse && (!((ctx->cr >> 0) & 4))) goto loc_00075658; }', out)
                        self.assertIn('ps3_pad_mouse_orbit_turn((uint32_t)ctx->gpr[27], angles); ppu_vstf4(&ctx->vr[2], angles); }\n'
                                      '        ctx->lr = 0x000740EC; func_0006D9A0(ctx);', out)
                        cr = 'rc_cr' if cached else 'ctx->cr'
                        self.assertIn(f'if (ps3_pad_mouse_free() || (!(({cr} >> 0) & 2))) goto loc_000738C4;', out)
                        cam, cut = ('rc_g28', 'rc_g24') if cached else ('ctx->gpr[28]', 'ctx->gpr[24]')
                        self.assertRegex(out, r'func_000700E8\(ctx\);.*\n        \{ float place\[4\]; .*' + re.escape(
                            f'ps3_pad_mouse_orbit_distance((uint32_t){cam}, place, ({cut} & 0xFF) != 0);'))
                        self.assertEqual(out.count('ps3_pad_mouse_orbit_distance((uint32_t)'), 1)
                        # each camera's own controller goes along: an empty one while the story has taken the controls away
                        self.assertIn('ps3_pad_mouse_orbit((uint32_t)ctx->gpr[27], (uint32_t)ctx->gpr[24]);', out)
                        self.assertEqual(out.count('const uint32_t mouse_ctrl = (uint32_t)ctx->gpr[3];'), 2)
                        self.assertIn('loc_00085878:\n        if ((uint32_t)ctx->gpr[23] == 1u && ps3_pad_mouse_aim(', out)
                        self.assertEqual(out.count('ps3_pad_mouse_aim((uint32_t)ctx->gpr[31]'), 1)
                        self.assertIn('ctx->fpr[26])) goto loc_00085A80;\n', out)
                        self.assertEqual(out.count('DRAIN_TRAMPOLINE'), text.count('DRAIN_TRAMPOLINE'))
                        # nothing of the game's own code is lost
                        for line in text.splitlines():
                            if 'goto loc_00075658' not in line and 'goto loc_000738C4' not in line:
                                self.assertIn(line, out)
                        with self.assertRaises(ValueError):
                            hook(out)

    def test_missing_code_is_an_error(self):
        good = source()
        for a, b in (('0x73FECu', '0x0u'), ('0x856F0u', '0x0u'), ('+ 0x18)', '+ 0x1C)'), ('&ctx->vr[26],a', '&ctx->vr[25],a'),
                     ('+ 0x930)', '+ 0x934)'), ('ctx->fpr[25]', 'ctx->fpr[24]')):
            with self.subTest(gone=a), self.assertRaises(ValueError):
                self.assertIn(a, good)
                hook(good.replace(a, b))
        with self.assertRaises(ValueError):
            hook(source(place=PLACE + PLACE.replace('72E30', '72E34')))


if __name__ == '__main__':
    unittest.main()
