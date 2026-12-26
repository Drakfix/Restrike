"""base_patches.py -- turns the lifted code into the port's official game code: checks every file against base.lock and
applies the official patches. The performance passes (perf_passes.py) start from the result.

Safe to run again after an interrupted run: the lifted files are kept in <work>/lifted until the passes have finished."""
import hashlib, os, re, shutil


def sha(p):
    return hashlib.sha256(open(p, 'rb').read()).hexdigest() if os.path.isfile(p) else '-'


def patch(old, text):
    """one file of a unified diff; every context and removed line must match. `# eol lf|crlf` converts the base first."""
    if text.startswith(b'# eol '):
        old = old.replace(b'\r\n', b'\n')
        if text.startswith(b'# eol crlf'): old = old.replace(b'\n', b'\r\n')
    src = old.split(b'\n'); src = [l + b'\n' for l in src[:-1]] + ([src[-1]] if src[-1] else [])
    L = text.split(b'\n'); L = [l + b'\n' for l in L[:-1]] + ([L[-1]] if L[-1] else [])
    out = []; at = i = 0
    while i < len(L):
        m = re.match(rb'@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@', L[i]); i += 1
        if not m: continue
        s, n, k = int(m[1]), int(m[2] or 1), int(m[3] or 1)
        s = s - 1 if n else s
        out += src[at:s]; at = s
        while n or k:
            c, t = L[i][:1], L[i][1:]; i += 1
            if i < len(L) and L[i].startswith(b'\\'): t = t.rstrip(b'\n'); i += 1
            if c in b' -':
                if src[at] != t: raise ValueError('line %d is not what the patch expects' % (at + 1))
                at += 1; n -= 1
            if c in b' +': out.append(t); k -= 1
    return b''.join(out + src[at:])


STVX = re.compile(rb'memcpy\(vm_base \+ \(uint32_t\)ea, (&ctx->vr\[\d+\]), 16\);')
DCBZ = re.compile(rb'memset\(vm_base \+ \(uint32_t\)ea, 0, 128\);')
SHIFT = re.compile(rb'(\{ uint8_t a_\[16\], r_\[16\]; )(memcpy\(a_, &ctx->vr\[\d+\], 16\); )(const unsigned s_ = [^;]*; )')


def everywhere(d):
    """the changes that are the same all over the game code. The main version's patches hold them line by line; the patches
    of the other versions start from the result of this: vector stores and cache-line clears go through the runtime"""
    d = d.replace(b'\r\n', b'\n').replace(b'\xe2\x80\x94', b'\x97')
    return SHIFT.sub(rb'\1\3\2', DCBZ.sub(b'ppu_dcbz128((uint32_t)ea);', STVX.sub(rb'ppu_stvx16((uint32_t)ea, \1);', d)))


def entries(d):
    e = [l.split(' ', 3)[1:] for l in open(os.path.join(d, 'base.lock'), encoding='utf-8').read().splitlines() if l.startswith('file ')]
    return [x for x in e if '/assets/' not in x[2]]


def run(root, patches, work, version=None, main_code=True):
    """version = the folder of another version of the game: its base.lock and patches replace the main ones for the files it names;
    main_code=False: the main program's code is done already (region_us.py)"""
    keep = os.path.join(work, 'lifted')
    lock = [e for e in entries(patches) if main_code or '/recompiled/' not in e[2]]; own = {}
    if version:
        own = {e[2]: e for e in entries(version)}
        lock = [own.get(e[2], e) for e in lock]
    bad = []
    for base, fin, rel in lock:
        p, k = os.path.join(root, *rel.split('/')), os.path.join(keep, *rel.split('/'))
        if base == '-':
            if os.path.isfile(p): os.remove(p)
        elif sha(p) != base:
            if sha(k) == base: shutil.copyfile(k, p)
            else: bad.append(rel)
    if bad:
        raise SystemExit('%d lifted file(s) do not match what the port was made from:\n  %s\n'
                         'This usually means a different game version or different Python packages\n'
                         '(delete the .installer folder and run again to start clean).' % (len(bad), '\n  '.join(bad[:20])))
    for base, fin, rel in lock:
        p, k = os.path.join(root, *rel.split('/')), os.path.join(keep, *rel.split('/'))
        if base != '-' and sha(k) != base:
            os.makedirs(os.path.dirname(k), exist_ok=True); shutil.copyfile(p, k)
        if base == fin: continue
        old = open(p, 'rb').read() if base != '-' else b''
        new = patch(everywhere(old) if rel in own else old, open(os.path.join(version if rel in own else patches, *rel.split('/')) + '.patch', 'rb').read())
        if hashlib.sha256(new).hexdigest() != fin: raise SystemExit('the official patch for %s gave a wrong result' % rel)
        os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(new)
    return keep
