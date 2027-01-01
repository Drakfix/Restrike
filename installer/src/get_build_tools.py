"""Download what building the game needs, into one folder: nothing is installed and Windows asks for no permission.

    python -I get_build_tools.py LIST.json FOLDER

LIST.json (made by installer/tools/make_tool_list.py) names the pieces of Microsoft's packages with the files the build uses:
Clang, CMake, Ninja, and the headers and libraries of C++ and Windows. A piece is used only when its SHA-256 is right, and one that
is there already is not downloaded again. FOLDER appears only when it is complete.
"""
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import urllib.parse
import zlib

NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def patiently(fn, *args):
    """A virus scanner holds new files for a moment: try for up to 30 seconds."""
    for i in range(61):
        try:
            return fn(*args)
        except PermissionError:
            if i == 60:
                raise
            time.sleep(0.5)


def curl():
    own = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "curl.exe")
    return own if os.path.isfile(own) else "curl"


def fetch(url, piece, path, cancel):
    """One piece of a file on a server -> path."""
    first, size, want = piece
    if os.path.isfile(path) and sha256(path) == want:
        return
    part, why = path + ".part", ""
    for attempt in range(5):
        if attempt:
            time.sleep(2 * attempt)
        if cancel.is_set():
            return
        gone = False
        # --speed-limit: a connection that hangs is started anew. --max-filesize: a server that ignores the range
        r = subprocess.run([curl(), "-fsSL", "--proto", "=https", "--proto-redir", "=https", "--connect-timeout", "20", "--speed-limit",
                            "1000", "--speed-time", "40", "--max-filesize", str(size), "-A", "restrike-setup", "-r",
                            f"{first}-{first + size - 1}", "-o", part, url],
                           stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace", creationflags=NO_WINDOW)
        if r.returncode:
            why = r.stderr.strip() or f"curl {r.returncode}"
            gone = r.returncode == 22 and why.endswith((" 400", " 404", " 410"))  # Microsoft says 400 for a file it does not have
        elif sha256(part) == want:
            patiently(os.replace, part, path)
            return
        else:
            why, gone = "what arrived is not the expected file", True
    cancel.set()
    if gone:
        print("gone", flush=True)  # setup.rs then takes the other way
    raise SystemExit(f"Downloading the build tools failed ({urllib.parse.urlsplit(url).hostname}: {why}). "
                     "Check the internet connection and try again: what is there is kept.")


def files_in(data):
    """(name, content) of every packed file in a piece of a zip file. Its local headers are enough: a size that is missing there is
    where the packed data ends."""
    at = 0
    while data[at:at + 4] == b"PK\3\4":
        flags, method = int.from_bytes(data[at + 6:at + 8], "little"), int.from_bytes(data[at + 8:at + 10], "little")
        size = int.from_bytes(data[at + 18:at + 22], "little")
        n, extra = int.from_bytes(data[at + 26:at + 28], "little"), int.from_bytes(data[at + 28:at + 30], "little")
        name = data[at + 30:at + 30 + n].decode("utf-8")
        at += 30 + n + extra
        if method == 8:
            d = zlib.decompressobj(-15)
            out, pos = [], at
            while not d.eof:
                if pos >= len(data):
                    raise ValueError(f"{name} is cut off")
                out.append(d.decompress(data[pos:pos + (1 << 20)]))
                pos += 1 << 20
            yield name, b"".join(out)
            at = min(pos, len(data)) - len(d.unused_data)
        elif flags & 8:  # not packed and without its size: never a file the list wants (make_tool_list.py)
            at = data.find(b"PK\3\4", at)
            if at < 0:
                return
            continue
        else:
            at += size
        if flags & 8:  # a few bytes with the sizes, in one of four forms
            at = next((at + k for k in (12, 16, 20, 24) if data[at + k:at + k + 4] == b"PK\3\4"), len(data))


def unpack(package, paths, to):
    done = 0
    for p in paths:
        with open(p, "rb") as f:
            data = f.read()
        for name, body in files_in(data):
            name = urllib.parse.unquote(name)
            for rule, where in package["take"]:
                m = re.fullmatch(rule, name, re.I)
                if not m:
                    continue
                target = m.expand(where)
                if ".." in target.split("/") or ":" in target or "\\" in target:
                    raise SystemExit(f"a file would land outside its folder: {target}")
                target = os.path.join(to, *target.split("/"))
                os.makedirs(os.path.dirname(target), exist_ok=True)
                with open(target, "wb") as f:
                    f.write(body)
                done += 1
                break
    if done != package["files"]:
        raise SystemExit(f"Unpacking the build tools failed: {done} of {package['files']} files came out.")


def main():
    with open(sys.argv[1], "rb") as f:
        raw = f.read()
    todo, folder = json.loads(raw), os.path.abspath(sys.argv[2])
    stamp, new, store = hashlib.sha256(raw).hexdigest(), folder + ".new", folder + ".download"
    try:
        with open(os.path.join(folder, ".ready")) as f:
            if f.read() == stamp:
                print("The build tools are already here.")
                return
    except OSError:
        pass
    os.makedirs(store, exist_ok=True)
    jobs = [(p["url"], piece, os.path.join(store, piece[2])) for p in todo["packages"] for piece in p["pieces"]]
    total, cancel = todo["size"], threading.Event()
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        running = [pool.submit(fetch, *j, cancel) for j in jobs]
        try:
            while True:
                left = concurrent.futures.wait(running, timeout=1, return_when=concurrent.futures.FIRST_EXCEPTION)
                got = sum(e.stat().st_size for e in os.scandir(store))
                print(f"progress {min(got, total)} {total}", flush=True)  # read by setup.rs
                if not left.not_done or cancel.is_set():
                    break
        finally:
            cancel.set() if any(r.done() and r.exception() for r in running) else None
    for r in running:
        r.result()
    print("Unpacking the build tools", flush=True)
    if os.path.isdir(new):
        patiently(shutil.rmtree, new)
    for p in todo["packages"]:
        unpack(p, [os.path.join(store, piece[2]) for piece in p["pieces"]], new)
    with open(os.path.join(new, ".ready"), "w") as f:
        f.write(stamp)
    if os.path.isdir(folder):
        patiently(shutil.rmtree, folder)
    patiently(os.rename, new, folder)
    shutil.rmtree(store, ignore_errors=True)
    print("The build tools are ready.")


if __name__ == "__main__":
    try:
        main()
    except SystemExit as e:
        print(f"ERROR: {e}", flush=True)
        sys.exit(1)
    except OSError as e:
        if getattr(e, "winerror", None) in (39, 112) or e.errno == 28:
            print("ERROR: The drive is full. Make room and try again: what is there is kept.", flush=True)
        else:
            print(f"ERROR: Windows does not let Setup use {e.filename or 'a file'} ({e.strerror}). An antivirus program may hold it.", flush=True)
        sys.exit(1)
