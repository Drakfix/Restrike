"""SMAA.hlsl -> smaa_hlsl.inc (C string literals)."""
from pathlib import Path
d = Path(__file__).resolve().parent
src = (d / "SMAA.hlsl").read_text(encoding="utf-8", errors="replace").encode("ascii", "replace").decode()
esc = lambda s: s.replace("\\", "\\\\").replace('"', '\\"').replace("??", "?\\?")
(d / "smaa_hlsl.inc").write_text("".join('"%s\\n"\n' % esc(l) for l in src.splitlines()), encoding="ascii", newline="\n")
