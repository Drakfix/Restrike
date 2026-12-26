"""Object ids by name. An id is the 0-based line of the name in USRDIR/cache/oid_manifest.txt, and the versions of the
game number them differently, so the asset tools ask here instead of using the European version's numbers."""
import os

MANIFEST = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Infamous (Europe) (Fr,De,Es,It,Nl)',
                        'PS3_GAME', 'USRDIR', 'cache', 'oid_manifest.txt')   # the installer links the player's game there
_ids = None


def oid(name):
    global _ids
    if _ids is None:
        with open(MANIFEST, encoding='latin-1') as f:
            _ids = {}
            for i, line in enumerate(f):
                _ids.setdefault(line.strip().lower(), i)
    if name.lower() not in _ids:
        raise SystemExit('%s is not in %s' % (name, MANIFEST))
    return _ids[name.lower()]
