"""The shaders of ambient occlusion and bounced light (rsx_ao.h) compile: the game only does it when a player turns the setting on."""
import ctypes
import re
import sys
import unittest
from pathlib import Path

HEADER = Path(__file__).resolve().parents[2] / "ps3recomp" / "libs" / "video" / "rsx_ao.h"


def shader_source():
    text = HEADER.read_text(encoding="utf-8")
    body = text.split("s_ao_cs[] =\n", 1)[1].split("\n;\n", 1)[0]
    lines = re.findall(r'^    "(.*)\\n"$', body, re.M)
    return "\n".join(lines).replace('\\"', '"').replace("\\\\", "\\").encode()


@unittest.skipUnless(sys.platform == "win32", "needs the Windows shader compiler")
class AoShader(unittest.TestCase):
    def test_compiles(self):
        compiler = ctypes.WinDLL("d3dcompiler_47.dll")
        source = shader_source()
        for entry in (b"ao_cs", b"apply_cs", b"pre_cs", b"gi_cs", b"blur_cs"):
            code, errors = ctypes.c_void_p(), ctypes.c_void_p()
            result = compiler.D3DCompile(source, ctypes.c_size_t(len(source)), b"ao", None, None, entry, b"cs_5_0",
                                         1 << 15, 0, ctypes.byref(code), ctypes.byref(errors))
            self.assertEqual(result, 0, entry)
            self.assertTrue(code.value, entry)


if __name__ == "__main__":
    unittest.main()
