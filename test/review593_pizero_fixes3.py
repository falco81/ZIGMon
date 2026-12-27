#!/usr/bin/env python3
"""(Pi, 1.15.0) The third bug hunt's fixes:

  * the root helper reads a user's authorized_keys as root: a link to /dev/zero, a FIFO, or a .ssh that is a link
    make it neither hang nor fill its memory (no link followed, a plain file only, at most 64 KB);
  * a helper from before the version verb ("not something the helper does") is said as an old helper (version 1,
    run install.sh from the newest bundle), not as "the root helper does not answer";
  * Pirate Audio switched on twice at once, while its start waits on the root helper (the gateway lock let go): the
    second is refused (409, "being switched"), the gateway does not crash, the module ends on; an "off" sent during the
    start is refused the same way, so what runs and what is saved agree; (the fourth bug hunt) so are settings, with or
    without the switch, and nothing of them is saved;
  * the Audio page's paired list: a look that began before a forget does not keep the old list.

    python3 test/review593_pizero_fixes3.py < /dev/null

Port 20584. Every name and address is made up.
"""
import http.cookiejar
import importlib.util
import json
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
PI = HERE / 'esp32' / 'linux' / 'pi'
W = Path(tempfile.mkdtemp(prefix='zigmon-pifix3-'))
GW = 20584
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


spec = importlib.util.spec_from_file_location('zgwhelper3', PI / 'zigmon-gw-helper.py')
H = importlib.util.module_from_spec(spec)
spec.loader.exec_module(H)

print('authorized_keys that is not a plain file')
root = W / 'root'
key = 'ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIGb3dN2l3m0nQ0Qm7y6m8n9oPq1r2s3t4u5v6w7x8y9z test@example'


def keys_in(home, secs=5):
    got = {}
    th = threading.Thread(target=lambda: got.update(k=H.keys_of(str(root), home)), daemon=True)
    t = time.time()
    th.start()
    th.join(secs)
    return got.get('k'), time.time() - t


for name, make in (('zero', lambda p: os.symlink('/dev/zero', str(p))), ('fifo', lambda p: os.mkfifo(str(p)))):
    d = root / 'home' / name / '.ssh'
    d.mkdir(parents=True)
    make(d / 'authorized_keys')
    k, secs = keys_in('/home/' + name)
    check(k == [] and secs < 2, '%s: keys %r after %.1f s' % (name, k, secs))
real = root / 'home' / 'other' / '.ssh'
real.mkdir(parents=True)
(real / 'authorized_keys').write_text(key + '\n')
(root / 'home' / 'linked').mkdir(parents=True)
os.symlink(str(real), str(root / 'home' / 'linked' / '.ssh'))
k, _ = keys_in('/home/linked')
check(k == [], 'a .ssh that is a link was read: %r' % (k,))
k, _ = keys_in('/home/other')
check(k and len(k) == 1 and k[0]['comment'] == 'test@example', 'a plain authorized_keys: %r' % (k,))

# (the fourth bug hunt) .ssh swapped for a link to root's .ssh right after it was looked at: root's keys never read
rootssh = root / 'root' / '.ssh'
rootssh.mkdir(parents=True)
(rootssh / 'authorized_keys').write_text(key.replace('test@example', 'root@example') + '\n')
racer = root / 'home' / 'racer'
(racer / '.ssh').mkdir(parents=True)
(racer / '.ssh' / 'authorized_keys').write_text(key.replace('test@example', 'mine@example') + '\n')
real_lstat, real_open = H.os.lstat, H.os.open
swapped = [False]


def swap_after(fn):
    def w(path, *a, **kw):
        r = fn(path, *a, **kw)
        if not swapped[0] and str(path) == str(racer / '.ssh'):
            swapped[0] = True
            os.rename(str(racer / '.ssh'), str(racer / '.ssh-old'))
            os.symlink(str(rootssh), str(racer / '.ssh'))
        return r
    return w


H.os.lstat, H.os.open = swap_after(real_lstat), swap_after(real_open)
try:
    k = H.keys_of(str(root), '/home/racer')
finally:
    H.os.lstat, H.os.open = real_lstat, real_open
check(swapped[0] and not any(x.get('comment') == 'root@example' for x in (k or [])),
      'a .ssh swapped for a link after its check gave root\'s keys: %r' % (k,))

r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
gwdata = W / 'gw'
(gwdata / 'helper').mkdir(parents=True)
stop = [False]
verbs = []
SLOW = {'pirate-audio': 6.0}


def fake_helper():   # an old helper: no version verb; the HAT's config.txt lines take a while
    d = gwdata / 'helper'
    while not stop[0]:
        p = d / 'request.json'
        try:
            req = json.loads(p.read_text())
            p.unlink()
        except (OSError, ValueError):
            time.sleep(0.05)
            continue
        verbs.append(req.get('verb'))
        time.sleep(SLOW.get(req.get('verb'), 0.1))
        ans = {'id': req.get('id'), 'ok': True, 'error': '', 'reboot': False}
        if req.get('verb') == 'version':
            ans = {'id': req.get('id'), 'ok': False, 'error': 'not something the helper does', 'reboot': False}
        (d / 'result.json.tmp').write_text(json.dumps(ans))
        os.replace(str(d / 'result.json.tmp'), str(d / 'result.json'))


threading.Thread(target=fake_helper, daemon=True).start()
fakebin = W / 'bin'
fakebin.mkdir()
shutil.copy(HERE / 'test' / 'fake_bluetoothctl.py', fakebin / 'bluetoothctl.real')
(fakebin / 'bluetoothctl.real').chmod(0o755)
(fakebin / 'bluetoothctl').write_text('#!/bin/sh\nexec "%s" "$@"\n' % (fakebin / 'bluetoothctl.real'))
(fakebin / 'bluetoothctl').chmod(0o755)
(W / 'bt.json').write_text(json.dumps({'paired': ['AA:BB:CC:11:22:33'], 'connected': [], 'seen': True}))
(W / 'sink').mkdir()
env = dict(os.environ, ZGW_DATA=str(gwdata), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_MAC_SALT='review593f3', PATH=str(fakebin) + ':' + os.environ['PATH'], FAKE_BT_STATE=str(W / 'bt.json'),
           FAKE_BT_LOG=str(W / 'bt.log'), ZGW_AUDIO_SINK=str(W / 'sink'))
env.pop('ZGW_PI_FAKE', None)
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()
ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
CSRF = ['x']


def web(path, body=None, timeout=60):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=timeout) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')
    except Exception as e:                                  # noqa: BLE001  (the gateway crashed)
        return type(e).__name__, {}


def in_thread(path, body):
    box = {}
    th = threading.Thread(target=lambda: box.update(r=web(path, body)), daemon=True)
    th.start()
    return th, box


def pirate_on():
    code, r = web('/modules')
    for m in r.get('modules', []):
        if m.get('id') == 'pirateaudio':
            return m.get('enabled')
    return None


try:
    t0 = time.time()
    while 'ZIGMon Gateway CLI' not in ''.join(OUT) and time.time() - t0 < 15:
        time.sleep(0.1)
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    check(code == 200, 'setup: %s %r' % (code, s))

    print('an old helper')
    t0 = time.time()
    while 'root helper' not in ''.join(OUT) and time.time() - t0 < 15:
        time.sleep(0.2)
    log = ''.join(OUT)
    check('the root helper is version 1, this firmware needs' in log, 'an old helper is said as old: %r' %
          [l for l in log.splitlines() if 'root helper' in l])
    check('does not answer' not in log, 'an old helper said as not answering')

    print('Pirate Audio switched on twice at once')
    check(pirate_on() is False, 'Pirate Audio is off at the start: %r' % pirate_on())
    a, ra = in_thread('/m/pirateaudio/enabled', {'enabled': True})
    time.sleep(1.5)
    code2, r2 = web('/m/pirateaudio/enabled', {'enabled': True}, timeout=30)
    code3, r3 = web('/m/pirateaudio/enabled', {'enabled': False}, timeout=30)
    # (the fourth bug hunt) a setting sent with or without the switch while it starts: refused, and not saved either
    code4, r4 = web('/m/pirateaudio/settings', {'enabled': True, 'brightness': 17}, timeout=30)
    code5, r5 = web('/m/pirateaudio/settings', {'brightness': 18}, timeout=30)
    a.join(30)
    check(code4 == 409 and 'being switched' in json.dumps(r4), 'settings with the switch during the start: %s %r' % (code4, r4))
    check(code5 == 409 and 'being switched' in json.dumps(r5), 'settings alone during the start: %s %r' % (code5, r5))
    code6, r6 = web('/m/pirateaudio')
    check(json.dumps(r6).find('"brightness": 17') < 0 and json.dumps(r6).find('"brightness": 18') < 0,
          'a refused setting was saved: %r' % {k: v for k, v in (r6.get('values') or r6).items() if k == 'brightness'})
    check(ra.get('r', (0,))[0] == 200, 'the first switch: %r' % (ra.get('r'),))
    check(code2 == 409 and 'being switched' in json.dumps(r2), 'the second "on" during the start: %s %r' % (code2, r2))
    check(code3 == 409 and 'being switched' in json.dumps(r3), 'an "off" during the start: %s %r' % (code3, r3))
    time.sleep(0.5)
    check(proc.poll() is None, 'the gateway exited (%r)' % proc.poll())
    check(pirate_on() is True, 'Pirate Audio ends on: %r' % pirate_on())
    check(verbs.count('pirate-audio') == 1, 'the HAT set up %d times' % verbs.count('pirate-audio'))

    print('the paired list and a forget')
    code, r = web('/m/audio/enabled', {'enabled': True})
    check(code == 200, 'audio on: %s %r' % (code, r))
    (fakebin / 'bluetoothctl').write_text('#!/bin/sh\nFAKE_BT_SLOW=3 exec "%s" "$@"\n' % (fakebin / 'bluetoothctl.real'))
    th, box = in_thread('/m/audio/x/bt_paired', None)
    time.sleep(4)                                           # the list is read (3 s), its info is being read
    code, r = web('/m/audio/x/bt_forget', {'mac': 'aa:bb:cc:11:22:33'})
    check(code == 200, 'forget: %s %r' % (code, r))
    th.join(30)
    code, r = web('/m/audio/x/bt_paired')
    check(code == 200 and r.get('paired') == [], 'after a forget, the list still has it: %s %r' % (code, r))
finally:
    stop[0] = True
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()

if bad:
    print(''.join(OUT)[-2500:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_fixes3: all good')
