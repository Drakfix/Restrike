"""Damaged lists of draws are left out instead of crashing the game (ps3recomp/libs/video/tests/test_draw_lists.c)."""
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


class DrawLists(unittest.TestCase):
    def test_damaged_lists(self):
        cc = shutil.which("clang") or shutil.which("gcc")
        if not cc or os.name == "nt":
            self.skipTest("needs clang or gcc on Linux")
        video = os.path.join(ROOT, "ps3recomp", "libs", "video")
        inc = [os.path.join(ROOT, "ps3recomp", d) for d in ("include", "libs/video", "runtime/ppu")]
        with tempfile.TemporaryDirectory() as td:
            exe = os.path.join(td, "t")
            subprocess.run([cc, "-O1", "-mavx2", "-mfma", "-w", *(f"-I{i}" for i in inc), os.path.join(video, "tests", "test_draw_lists.c"),
                            os.path.join(video, "rsx_commands.c"), "-o", exe, "-lm"], check=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main()
