"""Make an LLVM IR profile independent of the PC that recorded it.

Profiles name a static function "<source path>;<function>". The build uses
-static-func-full-module-prefix=false (file name only), so a profile recorded
without that flag must have its folders removed before it matches again.

Usage: python -I tools/pgo_portable.py <llvm-profdata.exe> <in.profdata> <out.profdata>
"""
import os
import re
import subprocess
import sys
import tempfile

PATH = re.compile(rb"^[^;\r\n]*[\\/]([^\\/;\r\n]+;[^\r\n]+)", re.M)


def strip_folders(text):
    """Return (text with folders removed from static function names, count)."""
    return PATH.subn(rb"\1", text)


def main(tool, src, dst):
    with tempfile.TemporaryDirectory() as tmp:
        a, b = os.path.join(tmp, "a.txt"), os.path.join(tmp, "b.txt")
        subprocess.run([tool, "merge", "-text", src, "-o", a], check=True)
        with open(a, "rb") as f:
            text, n = strip_folders(f.read())
        with open(b, "wb") as f:
            f.write(text)
        subprocess.run([tool, "merge", b, "-o", dst], check=True)
    print(f"{n} static functions renamed -> {dst}")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
