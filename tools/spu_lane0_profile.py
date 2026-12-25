"""Make the PGO profile a PORT_SPU_LANE0=AB build needs (PORT_SPU_LANE0_PROFILE).

Profile records are keyed by symbol name, so the renamed _l0_ copies would otherwise be built
without a profile and lose the A/B for that reason alone. This duplicates every _rc_ record as
_l0_ and keeps the original summary block: ThinLTO refuses to link modules whose profile
summaries differ, and equal hot/cold thresholds keep the comparison fair.

Usage: python -I tools/spu_lane0_profile.py <llvm-profdata.exe> <in.profdata> <out.profdata>
"""

import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SUMMARY_FIELDS = 6


def duplicate(text):
    lines = text.split("\n")
    copies, index = [], 0
    while index < len(lines):
        if "_rc_spu_func_" in lines[index] and lines[index + 1].startswith("# Func Hash"):
            end = index + 6 + int(lines[index + 4])
            copies += [lines[index].replace("_rc_spu_func_", "_l0_spu_func_"), *lines[index + 1:end], ""]
            index = end
        else:
            index += 1
    return text.rstrip("\n") + "\n\n" + "\n".join(copies)


def keep_summary(original, merged):
    """Copy the indexed profile's summary block from original into merged."""
    def word(data, i):
        return struct.unpack_from("<Q", data, 8 * i)[0]
    for i in range(3, 16):
        fields, cutoffs = word(original, i), word(original, i + 1)
        if fields == SUMMARY_FIELDS and 8 < cutoffs < 40 and (word(merged, i), word(merged, i + 1)) == (fields, cutoffs):
            start, end = 8 * i, 8 * (i + 2 + fields + 3 * cutoffs)
            return merged[:start] + original[start:end] + merged[end:]
    raise RuntimeError("Profile summary block not found; the profile format may have changed")


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    tool, source, target = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    with tempfile.TemporaryDirectory() as folder:
        text = Path(folder, "profile.txt")
        subprocess.run([tool, "merge", "--text", str(source), "-o", str(text)], check=True)
        text.write_text(duplicate(text.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")
        subprocess.run([tool, "merge", str(text), "-o", str(target)], check=True)
    target.write_bytes(keep_summary(source.read_bytes(), target.read_bytes()))


if __name__ == "__main__":
    main()
