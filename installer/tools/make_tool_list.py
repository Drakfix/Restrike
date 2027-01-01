"""Make installer/src/build_tools.json: where the compiler Setup downloads comes from, piece by piece (maintainers only).

    python -I installer/tools/make_tool_list.py

The packages are zip files of Microsoft's: those of the Visual Studio 2022 Build Tools (the addresses are in Microsoft's own list)
and the Windows SDK from nuget.org. Of each only the parts with the files the build uses are listed, as ranges of bytes
with their SHA-256, so a player downloads about a fifth of what the packages hold. The idea of using Microsoft's packages without
their installer follows tools/fetch_tools.py of https://github.com/SamiEnazi/infamous-port (MIT) and Martins Mozeiko's
portable-msvc.py (public domain).
"""
import hashlib
import io
import json
import re
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

OUT = Path(__file__).resolve().parents[1] / "src" / "build_tools.json"
CHANNEL = "https://aka.ms/vs/17/release/channel"  # Visual Studio 2022
VC, SDK, KIT = "14.44.17.14", "10.0.22621.3233", "10.0.22621.0"
GAP = 200_000       # two wanted files closer than this are one piece
PIECE = 24_000_000  # a cut connection loses at most this much

LLVM = r"Contents/VC/Tools/Llvm/x64/"
CMAKE = r"Contents/Common7/IDE/CommonExtensions/Microsoft/CMake/"
MSVC = r"Contents/VC/Tools/MSVC/([\d.]+)/"
# (package, file, [(names in the zip, where they go)])
WANT = [
    ("Microsoft.VisualStudio.VC.Llvm.Clang", "", [
        (LLVM + r"bin/((?:clang-cl|lld-link|llvm-lib|llvm-ar|llvm-ranlib|llvm-rc|llvm-mt|llvm-profdata)\.exe)", r"llvm/bin/\1"),
        (LLVM + r"(lib/clang/\d+/include/.+)", r"llvm/\1")]),
    ("Microsoft.VisualStudio.VC.Llvm.Base", "", [(LLVM + r"bin/([^/]+\.dll)", r"llvm/bin/\1")]),
    ("Microsoft.VisualStudio.VC.CMake", "x64", [
        (CMAKE + r"CMake/(bin/(?:cmake|cmcldeps)\.exe|share/.+)", r"cmake/\1"), (CMAKE + r"Ninja/(ninja\.exe)", r"ninja/\1")]),
    (f"Microsoft.VC.{VC}.CRT.Headers.base", "", [(MSVC + r"(include/.+)", r"msvc/\1/\2")]),
    (f"Microsoft.VC.{VC}.CRT.x64.Desktop.base", "", [(MSVC + r"(lib/x64/(?!libconcrt)[^/]+\.(?:lib|obj))", r"msvc/\1/\2")]),
    (f"Microsoft.VC.{VC}.CRT.x64.Store.base", "", [(MSVC + r"(lib/x64/[^/]+\.(?:lib|obj))", r"msvc/\1/\2")]),
    (f"Microsoft.VC.{VC}.Tools.HostX64.TargetX64.base", "", [(MSVC + r"(bin/Hostx64/x64/cl\.exe)", r"msvc/\1/\2")]),
    ("nuget:microsoft.windows.sdk.cpp", "", [
        (rf"c/(Include/{KIT}/(?:ucrt|um|shared|winrt|cppwinrt)/.+)", r"sdk/\1"), (rf"c/(bin/{KIT}/x64/(?:rc\.exe|rcdll\.dll|ServicingCommon\.dll))", r"sdk/\1")]),
    ("nuget:microsoft.windows.sdk.cpp.x64", "", [(r"c/(ucrt|um)/x64/((?!libucrtd)[^/]+\.lib)", rf"sdk/Lib/{KIT}/\1/x64/\2")]),
]


def get(url, first=None, last=None):
    h = {"User-Agent": "restrike-setup"}
    if first is not None:
        h["Range"] = f"bytes={first}-{last}"
    with urllib.request.urlopen(urllib.request.Request(url, headers=h), timeout=120) as r:
        if first is not None and r.status != 206:
            raise SystemExit(f"{url} can't be fetched in pieces")
        return r.read(), r.headers


class Remote(io.RawIOBase):
    """A file on a server, read where it is asked for."""

    def __init__(self, url):
        self.url, self.pos = url, 0
        self.size = int(get(url, 0, 0)[1]["Content-Range"].split("/")[1])

    def seekable(self):
        return True

    def readable(self):
        return True

    def tell(self):
        return self.pos

    def seek(self, to, whence=0):
        self.pos = to + (0, self.pos, self.size)[whence]
        return self.pos

    def readinto(self, b):
        n = min(len(b), self.size - self.pos)
        if n <= 0:
            return 0
        b[:n] = get(self.url, self.pos, self.pos + n - 1)[0]
        self.pos += n
        return n


def main():
    channel = json.loads(get(CHANNEL)[0])
    vs = next(i for i in channel["channelItems"] if i["id"] == "Microsoft.VisualStudio.Manifests.VisualStudio")
    packages = json.loads(get(vs["payloads"][0]["url"])[0].decode("utf-8-sig"))["packages"]
    out, total = [], 0
    for name, part, rules in WANT:
        if name.startswith("nuget:"):
            n = name[6:]
            url = f"https://api.nuget.org/v3-flatcontainer/{n}/{SDK}/{n}.{SDK}.nupkg"
        else:
            url = next(x["url"] for p in packages if p["id"] == name for x in p["payloads"] if f".{part}." in x["fileName"] or not part)
        f = Remote(url)
        with zipfile.ZipFile(io.BufferedReader(f, 1 << 20)) as z:
            files = sorted(z.infolist(), key=lambda i: i.header_offset)
            ends = [i.header_offset for i in files[1:]] + [z.start_dir]
        used, pieces = [0] * len(rules), []
        for i, end in zip(files, ends):
            path = urllib.parse.unquote(i.filename)
            hit = [k for k, (rule, _) in enumerate(rules) if re.fullmatch(rule, path, re.I)]
            if not hit:
                continue
            if i.compress_type != 8 and i.file_size:
                raise SystemExit(f"{path} is packed in a way get_build_tools.py can't read")
            used[hit[0]] += 1
            if pieces and i.header_offset - pieces[-1][1] < GAP and end - pieces[-1][0] < PIECE:
                pieces[-1][1] = end
            else:
                pieces.append([i.header_offset, end])
        if not all(used):
            raise SystemExit(f"{name}: a rule found nothing: {used}")
        for p in pieces:
            p[:] = p[0], p[1] - p[0], hashlib.sha256(get(url, p[0], p[1] - 1)[0]).hexdigest()
        size = sum(p[1] for p in pieces)
        total += size
        print(f"{size / 1e6:7.1f} MB in {len(pieces):2} pieces, {sum(used):4} files: {name}")
        out.append({"url": url, "files": sum(used), "take": [list(r) for r in rules], "pieces": pieces})
    OUT.write_text(json.dumps({"size": total, "packages": out}, indent=1) + "\n", encoding="utf-8", newline="\n")
    print(f"{total / 1e6:7.1f} MB in all -> {OUT.name}")


main()
