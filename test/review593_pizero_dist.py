#!/usr/bin/env python3
"""(Pi) The Raspberry Pi package in a release: tools/esp32_fw_dist.py and ZIGMon.

  * the release tool reads the arm64 program's marker (chip linux, board rpi-zero2w) and refuses one for another
    processor; the manifest lists it in large_builds (a ZIGMon before 5.92 skips that list: it knows no "linux"),
    never in builds or board_builds; check() says so when it is anywhere else;
  * ZIGMon (esp_gh_manifest) takes the manifest and finds the build; esp_fw_inspect takes the program (and an x86 one
    is refused).

    python3 test/review593_pizero_dist.py < /dev/null

Needs aarch64-linux-gnu-g++ (the cross compiler); without it the test says so and passes nothing else.
"""
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pidist-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


if not shutil.which('aarch64-linux-gnu-g++'):
    print('review593_pizero_dist: no aarch64-linux-gnu-g++ here: skipped')
    sys.exit(0)
r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, CROSS='aarch64-linux-gnu-', OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-arm')))
if not check(r.returncode == 0, 'the arm64 build: ' + (r.stdout + r.stderr)[-1200:]):
    sys.exit(1)
arm = r.stdout.strip().splitlines()[-1]
dist = W / 'dist'
dist.mkdir()
ver = next(l.split('"')[1] for l in (HERE / 'esp32/ZigmonGateway/gw_config.h').read_text().splitlines() if '#define GW_FW_VERSION ' in l)
pkg = dist / ('ZigmonGateway-%s-linux-rpi-zero2w.bin' % ver)
subprocess.run(['aarch64-linux-gnu-strip', '-o', str(pkg), arm], check=True)

sys.path.insert(0, str(HERE / 'tools'))
import esp32_fw_dist as D                                       # noqa: E402

v, chip, proto, build, board = D.inspect_bin_board(pkg.read_bytes())
check(v == ver and chip == 'linux' and board == 'rpi-zero2w', 'the marker: %r' % ((v, chip, board),))
r2 = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                    env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
x86 = Path(r2.stdout.strip().splitlines()[-1]).read_bytes()
try:
    D.inspect_bin_board(x86)
    check(False, 'an x86 program taken by the release tool')
except ValueError:
    pass

subprocess.run([sys.executable, '-I', str(HERE / 'tools/esp32_fw_dist.py'), 'src-zip', str(HERE / 'esp32/ZigmonGateway'),
                str(dist / ('ZigmonGateway-%s.zip' % ver))], check=True, capture_output=True)
(W / 'bw.json').write_text('{}')
r = subprocess.run([sys.executable, '-I', str(HERE / 'tools/esp32_fw_dist.py'), 'manifest', str(dist), str(HERE / 'esp32/ZigmonGateway'),
                    ver, str(W / 'bw.json'), 'linux|rpi-zero2w|%s||linux-arm64|{}' % pkg], capture_output=True, text=True)
check(r.returncode == 0, 'the manifest: ' + r.stderr[-800:])
m = json.loads((dist / 'firmware.json').read_text())
check([b['chip'] for b in m.get('large_builds', [])] == ['linux'] and not m.get('builds') and not m.get('board_builds'),
      'the Pi build in large_builds only: %r' % {k: m.get(k) for k in ('builds', 'board_builds', 'large_builds')})
# check() refuses it anywhere else
probs = [p for p in D.check.__code__.co_consts if isinstance(p, str) and 'Raspberry Pi build' in p]
check(probs, 'check() has the large_builds rule for the Pi build')
# (5.93.0) the release's own esp32/dist, with the Pi package in it, passes check(): no Arduino folder or factory image asked of it
real = HERE / 'esp32/dist'
if any(e.get('chip') == 'linux' for e in json.loads((real / 'firmware.json').read_text()).get('large_builds', [])):
    rb = [x for x in D.check(str(real), str(HERE / 'esp32/ZigmonGateway')) if 'linux' in x]
    check(not rb, 'check() asks nothing an Arduino build needs of the Pi package: %r' % rb)

spec = importlib.util.spec_from_file_location('zigmon', HERE / 'zigmon.py')
Z = importlib.util.module_from_spec(spec)
sys.argv = ['zigmon']
spec.loader.exec_module(Z)
parsed = Z.esp_gh_manifest(json.dumps(m).encode())
builds = parsed.get('builds') if isinstance(parsed, dict) else parsed
check(any(b.get('chip') == 'linux' and b.get('board') == 'rpi-zero2w' for b in (builds or [])), 'ZIGMon finds the Pi build: %r' % parsed)
info = Z.esp_fw_inspect(pkg.read_bytes())
check(info['chip'] == 'linux' and info['board'] == 'rpi-zero2w' and info['version'] == ver, 'ZIGMon reads the program: %r' % info)
try:
    Z.esp_fw_inspect(x86)
    check(False, 'ZIGMon took an x86 program')
except ValueError:
    pass

if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_dist: all good')
