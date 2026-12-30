#!/usr/bin/env python3
"""region_port.py -- the port's hand-written code for another version of the game.

The hand-written code names functions and data by their address in the European version. The other versions hold the same
code at other places, so this makes a copy of the source tree with every address changed, and the build uses the copy.
The source tree itself is never changed, and the European build does not use any of this.

  region_port.py <root> <table> <out>          make or refresh the copy (only files that differ are written)
  region_port.py <root> <table> --check        only list what the table does not cover
  region_port.py <root> <table> --file <in> <out>      one file

Table (infamous-recomp/tools/region/<title id>.txt):
  func   <European> <this version>             a function (func_XXXXXXXX and every other mention of its address)
  own    <this version>                        a function without a counterpart in the European version
  addr   <European> <this version>             data, or an address inside a function
  keep   <file or *> <number> ...              looks like an address and is none
  text   <file> | <European text> | <this version's text>          anything else; must occur, all of them are replaced
                                              (<file> may have folders in front; \\n = a new line)
Every number that could be an address has to be in the table. An unknown one is an error: never a wrong address in silence."""
import filecmp, os, re, shutil, sys

LOW, HIGH = 0x10200, 0xC00000                  # code starts at 0x10200, the game's variables end below 0xA00000
SPU_CODE, SPU_LOW = 'ps3recomp/runtime/spu/', 0x900000    # numbers there are places in SPU memory, except the variables' addresses
SCOPE = ('infamous-recomp', 'ps3recomp')
SKIP_DIRS = {'tests', 'docs', 'bench-savedata', 'gamedata', 'shadercache', 'scratch', 'templates', 'wave', 'plug_verify', '__pycache__'}
SRC = ('.c', '.cpp', '.h', '.inc', '.m', '.mm')
HOOKS = ('infamous-recomp/tools/zone_hooks.py', 'infamous-recomp/tools/pad_hooks.py', 'infamous-recomp/tools/shadow_hooks.py',
         'infamous-recomp/tools/pool_hooks.py', 'infamous-recomp/tools/call_hooks.py')
LISTS = ('infamous-recomp/tools/v300_mem_all.txt',)         # one function name per line: all of them
LINKED = ('recompiled', 'spu', 'spu-images', 'assets')      # generated for this version already: linked, copied only if that can't be
SDKS = ('sdl3', 'dlss-sdk', 'fsr-sdk')                         # beside the two folders; linked if they are there

SPLIT = re.compile(r'''(/\*.*?\*/|//[^\n]*)|("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])+')''', re.S)
NAME = re.compile(r'(?<![0-9A-Za-z])((?:func|n|loc)_|case_)([0-9A-F]{7,8})(?![0-9A-F])')
HEX = re.compile(r'(?<![0-9A-Za-z_.])0[xX]([0-9A-Fa-f]{5,8})(?![0-9A-Fa-f.pP])')
BARE = re.compile(r'(?<![0-9A-Za-z_.])(00[0-9A-F]{6})(?![0-9A-Za-z_])')


class Table:
    def __init__(self, path):
        self.func, self.addr, self.keep, self.text, self.own = {}, {}, {}, {}, []
        for n, line in enumerate(open(path, encoding='utf-8'), 1):
            line = line.rstrip('\n')
            if not line.strip() or line.startswith('#'): continue
            kind, _, rest = line.partition(' ')
            if kind in ('func', 'addr'):
                a, b = (int(x, 16) for x in rest.split('#')[0].split())
                d = self.func if kind == 'func' else self.addr
                if d.get(a, b) != b: raise SystemExit('%s:%d: %X is there twice' % (path, n, a))
                d[a] = b
            elif kind == 'own': self.own.append(int(rest, 16))
            elif kind == 'keep':
                f, *v = rest.split('#')[0].split()
                self.keep.setdefault(f, set()).update(int(x, 16) for x in v)
            elif kind == 'text':
                f, a, b = (x.replace('\\n', '\n') for x in rest.split(' | '))
                self.text.setdefault(f.strip(), []).append((a, b))
            else: raise SystemExit('%s:%d: what is "%s"?' % (path, n, kind))

    def look(self, v):
        return self.func.get(v, self.addr.get(v))


def convert(rel, s, t, bad):
    """the file's text with this version's addresses. `bad` gets (file, line, number) of what the table does not know."""
    keep = t.keep.get('*', set()) | t.keep.get(rel.rsplit('/', 1)[-1], set()); py = rel.endswith('.py')
    spu = rel.startswith(SPU_CODE); low = SPU_LOW if spu else LOW
    marks = []
    crlf = '\r\n' in s[:4000]
    for a, b in [x for f, v in t.text.items() if ('/' + rel).endswith('/' + f) for x in v]:      # their result is final
        if crlf: a, b = a.replace('\n', '\r\n'), b.replace('\n', '\r\n')
        if a not in s: bad.append((rel, 0, 'text not found: ' + a)); continue
        m = '\x01%d\x02' % len(marks); marks.append(b); s = s.replace(a, m)

    def one(part, at):
        def name(m):
            v = int(m[2], 16); w = t.look(v)
            if w is None:
                if v in keep: return m[0]
                bad.append((rel, s.count('\n', 0, at + m.start()) + 1, m[0])); return m[0]
            return m[1] + '%0*X' % (len(m[2]), w)

        def number(m):
            v = int(m[1], 16)
            if not low <= v < HIGH or v in keep: return m[0]
            w = t.look(v)
            if w is None: bad.append((rel, s.count('\n', 0, at + m.start()) + 1, m[0])); return m[0]
            x = '%0*X' % (len(m[1]), w)
            return m[0][:2] + (x.lower() if m[1] != m[1].upper() else x)

        def bare(m):
            v = int(m[1], 16); w = t.look(v)
            if not LOW <= v < HIGH or v in keep: return m[0]
            if w is None: bad.append((rel, s.count('\n', 0, at + m.start()) + 1, m[0])); return m[0]
            return '%08X' % w
        part = HEX.sub(number, part if spu else NAME.sub(name, part))
        return part if spu else BARE.sub(bare, part)            # NAT(000D9C08, 0)

    if py: out = one(s, 0)
    else:                                                     # comments and texts stay as they are
        out = []; p = 0
        for m in SPLIT.finditer(s): out += [one(s[p:m.start()], p), m[0]]; p = m.end()
        out = ''.join(out) + one(s[p:], p)
    return re.sub('\x01(\\d+)\x02', lambda m: marks[int(m[1])], out)


def names(s, t):
    """a list of all functions"""
    head = [l for l in s.splitlines() if not l.startswith('func_')]
    return '\n'.join(head + ['func_%08X' % a for a in sorted({t.func[int(l[5:], 16)] for l in s.splitlines() if l.startswith('func_') and int(l[5:], 16) in t.func} | set(t.own))]) + '\n'


def sources(root):
    """(path inside the root, does it hold addresses) of all files the build needs"""
    for top in SCOPE:
        for d, dirs, files in os.walk(os.path.join(root, top)):
            rel = os.path.relpath(d, root).replace(os.sep, '/')
            dirs[:] = sorted(x for x in dirs if x not in SKIP_DIRS and not (rel == 'infamous-recomp' and x in LINKED) and not x.startswith(('build', '.', '_')) and not os.path.islink(os.path.join(d, x)))
            for f in sorted(files):
                r = rel + '/' + f
                if f.endswith(SRC): yield r, not f.startswith('stb_') and '/third_party/' not in r and f != 'region_us_addr.h'   # the USA disc's own table
                elif r in HOOKS: yield r, True
                elif top == 'ps3recomp' or f == 'CMakeLists.txt' or '/tools' in rel or f in ('config.toml',): yield r, False


def put(path, data):
    try:
        if open(path, 'rb').read() == data: return 0
    except OSError: pass
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + '.tmp', 'wb') as f: f.write(data)
    os.replace(path + '.tmp', path); return 1


def is_link(path):
    """a symlink or a junction"""
    try: return os.path.islink(path) or bool(getattr(os.lstat(path), 'st_file_attributes', 0) & 0x400)
    except OSError: return False


def mirror(src, dst):
    """dst gets the files of src, with their times, and loses what src does not have. Only what differs is written."""
    seen = set()
    for d, dirs, files in os.walk(src):
        to = os.path.normpath(os.path.join(dst, os.path.relpath(d, src))); os.makedirs(to, exist_ok=True)
        for f in files:
            a, b = os.path.join(d, f), os.path.join(to, f); seen.add(os.path.normcase(b))
            if not os.path.isfile(b) or not filecmp.cmp(a, b, shallow=False): shutil.copy2(a, b)
            elif abs(os.path.getmtime(a) - os.path.getmtime(b)) > 2: shutil.copystat(a, b)      # FAT keeps even seconds
    for d, dirs, files in os.walk(dst):
        for f in files:
            if os.path.normcase(os.path.normpath(os.path.join(d, f))) not in seen: os.remove(os.path.join(d, f))


def link(src, dst):
    """dst shows what is in src: a junction, or a copy on a drive that can't hold one (exFAT, FAT32, a network share)"""
    linked = is_link(dst)
    if not os.path.isdir(src):
        if not linked and os.path.isdir(dst): shutil.rmtree(dst)       # a copy of what is gone
        return
    if linked:
        if os.path.exists(dst) and os.path.samefile(src, dst): return
        os.rmdir(dst) if os.name == 'nt' else os.unlink(dst)
    if linked or not os.path.isdir(dst):
        if os.name != 'nt': return os.symlink(os.path.abspath(src), dst)
        import _winapi
        os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
        try: return _winapi.CreateJunction(os.path.abspath(src), os.path.abspath(dst))
        except OSError: print('this drive can\'t hold a folder link: copying %s (experimental)' % os.path.basename(src))
    mirror(src, dst)


def main():
    if len(sys.argv) < 4: sys.exit(__doc__)
    root, table = os.path.abspath(sys.argv[1]), Table(sys.argv[2]); bad = []
    if sys.argv[3] == '--file':
        rel = os.path.relpath(os.path.abspath(sys.argv[4]), root).replace(os.sep, '/')
        new = convert(rel, open(sys.argv[4], encoding='latin1', newline='').read(), table, bad)
        if not bad: put(sys.argv[5], new.encode('latin1'))
    else:
        out = None if sys.argv[3] == '--check' else os.path.abspath(sys.argv[3]); todo = {}; n = 0
        for rel, code in sources(root):
            data = open(os.path.join(root, rel), 'rb').read()
            if rel in LISTS: data = names(data.decode('latin1'), table).encode('latin1')
            elif code: data = convert(rel, data.decode('latin1'), table, bad).encode('latin1')
            todo[rel] = data
        if not bad and out:
            for rel, data in todo.items(): n += put(os.path.join(out, rel), data)
            for d, dirs, files in os.walk(out):                # what the source tree does not have any more
                r = os.path.relpath(d, out).replace(os.sep, '/')
                dirs[:] = [x for x in dirs if not (r == '.' and x not in SCOPE) and not (r == 'infamous-recomp' and (x in LINKED or x.startswith('build')))]   # never into a link
                for f in files:
                    if (r + '/' + f) not in todo and r != '.': os.remove(os.path.join(d, f)); n += 1
            for d in LINKED: link(os.path.join(root, 'infamous-recomp', d), os.path.join(out, 'infamous-recomp', d))
            for d in SDKS: link(os.path.join(root, d), os.path.join(out, d))
            print('%d files, %d changed' % (len(todo), n))
    if bad:
        for b in bad[:int(os.environ.get('REGION_LIST', '40'))]: print('%s:%d: %s' % b)
        sys.exit('%d number(s) look like European addresses and are not in %s' % (len(bad), sys.argv[2]))


if __name__ == '__main__': main()
