"""w16prof.py <w16prof.bin> <exe .map> [top N]: where the main thread spends its time (recorded with W16PROF=1, 2 or 3)

Groups the samples by what the main thread was doing: outside a wait, or inside the wait for list <wid> (16 = the
animation pass). For each group: functions at the top of the stack (self) and anywhere on it (total), and, below the
animation pass func_00287058, the call paths. The .map must belong to the exe that made the recording."""
import bisect
import re
import struct
import sys
from collections import Counter, defaultdict

SYM = re.compile(r'^ [0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s')
BASE = re.compile(r'Preferred load address is ([0-9a-fA-F]+)')


def short(name):
    m = re.match(r'\?(\w+)@', name)
    return m[1] if m else name


def load_map(path):
    base, syms = 0x140000000, {}
    for line in open(path, errors='replace'):
        if m := BASE.search(line):
            base = int(m[1], 16)
        elif m := SYM.match(line):
            syms.setdefault(int(m[2], 16) - base, short(m[1]))
    addr = sorted(syms)
    return addr, [syms[a] for a in addr]


def load(path):
    data = open(path, 'rb').read()
    w = struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4])
    i = 0
    while i < len(w):
        n, flags = w[i] & 0xFFFF, w[i] >> 16
        if not 0 < n <= 64 or i + 1 + n > len(w):
            raise SystemExit('bad record at word %d' % i)
        yield flags & 1, flags >> 8, w[i + 1:i + 1 + n]
        i += 1 + n


def main():
    addr, names = load_map(sys.argv[2])
    top = int(sys.argv[3]) if len(sys.argv) > 3 else 25

    def name(rva, leaf):
        k = bisect.bisect_right(addr, rva if leaf else rva - 1) - 1      # a return address belongs to the call before it
        return names[k] if k >= 0 and rva < addr[-1] else 'outside the game (%s)' % ('system')

    count, self_, total, paths = Counter(), defaultdict(Counter), defaultdict(Counter), Counter()
    for inside, wid, stack in load(sys.argv[1]):
        key = 'wait w%d' % wid if inside else 'no wait'
        f = [name(r, i == 0) for i, r in enumerate(stack)]
        count[key] += 1
        self_[key][f[0]] += 1
        total[key].update(set(f))
        if 'func_00287058' in f and inside:
            k = f.index('func_00287058')
            paths[' > '.join(reversed(f[max(0, k - 6):k])) or '(itself)'] += 1
    n = sum(count.values())
    print('%d samples: ' % n + ', '.join('%s %.1f%%' % (k, 100 * v / n) for k, v in count.most_common()))
    for key, c in count.most_common(3):
        print('\n== %s (%d samples)\n%-42s | %s' % (key, c, 'self', 'total (with everything it calls)'))
        for (a, x), (b, y) in zip(self_[key].most_common(top), total[key].most_common(top)):
            print('%5.1f%% %-35s | %5.1f%% %s' % (100 * x / c, a[:35], 100 * y / c, b[:60]))
    if paths:
        c = sum(paths.values())
        print('\n== below func_00287058, first 6 calls (%d samples)' % c)
        for p, x in paths.most_common(top):
            print('%5.1f%% %s' % (100 * x / c, p))


if __name__ == '__main__':
    main()
