"""Which picture of a movie is drawn while the next one is decoded (infamous-recomp/tests/movie_sets.c, issue 38)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_savedata_io import ROOT, compile_and_run_c


class MovieSets(unittest.TestCase):
    def test_finished_picture(self):
        with open(os.path.join(ROOT, "infamous-recomp", "tests", "movie_sets.c"), encoding="utf-8") as f:
            compile_and_run_c(self, f.read(), [os.path.join(ROOT, "infamous-recomp", "tests")], [])


if __name__ == "__main__":
    unittest.main()
