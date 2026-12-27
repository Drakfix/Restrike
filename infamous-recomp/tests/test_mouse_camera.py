"""Exercise the camera pass against both patch sets without a game dump."""
from pathlib import Path
import sys
import unittest

PORT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PORT / 'tools'))
from mouse_camera import hook


def camera_lines(version):
    patch = PORT.parent / 'installer' / version / 'infamous-recomp/recompiled/ppu_recomp_000.cpp.patch'
    lines = patch.read_text(encoding='latin1').splitlines()
    result = []
    for i, line in enumerate(lines):
        if line.startswith('+') and 'ps3_pad_rstick_read(' in line:
            result.append(line[1:])
            if 'ctx->' in line:
                result.append(lines[i + 1][1:])
    return '\n'.join(result) + '\n'


class CameraTest(unittest.TestCase):
    def test_sites(self):
        for version in ('base-patches', 'versions/NPUA80480'):
            with self.subTest(version=version):
                source = camera_lines(version)
                for text in (source, source.replace(' DRAIN_TRAMPOLINE(ctx);', '')):
                    out = hook(text)
                    self.assertEqual(out.count('if (mouse_x && mouse_y) ps3_pad_mouse_camera(mouse_x, mouse_y, 0);'), 1)
                    self.assertEqual(out.count('if (mouse_x && mouse_y) ps3_pad_mouse_camera(mouse_x, mouse_y, 1);'), 1)
                    self.assertEqual(out.count('ctx->gpr[4] ? (uint32_t)ctx->gpr[5] : 0'), 2)
                    self.assertEqual(out.count('ctx->gpr[4] ? (uint32_t)ctx->gpr[6] : 0'), 2)
                    self.assertEqual(out.count('DRAIN_TRAMPOLINE'), text.count('DRAIN_TRAMPOLINE'))
                    with self.assertRaises(ValueError):
                        hook(out)
                with self.assertRaises(ValueError):
                    hook(source.replace('0x73FECu', '0x0u'))

    def test_aim_ramp_bypass(self):
        source = camera_lines('base-patches') + (
            '        ctx->fpr[2] = ctx->fpr[27];\n'
            '        ctx->gpr[9] = (int64_t)(int32_t)(0);\n'
            '        { uint32_t tmp = vm_read32(ctx->gpr[22] + 0x18); float ftmp; memcpy(&ftmp, &tmp, 4); ctx->fpr[3] = ftmp; }\n'
            '        ctx->lr = 0x00085A1C; func_00388738(ctx); DRAIN_TRAMPOLINE(ctx);\n'
            '        /* nop */;\n'
            '        ctx->fpr[2] = ctx->fpr[31];\n'
            '        { uint64_t* d = (uint64_t*)&ctx->vr[2]; }\n'
            '        { float ftmp = (float)ctx->fpr[1]; uint32_t tmp; memcpy(&tmp, &ftmp, 4); vm_write32(ctx->gpr[31] + 0x250, tmp); }\n'
            '        ctx->gpr[9] = (int64_t)(int32_t)(0);\n'
            '        { uint32_t tmp = vm_read32(ctx->gpr[22] + 0x18); float ftmp; memcpy(&ftmp, &tmp, 4); ctx->fpr[3] = ftmp; }\n'
            '        { uint32_t tmp = vm_read32(ctx->gpr[31] + 0x254); float ftmp; memcpy(&ftmp, &tmp, 4); ctx->fpr[1] = ftmp; }\n'
            '        ctx->lr = 0x00085A3C; func_00388738(ctx); DRAIN_TRAMPOLINE(ctx);\n'
        )
        out = hook(source)
        self.assertEqual(out.count('if (ps3_pad_mouse_raw_turn()) { ctx->fpr[1] = ctx->fpr[2]; } else {'), 2)


if __name__ == '__main__':
    unittest.main()
