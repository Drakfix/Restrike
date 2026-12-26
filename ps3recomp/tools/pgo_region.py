#!/usr/bin/env python3
"""pgo_region.py -- the compiler profile for another version of the game.

The profile was recorded with the European version and knows the game's functions by their address there
(func_001491F0). This renames them with the version's table (region_port.py); what the version does not have is left out.

usage: pgo_region.py <llvm-profdata> <in.profdata> <table> <out.profdata>"""
import os, re, subprocess, sys
from region_port import Table

NAME = re.compile(r'(?<![0-9A-Za-z_])((?:func|n)_)([0-9A-F]{7,8})(?![0-9A-F])')


def rename(text, t):
    """The records are separated by empty lines; the first line of a record is the function's name."""
    head, sep, body = text.partition(':ir\n'); out = []; kept = dropped = 0; gone = set()

    def one(m):
        w = t.func.get(int(m[2], 16))
        if w is None: gone.add(m[0]); return m[0]
        return m[1] + '%0*X' % (len(m[2]), w)
    for rec in body.split('\n\n'):
        name, nl, rest = rec.partition('\n'); gone.clear(); new = NAME.sub(one, name)
        if gone: dropped += 1; continue
        kept += new != name
        out.append(new + nl + NAME.sub(one, rest))
    return head + sep + '\n\n'.join(out), kept, dropped


def main():
    if len(sys.argv) != 5: sys.exit(__doc__)
    tool, src, table, dst = sys.argv[1:]; tmp = dst + '.proftext'
    subprocess.run([tool, 'merge', '-text', src, '-o', tmp], check=True)
    text, kept, dropped = rename(open(tmp, encoding='latin1', newline='').read().replace('\r\n', '\n'), Table(table))
    if not kept: sys.exit('no game function found in ' + src)
    with open(tmp, 'w', encoding='latin1', newline='') as f: f.write(text)
    subprocess.run([tool, 'merge', tmp, '-o', dst], check=True); os.remove(tmp)
    print('%d profile records renamed, %d without a counterpart' % (kept, dropped))


if __name__ == '__main__': main()
