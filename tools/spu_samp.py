"""spu_samp.py <samples> <exe .map> [top N] [overlay]: where the SPU lanes spend their time (recorded with SPU_SAMP=<file>)

Groups: by job module (overlay), by kind of code (job, job manager, channel and DMA helpers, copying in a DLL), and the
functions with the most samples. The .map must belong to the exe that made the recording."""
import bisect, collections, os, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import w16prof


def main():
    addr, name = w16prof.load_map(sys.argv[2]); top = int(sys.argv[3]) if len(sys.argv) > 3 else 40
    only = int(sys.argv[4]) if len(sys.argv) > 4 else 0
    f = lambda r: name[bisect.bisect_right(addr, r) - 1] if r < addr[-1] + 100000 else 'DLL'
    data = open(sys.argv[1], 'rb').read(); C = collections.Counter
    ovl, fn, kind, via, total = C(), C(), C(), C(), 0
    for rip, w, pc, ret in struct.iter_unpack('<4I', data[:len(data) // 16 * 16]):
        o = w >> 8; n = f(rip) if rip != 0xFFFFFFFF else 'DLL'
        ovl[o] += 1
        if only and o != only: continue
        total += 1
        if n == 'DLL': n = 'DLL < ' + (f(ret) if ret else '?')
        n = re.sub(r'jobmod_(\w{6})\w+?_(e\w+?_\w\w)_spu_func_0*', r'\1:\2:', n); fn[n] += 1
        kind['copy / system' if n.startswith('DLL') else 'job, regions' if ':' in n and '_rg:' in n else 'job, old code' if ':' in n else 'job manager'
             if n.startswith('pm_') else 'helpers'] += 1
    s = sum(ovl.values()); print('%d samples | by module:' % s, ' '.join('%d:%.1f%%' % (o, 100 * v / s) for o, v in ovl.most_common(14)))
    print('kind:', ' | '.join('%s %.1f%%' % (k, 100 * v / total) for k, v in kind.most_common()))
    a = 0
    for n, v in fn.most_common(top): a += v; print('%5.1f%% %5.1f%%  %s' % (100 * v / total, 100 * a / total, n))


if __name__ == '__main__': main()
