"""Photo Mode's camera and its controller shortcut (infamous-recomp/tests/photo_mode.c), and the lens: the game keeps it in radians."""
import os
import re
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_savedata_io import ROOT, compile_and_run_c


def read(*path):
    with open(os.path.join(ROOT, *path), encoding="utf-8") as f:
        return f.read()


class PhotoMode(unittest.TestCase):
    def test_camera_and_shortcut(self):
        compile_and_run_c(self, read("infamous-recomp", "tests", "photo_mode.c"), [os.path.join(ROOT, "infamous-recomp", "tests")], [])

    def test_lens_is_in_radians(self):
        h = read("infamous-recomp", "photo_mode.h")
        self.assertIn("func_00332740, s_ph_cam, 0, s_ph.fov / kPhDeg", h)
        self.assertEqual(h.count("s_ph_fov * kPhDeg"), 2)

    def test_every_filter_and_frame_has_a_name_and_a_program(self):
        ui, fx = read("ps3recomp", "libs", "video", "rsx_ui_photo.h"), read("ps3recomp", "libs", "video", "rsx_photofx.h")
        head = read("ps3recomp", "libs", "input", "photo_input.h")
        look, frame = fx.split("float3 look(int f", 1)[1].split("float3 frame(int f", 1)
        for table, define, code in (("k_photo_filter", "PHOTO_FILTERS", look), ("k_photo_frame", "PHOTO_FRAMES", frame)):
            n = int(re.search(define + r" (\d+)", head).group(1))
            names = re.findall(r'"([^"]+)"', re.search(table + r"\[.*?\] = \{(.*?)\};", ui, re.S).group(1))
            self.assertEqual((len(names), len(set(names)), names[0]), (n, n, "None"))
            self.assertEqual({int(i) for i in re.findall(r"f == (\d+)", code)} - {0}, set(range(1, n)))


if __name__ == "__main__":
    unittest.main()
