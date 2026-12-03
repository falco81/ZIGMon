#!/usr/bin/env python3
"""(5.68.2) A package is checked reading its files in the order they lie in it.

The check of a package (zigmon_upgrade.py --inspect, for the dashboard and for
root's upgrade) hashed its files in the order of their names. A .tar.gz cannot
be read backwards: every file asked for before the one just read unpacked the
package again from its start. With the 1408 files of 5.68 that was more than a
minute of a server's time after Upgrade was pressed before anything showed -
and the dashboard's check gives up after two.

Checked here on a package of its own, signed with a key made for the test:
the package is unpacked from its start at most a couple of times, what is said
of it is what it was, a changed file is still refused, and extracting it still
gives every file back."""
import gzip
import hashlib
import importlib.util
import io
import os
import random
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
FAILS = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        FAILS.append(what)


W = Path(tempfile.mkdtemp(prefix='zig-inspect-order-'))
KEYS = W / 'keys'
KEYS.mkdir()
KEY = W / 'test.key'
subprocess.run(['openssl', 'genpkey', '-algorithm', 'ed25519', '-out', str(KEY)], check=True)
subprocess.run(['openssl', 'pkey', '-in', str(KEY), '-pubout', '-out', str(KEYS / 'zigmon-release-test.pub')],
               check=True)
os.environ['ZIGMON_RELEASE_KEYS'] = str(KEYS)

spec = importlib.util.spec_from_file_location('zigmon_upgrade_t', str(HERE / 'deploy' / 'zigmon_upgrade.py'))
up = importlib.util.module_from_spec(spec)
spec.loader.exec_module(up)
check(up.KEYS_DIR == str(KEYS), 'the test key is the one trusted')

VERSION = '9.1.2'
TOP = 'zigmon-%s' % VERSION
rnd = random.Random(5682)


def package(tamper=None):
    """A package with its files laid in it against the order of their names:
    the names last in the alphabet first, as nothing promises they are not."""
    files = {'zigmon.py': ("__version__ = '%s'\nSYSTEM_LEVEL = 1\n" % VERSION).encode(),
             'install.sh': b'#!/bin/sh\n',
             'README.md': ('%s — a test\n\nwords\n' % VERSION).encode()}
    for i in range(160):
        files['web/part%03d.bin' % i] = bytes(rnd.getrandbits(8) for _ in range(3000))
    man = ''.join('%s  %s\n' % (hashlib.sha256(b).hexdigest(), n) for n, b in sorted(files.items()))
    mpath, spath = W / 'MANIFEST', W / 'MANIFEST.sig'
    mpath.write_text(man)
    subprocess.run(['openssl', 'pkeyutl', '-sign', '-inkey', str(KEY), '-rawin', '-in', str(mpath),
                    '-out', str(spath)], check=True)
    if tamper:
        files[tamper] = files[tamper] + b'x'
    out = W / ('pkg-%s.tar.gz' % (tamper or 'good').replace('/', '_'))
    with tarfile.open(str(out), 'w:gz') as tar:
        def add(name, data):
            ti = tarfile.TarInfo('%s/%s' % (TOP, name))
            ti.size = len(data)
            ti.mode = 0o644
            tar.addfile(ti, io.BytesIO(data))
        d = tarfile.TarInfo(TOP)
        d.type = tarfile.DIRTYPE
        d.mode = 0o755
        tar.addfile(d)
        for n in sorted(files, reverse=True):
            add(n, files[n])
        add('MANIFEST', mpath.read_bytes())
        add('MANIFEST.sig', spath.read_bytes())
    return out, files


# how often the package is unpacked again from its start
REWINDS = [0]
_rewind = gzip._GzipReader._rewind


def counted(self):
    REWINDS[0] += 1
    return _rewind(self)


gzip._GzipReader._rewind = counted

good, files = package()
REWINDS[0] = 0
info = up.inspect(str(good))
check(info.get('version') == VERSION, 'the package is read as %s' % VERSION)
check(info.get('signed_by') == 'zigmon-release-test', 'signed by the test key')
check(info.get('files') == len(files), 'every file counted')
check('a test' in (info.get('changelog') or ''), 'its changelog read from README.md')
check(REWINDS[0] <= 3, 'the package is unpacked from its start at most 3 times (here %d) - '
      'not once for every file read out of its order' % REWINDS[0])

# what is extracted is every file, as it was
dest = W / 'out'
dest.mkdir()
REWINDS[0] = 0
up.inspect(str(good), extract_to=str(dest))
check(all((dest / TOP / n).read_bytes() == b for n, b in files.items()), 'extracted: every file as it was signed')
check(REWINDS[0] <= 4, 'extracting it too unpacks it from its start only a few times (here %d)' % REWINDS[0])

# a file changed after it was signed: still refused, whichever it is
for name in ('web/part000.bin', 'zigmon.py', 'web/part159.bin'):
    bad, _f = package(tamper=name)
    try:
        up.inspect(str(bad))
        check(False, 'a changed %s is refused' % name)
    except up.Refused as e:
        check('%s is not the file that was signed' % name in str(e), 'a changed %s is refused (%s)' % (name, e))

# the card says a fetch is going on the moment it is asked for, and while the server says it is
page = (HERE / 'web' / 'index.php').read_text(encoding='utf-8')
zsrc = (HERE / 'zigmon.py').read_text(encoding='utf-8')
check("'fetching': ONLINE_WORK['fetching'] if isinstance(ONLINE_WORK['fetching'], str) else None" in zsrc
      and "ONLINE_WORK['fetching'] = version" in zsrc, 'the server says which version it is fetching')
check(page.count('upWebFetching(host, v, vurl);') == 2, 'Upgrade and Only fetch it say so at once')
check('if (w.fetching) { upWebFetching(host, w.fetching, w.url || o.url); return; }' in page,
      'every redraw while it is fetched says so')
check('@keyframes creep{' in page, 'the creeping bar has its keyframes')

if FAILS:
    print('\n%d FAILED' % len(FAILS))
    sys.exit(1)
print('\nall passed')
