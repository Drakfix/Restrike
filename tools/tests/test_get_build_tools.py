"""The download of the build tools (installer/src/get_build_tools.py), without the internet."""
import importlib.util
import io
import json
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("get_build_tools", ROOT / "installer" / "src" / "get_build_tools.py")
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)


class NoSeek(io.BytesIO):
    """A zip written to this has its sizes after the data, like Microsoft's."""

    def seekable(self):
        return False

    def seek(self, *_):
        raise io.UnsupportedOperation

    def tell(self):
        raise io.UnsupportedOperation


FILES = {"a/one.h": b"one" * 5000, "a/no%20thing.h": b"", "b/PK.lib": b"PK\3\4" * 3000, "b/two.Lib": bytes(range(256)) * 90}


def packed(to):
    with zipfile.ZipFile(to, "w", zipfile.ZIP_DEFLATED) as z:
        for n, b in FILES.items():
            z.writestr(n, b)
    return to.getvalue()


class Pieces(unittest.TestCase):
    def test_both_kinds_of_zip(self):
        for to in io.BytesIO(), NoSeek():
            with self.subTest(type(to).__name__):
                self.assertEqual(dict(tool.files_in(packed(to))), FILES)

    def test_a_cut_piece_is_noticed(self):
        data = packed(NoSeek())
        with self.assertRaises(ValueError):
            dict(tool.files_in(data[:60]))

    def test_only_wanted_files_and_no_other_place(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d, "piece")
            p.write_bytes(packed(NoSeek()))
            tool.unpack({"files": 1, "take": [[r"b/(two\.lib)", r"lib/\1"]]}, [p], Path(d, "out"))
            self.assertEqual([x.name for x in Path(d, "out").rglob("*") if x.is_file()], ["two.Lib"])
            for bad in "../x", "c:/x":
                with self.assertRaises(SystemExit):
                    tool.unpack({"files": 1, "take": [[r"b/two\.lib", bad]]}, [p], Path(d, "out"))
            with self.assertRaises(SystemExit):
                tool.unpack({"files": 2, "take": [[r"b/(two\.lib)", r"lib/\1"]]}, [p], Path(d, "out"))

    def test_the_list(self):
        todo = json.loads((ROOT / "installer" / "src" / "build_tools.json").read_text(encoding="utf-8"))
        hosts = "https://download.visualstudio.microsoft.com/", "https://api.nuget.org/"
        for p in todo["packages"]:
            self.assertTrue(p["url"].startswith(hosts), p["url"])
            self.assertTrue(all(len(x[2]) == 64 and x[1] > 0 for x in p["pieces"]))
        self.assertEqual(todo["size"], sum(x[1] for p in todo["packages"] for x in p["pieces"]))


if __name__ == "__main__":
    unittest.main()
