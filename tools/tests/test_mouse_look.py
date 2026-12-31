"""The mouse's arithmetic (infamous-recomp/tests/mouse_look.c), and the old aim speed: the same table in the game and in the launcher."""
import os
import re
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_savedata_io import ROOT, compile_and_run_c


def read(*path):
    with open(os.path.join(ROOT, *path), encoding="utf-8") as f:
        return f.read()


class MouseLook(unittest.TestCase):
    def test_arithmetic(self):
        compile_and_run_c(self, read("infamous-recomp", "tests", "mouse_look.c"), [os.path.join(ROOT, "infamous-recomp", "tests")], [])

    def test_who_owns_the_pointer(self):
        compile_and_run_c(self, read("infamous-recomp", "tests", "mouse_window.c"), [os.path.join(ROOT, "infamous-recomp", "tests")], [])

    def test_game_and_launcher_agree(self):
        game = read("ps3recomp", "libs", "input", "mouse_look.h")
        game = re.findall(r"\{ (\d+), (\d+) \}", re.search(r"MOUSE_OLD_AIM\[\]\[2\] = \{(.*)\};", game)[1])
        launcher = read("installer", "src", "launch.rs").split("const OLD_AIM:")[1]
        launcher = re.findall(r'\("(\d+)", "(\d+)"\)', launcher[:launcher.index("];")])
        self.assertEqual(game, launcher)
        self.assertEqual(len(game), 11)


if __name__ == "__main__":
    unittest.main()
