"""udiff.py -- applies a `diff -U` patch strictly: every context and removed line must be where the patch says."""
import os, re


def files(patch):
    return {l[4:].split('\t')[0].rstrip('\n') for l in open(patch, encoding='latin1', newline='') if l.startswith('+++ ')}


def apply_file(patch, root, skip=()):
    """skip = files of the patch to leave alone"""
    L = open(patch, encoding='latin1', newline='').read().split('\n')
    i = 0
    while i < len(L):
        if not L[i].startswith('+++ '): i += 1; continue
        rel = L[i][4:].split('\t')[0]; path = os.path.join(root, rel); i += 1
        if rel in skip: continue
        src = open(path, encoding='latin1', newline='').read().replace('\r\n', '\n').split('\n')
        out = []; at = 0
        while i < len(L) and L[i].startswith('@@'):
            s, n, m = re.match(r'@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@', L[i]).groups(); i += 1
            s = int(s); n = 1 if n is None else int(n); m = 1 if m is None else int(m)
            s = s - 1 if n else s
            out += src[at:s]; at = s
            while n or m:
                k, t = L[i][:1], L[i][1:]; i += 1
                if k in ' -':
                    if src[at] != t: raise SystemExit('%s line %d is not what the patch expects' % (path, at + 1))
                    at += 1; n -= 1
                if k in ' +': out.append(t); m -= 1
        out += src[at:]
        open(path, 'w', encoding='latin1', newline='').write('\n'.join(out))
