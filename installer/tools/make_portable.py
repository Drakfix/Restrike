"""Make Restrike-<version>-Windows-x64.zip, the download RecompLauncher installs.

    python installer/tools/make_portable.py --installer installer/target/release/infamous-installer.exe --out dist

The zip holds the port's files, Restrike.exe, recomplauncher.json and a Python with the packages the build needs: a copy
of the Python this runs with (python.org's or GitHub's, 3.10 or newer, not a virtual environment). Players download
nothing else, apart from what only its maker may give out.
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import tomllib
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# What ps3recomp/requirements.txt and [python] packages in infamous.toml ask for, at the versions Restrike is tested with.
PACKAGES = [
    "capstone==5.0.9",
    "construct==2.10.70",
    "numpy==2.5.5",
    "pillow==13.0.0",
    "pycryptodome==4.8.0",
    "tabulate==0.10.0",
    "tqdm==4.70.2",
    "colorama==0.4.6",
]
# Parts of Python no build step uses.
SKIP = {"test", "tests", "idlelib", "tkinter", "turtledemo", "ensurepip", "lib2to3", "pydoc_data", "site-packages",
        "__pycache__", "venv"}
SKIP_DLLS = ("_test", "_tkinter", "tcl", "tk", "_ctypes_test")


def add_python(to):
    base = Path(sys.base_prefix)
    lib = to / "Lib"
    shutil.copytree(base / "Lib", lib, ignore=lambda d, names: [n for n in names if n in SKIP])
    (to / "DLLs").mkdir()
    for f in (base / "DLLs").iterdir():
        if f.suffix in (".pyd", ".dll") and not f.name.lower().startswith(SKIP_DLLS):
            shutil.copy2(f, to / "DLLs")
    v = f"python{sys.version_info[0]}{sys.version_info[1]}.dll"
    for n in ("python.exe", "python3.dll", v, "vcruntime140.dll", "vcruntime140_1.dll", "LICENSE.txt"):
        shutil.copy2(base / n, to)
    site = lib / "site-packages"
    subprocess.run([sys.executable, "-m", "pip", "install", "--quiet", "--disable-pip-version-check", "--no-compile",
                    "--no-deps", "--only-binary", ":all:", "--target", str(site), *PACKAGES], check=True)
    # Start programs with this PC's paths in them, and the packages' own tests.
    shutil.rmtree(site / "bin", ignore_errors=True)
    for d in [d for d in site.rglob("*") if d.is_dir() and d.name in ("tests", "__pycache__")]:
        shutil.rmtree(d, ignore_errors=True)
    check = "import capstone, construct, numpy, PIL.Image, Crypto.Cipher.AES, tabulate, tqdm, multiprocessing, sqlite3"
    subprocess.run([str(to / "python.exe"), "-B", "-E", "-s", "-c", check], check=True, cwd=to)
    # The build's tools import each other from their own folder.
    probe = to.parent / "probe.py"
    probe.write_text("import sys, probe2\nassert sys.prefix in probe2.where\n", "ascii")
    (to.parent / "probe2.py").write_text("import tqdm\nwhere = tqdm.__file__\n", "ascii")
    subprocess.run([str(to / "python.exe"), "-B", str(probe)], check=True, cwd=ROOT)
    probe.unlink()
    (to.parent / "probe2.py").unlink()


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--installer", required=True, type=Path)
    p.add_argument("--out", required=True, type=Path)
    a = p.parse_args()
    if sys.prefix != sys.base_prefix:
        sys.exit("Run this with the installed Python, not from a virtual environment.")
    version = tomllib.loads((ROOT / "installer" / "infamous.toml").read_text("utf-8"))["product"]["version"]
    a.out.mkdir(parents=True, exist_ok=True)
    out = a.out.resolve() / f"Restrike-{version}-Windows-x64.zip"
    with tempfile.TemporaryDirectory(dir=a.out) as t:
        tree = Path(t) / "Restrike"
        subprocess.run([str(a.installer.resolve()), "portable", "--root", str(ROOT), "--out", str(tree)], check=True)
        (tree / "python").mkdir()
        add_python(tree / "python")
        home = os.path.expanduser("~").encode()
        needles = [home.lower(), home.replace(b"\\", b"/").lower(), home.replace(b"\\", b"\\\\").lower()]
        if Path(os.path.expanduser("~")).name == "runneradmin":
            # GitHub's build machines, nobody's PC. numpy is built on them too and names that folder itself.
            needles = []
        files = sorted(f for f in tree.rglob("*") if f.is_file())
        for f in files:
            d = f.read_bytes().lower()
            if any(n in d for n in needles):
                sys.exit(f"{f.relative_to(tree)} has the path of your user folder in it.")
        tmp = out.with_suffix(".part")
        with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for f in files:
                z.write(f, f.relative_to(tree).as_posix())
        os.replace(tmp, out)
        size = sum(f.stat().st_size for f in files)
    print(f"{len(files)} files, {size / 1e6:.0f} MB -> {out.name} ({out.stat().st_size / 1e6:.0f} MB)")
    sums = a.out / "SHA256SUMS.txt"
    if sums.is_file():
        keep = [l for l in sums.read_text("utf-8").splitlines() if l and not l.endswith("  " + out.name)]
        keep.append(f"{hashlib.sha256(out.read_bytes()).hexdigest()}  {out.name}")
        sums.write_text("\n".join(keep) + "\n", "utf-8", newline="\n")


main()
