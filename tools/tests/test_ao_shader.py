"""The shaders of ambient occlusion and bounced light (rsx_ao.h) and of the sun glow (rsx_sunglow.h) compile: the game only does it
when a player turns the setting on."""
import ctypes
import re
import sys
import unittest
from pathlib import Path

VIDEO = Path(__file__).resolve().parents[2] / "ps3recomp" / "libs" / "video"
SHADERS = (("rsx_ao.h", "s_ao_cs", (b"ao_cs", b"apply_cs", b"pre_cs", b"gi_cs", b"blur_cs")),
           ("rsx_sunglow.h", "s_sg_cs", (b"src_cs", b"ray_cs", b"apply_cs")))


def shader_source(header, name):
    text = (VIDEO / header).read_text(encoding="utf-8")
    body = text.split(name + "[] =\n", 1)[1].split("\n;\n", 1)[0]
    lines = re.findall(r'^    "(.*)\\n"$', body, re.M)
    return "\n".join(lines).replace('\\"', '"').replace("\\\\", "\\").encode()


@unittest.skipUnless(sys.platform == "win32", "needs the Windows shader compiler")
class AoShader(unittest.TestCase):
    def test_compiles(self):
        compiler = ctypes.WinDLL("d3dcompiler_47.dll")
        for header, name, entries in SHADERS:
            source = shader_source(header, name)
            for entry in entries:
                code, errors = ctypes.c_void_p(), ctypes.c_void_p()
                result = compiler.D3DCompile(source, ctypes.c_size_t(len(source)), b"cs", None, None, entry, b"cs_5_0",
                                             1 << 15, 0, ctypes.byref(code), ctypes.byref(errors))
                self.assertEqual(result, 0, (header, entry))
                self.assertTrue(code.value, (header, entry))


if __name__ == "__main__":
    unittest.main()
