"""The old UPSCALER setting becomes the same new rows in the game (rsx_old_upscaler.h) and in the launcher (launch.rs)."""
import os
import re
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_savedata_io import ROOT, compile_and_run_c

C_SRC = r'''
#include <stdio.h>
#include "rsx_old_upscaler.h"
int main(int argc, char** argv)
{
    for (int i = 1; i < argc; i++) {
        const char *aa, *dlss, *fsr;
        old_upscaler_split(argv[i], &aa, &dlss, &fsr);
        printf("%s %s %s %s\n", argv[i], dlss, fsr, aa);
    }
    return 0;
}
'''


class OldUpscaler(unittest.TestCase):
    def test_game_and_launcher_agree(self):
        with open(os.path.join(ROOT, "installer", "src", "launch.rs"), encoding="utf-8") as f:
            src = f.read()
        table = src[src.index("const OLD:"):]
        table = re.findall(r'\("(\w+)", "(\w+)", "(\w+)"\)', table[:table.index("];")])
        self.assertGreater(len(table), 10)
        out = compile_and_run_c(self, C_SRC, [os.path.join(ROOT, "ps3recomp", "libs", "video")], [r[0] for r in table])
        want = [f"{o} {d} {s} {'smaa_high' if o == 'smaa' else 'off'}" for o, d, s in table]
        self.assertEqual(out.split("\n")[:len(want)], want)


if __name__ == "__main__":
    unittest.main()
