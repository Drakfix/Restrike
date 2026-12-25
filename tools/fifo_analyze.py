#!/usr/bin/env python3
"""Offline study of the RSX command streams recorded by FIFO_CAPTURE (rsx_fifo_capture.c).

  python -I tools/fifo_analyze.py <fifo-1.bin> [...]

Reports who wrote the stream (SPU job overlay or PPU), what it is made of, and how much of each draw is the same
as in the frame before."""
import collections, json, os, struct, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAMES = {0x1808: 'BEGIN_END', 0x1814: 'DRAW_ARRAYS', 0x181C: 'INDEX_ARRAY', 0x1824: 'DRAW_INDEX', 0x1EFC: 'VP_CONST',
         0x08E4: 'FP_ADDR', 0x1D60: 'SHADER_CTRL', 0x1E9C: 'VP_LOAD', 0x1EA0: 'VP_START', 0x0B80: 'VP_CODE',
         0x1FD8: 'TEX_INVAL', 0x1714: 'VTX_INVAL', 0x1710: 'VTX_INVAL', 0x1D6C: 'SEMAPHORE', 0x0050: 'REFERENCE',
         0x0100: 'NOP'}


def group(m):
    if 0x1680 <= m < 0x16C0: return 'VTX_OFFSET'
    if 0x1740 <= m < 0x1780: return 'VTX_FORMAT'
    if 0x1A00 <= m < 0x1C00: return 'TEXTURE'
    if 0x1840 <= m < 0x1880: return 'TEX_CTRL3'
    if 0x1EFC <= m < 0x1F80: return 'VP_CONST'
    if 0x0B80 <= m < 0x0C00: return 'VP_CODE'
    if 0x0200 <= m < 0x0240: return 'SURFACE'
    if 0x0300 <= m < 0x0400: return 'BLEND/DEPTH/STENCIL'
    return NAMES.get(m, 'other')


def jobs():
    names = {0: 'no SPU', 255: 'NOT TRACKED'}
    try:
        for i, j in enumerate(json.load(open(os.path.join(ROOT, 'infamous-recomp/spu/jobmods_manifest.json')))):
            names[200 + i] = j['name'][7:15]
    except OSError:
        pass
    return names


def frames(path):
    """Yield one list of (io, ea, src, words) per frame; words is a tuple with the header first."""
    data, at, out = open(path, 'rb').read(), 0, []
    while at + 16 <= len(data):
        io, ea, src, n = struct.unpack_from('<4I', data, at); at += 16
        if io == 0xFFFFFFFF:
            yield out
            out = []
            continue
        out.append((io, ea, src, struct.unpack_from('<%dI' % n, data, at))); at += 4 * n


def draws(frame):
    """Replay register writes; return per draw its source, key, state, constants and stream words since the last."""
    reg, const, load, out = {}, {}, 0, []
    since, touched, geometry, prim = 0, set(), [], 0
    for io, ea, src, w in frame:
        h = w[0]; since += len(w)
        if (h & 3) or (h >> 29) not in (0, 2) or (h >> 16) in (0xFEAD, 0xFEAE): continue
        m, inc = h & 0x1FFC, (h >> 29) == 0
        if (h >> 13) & 7: continue
        for i, v in enumerate(w[1:]):
            r = m + 4 * i if inc else m
            if r == 0x1EFC: load = v
            elif 0x1F00 <= r < 0x1F80:
                k = load * 4 + ((r - 0x1F00) >> 2); const[k] = v; touched.add(k >> 2)
            elif r == 0x1808:
                if v: prim, geometry = v, []
                elif geometry:
                    state = tuple(sorted((k, x) for k, x in reg.items() if k not in (0x1D6C, 0x1D70, 0x50)))
                    key = (prim, tuple(geometry), reg.get(0x8E4), reg.get(0x1EA0), reg.get(0x1680), reg.get(0x181C),
                           reg.get(0x220), reg.get(0x200))
                    out.append(dict(src=src, key=key, state=hash(state), words=since, ea=ea,
                                    slots=frozenset(touched), regs=dict(state),
                                    const={s: tuple(const.get(s * 4 + c, 0) for c in range(4)) for s in touched}))
                    since, touched = 0, set()
            elif r in (0x1814, 0x1824): geometry.append((r, v))
            else: reg[r] = v
    return out


def main():
    names = jobs()
    for path in sys.argv[1:]:
        fs = [f for f in frames(path) if len(f) > 1000]
        print('\n== %s: %d frames' % (path, len(fs)))
        words, packets, kinds, sources = collections.Counter(), collections.Counter(), collections.Counter(), collections.defaultdict(collections.Counter)
        for f in fs:
            for io, ea, src, w in f:
                words[src] += len(w); packets[src] += 1
                if (w[0] & 3) == 2: k = 'CALL'
                elif w[0] == 0x20000: k = 'RETURN'
                elif w[0] >> 29 == 1: k = 'JUMP'
                else: k = group(w[0] & 0x1FFC)
                kinds[k] += len(w); sources[src][k] += len(w)
        n = max(1, len(fs)); total = sum(words.values())
        print('per frame: %d words, %d packets' % (total / n, sum(packets.values()) / n))
        for s, c in words.most_common(10):
            print('  written by %-9s %5.1f%% %8d words  %s' % (names.get(s, s), 100 * c / total, c / n,
                  ', '.join('%s %d%%' % (k, 100 * v / c) for k, v in sources[s].most_common(6))))
        print('  content: ' + ', '.join('%s %.1f%%' % (k, 100 * v / total) for k, v in kinds.most_common(14)))
        prev = None
        for i, f in enumerate(fs):
            d = draws(f); by = collections.Counter(names.get(x['src'], x['src']) for x in d)
            line = 'frame %d: %d draws %s' % (i, len(d), dict(by.most_common(5)))
            if prev is not None:
                pool = collections.defaultdict(list)
                for x in prev: pool[x['key']].append(x)
                seen = same_state = same_all = 0; diff = collections.Counter(); cslots = collections.Counter(); order = 0; last = -1
                pos = {id(x): p for p, x in enumerate(prev)}
                for x in d:
                    q = pool.get(x['key'])
                    if not q: continue
                    y = next((z for z in q if z['state'] == x['state'] and z['const'] == x['const']), None) or \
                        next((z for z in q if z['state'] == x['state']), None) or q[0]
                    q.remove(y); seen += 1
                    order += pos[id(y)] > last; last = pos[id(y)]
                    if y['state'] == x['state']:
                        same_state += 1
                        if y['const'] == x['const']: same_all += 1
                        else: cslots.update(s for s in x['const'] if y['const'].get(s) != x['const'][s])
                    else:
                        a, b = y['regs'], x['regs']
                        diff.update({group(k) for k in set(a) | set(b) if a.get(k) != b.get(k)})
                t = max(1, len(d))
                line += ' | also in previous frame %.1f%%, same state %.1f%%, constants too %.1f%%, in order %.1f%%' % (
                    100 * seen / t, 100 * same_state / t, 100 * same_all / t, 100 * order / max(1, seen))
                line += '\n     state changes: %s\n     constant slots that change: %s' % (diff.most_common(6), cslots.most_common(12))
            print(line); prev = d


if __name__ == '__main__':
    main()
