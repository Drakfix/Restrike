import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import pgo_portable as pp


class StripFolders(unittest.TestCase):
    def test_only_static_names_change(self):
        text = (b"C:\\Users\\x\\a b\\cellAudio.c;mix\r\n12\n/home/x/y.c;f\n7\n"
                b"?func_00@@YA@Z\nz.c;g\n# c/omment\n")
        out, n = pp.strip_folders(text)
        self.assertEqual(n, 2)
        self.assertEqual(out, b"cellAudio.c;mix\r\n12\ny.c;f\n7\n?func_00@@YA@Z\nz.c;g\n# c/omment\n")


if __name__ == "__main__":
    unittest.main()
