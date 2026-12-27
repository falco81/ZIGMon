#!/usr/bin/env python3
"""(Pi, 1.15.0) A program the gateway waits on never holds every other request up:

  * the System page's SSH card asks the root helper (none answers here: it waits its 30 s), and meanwhile another
    page call (/api/session, /api/modules) answers at once - the gateway lock is let go while the helper runs;
  * the Audio page's paired list asks bluetoothctl (a slow fake: 4 s a call), and meanwhile the same calls answer at
    once; a second look within 10 s comes from the kept list (no bluetoothctl run at all).

    python3 test/review593_pizero_lock.py < /dev/null

Port 20583. Every name and address is made up.
"""
import http.cookiejar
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
W = Path(tempfile.mkdtemp(prefix='zigmon-pilock-'))
GW = 20583
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
fakebin = W / 'bin'
fakebin.mkdir()
shutil.copy(HERE / 'test' / 'fake_bluetoothctl.py', fakebin / 'bluetoothctl')
(fakebin / 'bluetoothctl').chmod(0o755)
(W / 'bt.json').write_text(json.dumps({'paired': ['AA:BB:CC:11:22:33'], 'connected': [], 'seen': True}))
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_MAC_SALT='review593l', PATH=str(fakebin) + ':' + os.environ['PATH'], FAKE_BT_STATE=str(W / 'bt.json'),
           FAKE_BT_LOG=str(W / 'bt.log'), ZGW_AUDIO_SINK=str(W / 'sink'))
(W / 'sink').mkdir()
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


def timed(path):
    t = time.time()
    try:
        code, _ = web(path, timeout=20)
    except Exception as e:                                  # noqa: BLE001  (the old code: held up past the timeout)
        code = type(e).__name__
    return code, time.time() - t


def while_slow(slow_path, label):
    """slow_path runs in a thread; the other calls are timed meanwhile"""
    done = {}
    def slow():
        try:
            done.update(r=web(slow_path))
        except Exception as e:                              # noqa: BLE001
            done.update(r=(type(e).__name__, {}))
    th = threading.Thread(target=slow, daemon=True)
    th.start()
    time.sleep(1.5)
    for p in ('/session', '/modules'):
        code, secs = timed(p)
        check(code == 200 and secs < 1.5, '%s: %s answered in %.1f s while %s ran (code %s)' % (label, p, secs, slow_path, code))
    return th, done


try:
    t0 = time.time()
    while 'ZIGMon Gateway CLI' not in ''.join(OUT) and time.time() - t0 < 15:
        time.sleep(0.1)
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    check(code == 200, 'setup: %s %r' % (code, s))

    print('the root helper (no one answers it)')
    th, done = while_slow('/system/ssh', 'the helper')
    th.join(40)
    check(done.get('r', (0,))[0] == 400, 'the SSH card says the helper did not answer: %r' % (done.get('r'),))

    print('bluetoothctl (slow)')
    code, r = web('/m/audio/enabled', {'enabled': True})
    check(code == 200, 'audio on: %s %r' % (code, r))
    time.sleep(1)
    # the fake reads FAKE_BT_SLOW from its own environment: the gateway's, so a wrapper sets it
    real = fakebin / 'bluetoothctl.real'
    shutil.move(str(fakebin / 'bluetoothctl'), str(real))
    (fakebin / 'bluetoothctl').write_text('#!/bin/sh\nFAKE_BT_SLOW=4 exec "%s" "$@"\n' % real)
    (fakebin / 'bluetoothctl').chmod(0o755)
    th, done = while_slow('/m/audio/x/bt_paired', 'bluetoothctl')
    th.join(60)
    code, r = done.get('r', (0, {}))
    check(code == 200 and [x['mac'] for x in r.get('paired', [])] == ['AA:BB:CC:11:22:33'], 'the paired list: %s %r' % (code, r))
    n = len((W / 'bt.log').read_text().splitlines())
    t = time.time()
    code, r = web('/m/audio/x/bt_paired')
    check(code == 200 and time.time() - t < 1.5 and len(r.get('paired', [])) == 1, 'a second look within 10 s: %.1f s %r' % (time.time() - t, r))
    check(len((W / 'bt.log').read_text().splitlines()) == n, 'the second look ran bluetoothctl')
finally:
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()

if bad:
    print(''.join(OUT)[-1500:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_lock: all good')
