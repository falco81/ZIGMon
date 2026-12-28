"""(5.87.0) The Arduino source package outgrew 8 MiB, the most ZIGMon up to 5.86 accepts under firmware.json
'source' - and an older ZIGMon that rejects 'source' refuses the whole manifest, so it could no longer update
any gateway from GitHub. The package now sits under 'source_zip' (read first, up to 32 MiB), and under 'source'
too only while it fits the old limit. Checks: this ZIGMon reads the real dist manifest and its source; a manifest
with only 'source' still reads; ZIGMon 5.86.1 reads the real dist manifest (its builds, no source); the dist
check refuses a 'source' over 8 MiB."""
import json
import os
import ssl
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
import zigmon  # noqa: E402

FAILS = []


def check(ok, what):
    if not ok:
        FAILS.append(what)
        print('FAILED:', what)
    return ok


raw = (HERE / 'esp32/dist/firmware.json').read_bytes()
man = json.loads(raw)
size = man['source_zip']['size']
print('the real manifest: source package %d bytes' % size)
try:
    got = zigmon.esp_gh_manifest(raw)
    check(got['source'] and got['source']['file'] == man['source_zip']['file'] and got['source']['size'] == size,
          'the source package read: %r' % got['source'])
    check(len(got['builds']) >= 2, 'the builds read: %r' % got['builds'])
except ValueError as e:
    check(False, 'this ZIGMon refuses the real manifest: %s' % e)

print('a manifest with only "source" (older dist) still reads')
old_style = dict(man)
del old_style['source_zip']
old_style['source'] = dict(man['source_zip'], size=1234)
got = zigmon.esp_gh_manifest(json.dumps(old_style).encode())
check(got['source'] and got['source']['size'] == 1234, 'old-style source: %r' % got['source'])

print('a source_zip over 32 MiB is refused')
big = dict(man)
big['source_zip'] = dict(man['source_zip'], size=33 * 1024 * 1024)
try:
    zigmon.esp_gh_manifest(json.dumps(big).encode())
    check(False, 'a 33 MiB source package taken')
except ValueError as e:
    check('source package' in str(e), 'the 33 MiB refusal: %s' % e)

print('"source" stays out of the manifest while the package is over 8 MiB')
if size > 8 * 1024 * 1024:
    check('source' not in man, 'the real manifest has "source" over 8 MiB: %r' % man.get('source'))
else:
    check(man.get('source') == man['source_zip'], '"source" and "source_zip" differ')

print('ZIGMon 5.86.1 reads the real manifest')
old_src = subprocess.run(['git', 'show', '11ff9c2:zigmon.py'], cwd=str(HERE), capture_output=True, text=True).stdout
if check('def esp_gh_manifest' in old_src, 'ZIGMon 5.86.1 is not in git (11ff9c2)'):
    old_path = Path(os.environ.get('TMPDIR', '/tmp')) / ('zigmon_5861_%d.py' % os.getpid())
    old_path.write_text(old_src)
    try:
        import importlib.util
        spec = importlib.util.spec_from_file_location('zigmon_5861', str(old_path))
        old = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(old)
        try:
            om = old.esp_gh_manifest(raw)
            # (5.92) builds over 4 MB are in "large_builds", which 5.86.1 skips (and must, not refuse the manifest)
            # (5.94) and the Pico 2 W too, small as it is: a chip 5.86.1 does not know
            small = [b for b in got['builds'] if b.get('size', 0) <= 4 * 1024 * 1024 and b.get('chip') != 'rp2350']
            check(len(om['builds']) == len(small), 'ZIGMon 5.86.1 builds: %r' % om['builds'])
            check(om['source'] is None or om['source']['size'] <= 8 * 1024 * 1024, 'ZIGMon 5.86.1 source: %r' % om['source'])
        except ValueError as e:
            check(False, 'ZIGMon 5.86.1 refuses the real manifest: %s' % e)
    finally:
        old_path.unlink()

print('the dist check refuses a "source" over 8 MiB')
sys.path.insert(0, str(HERE / 'tools'))
import esp32_fw_dist  # noqa: E402
check(getattr(esp32_fw_dist, 'SRC_OLD_MOST', None) == 8 * 1024 * 1024, 'the dist tool has no 8 MiB limit for "source"')
tmp = Path(os.environ.get('TMPDIR', '/tmp')) / ('distchk_%d' % os.getpid())
tmp.mkdir()
try:
    for f in (HERE / 'esp32/dist').iterdir():
        (tmp / f.name).symlink_to(f)
    (tmp / 'firmware.json').unlink()
    bad = dict(man)
    bad['source'] = dict(man['source_zip'], size=9 * 1024 * 1024)
    (tmp / 'firmware.json').write_text(json.dumps(bad, indent=1) + '\n')
    r = subprocess.run([sys.executable, '-I', str(HERE / 'tools/esp32_fw_dist.py'), 'check', str(tmp),
                        str(HERE / 'esp32/ZigmonGateway')], capture_output=True, text=True)
    check(r.returncode != 0 and '8 MiB' in (r.stdout + r.stderr), 'the dist check took a 9 MiB "source": %s' % (r.stdout + r.stderr)[-400:])
    r = subprocess.run([sys.executable, '-I', str(HERE / 'tools/esp32_fw_dist.py'), 'check', str(HERE / 'esp32/dist'),
                        str(HERE / 'esp32/ZigmonGateway')], capture_output=True, text=True)
    check(r.returncode == 0, 'the dist check refuses the real dist: %s' % (r.stdout + r.stderr)[-400:])
finally:
    for f in tmp.iterdir():
        f.unlink()
    tmp.rmdir()

if FAILS:
    print('%d FAILED' % len(FAILS))
    sys.exit(1)
print('all good')
