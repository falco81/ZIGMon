#!/usr/bin/env python3
"""(1.15.9) Safe mode lets a module be switched off - the way out of a module that crashes the gateway at its start.

A gateway that crashed three times within a minute starts in safe mode: the network and its web page, no module. Before,
every switch answered "restart normally first", so a module that crashed it at its start (an M5Stack Core2 with Audio)
could not be switched off: Restart normally ran it again, and it crashed again. Now in safe mode a module is switched
OFF (kept so; switching ON still waits for a normal start), and after Restart normally it stays off. The Raspberry Pi
build (esp32/linux) stands in for the ESP32: three unclean ends (SIGKILL) within a minute make its safe mode.

Fails before: POST /api/m/<id>/enabled {"enabled": false} was 409 in safe mode.

    TMPDIR=/tmp/zp python3 test/review5953_safe_off.py < /dev/null
"""
import http.cookiejar
import json
import os
import signal
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-safeoff-'))
GW = 20598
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
data = W / 'gw'
env = dict(os.environ, ZGW_DATA=str(data), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'))
ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
CSRF = ['x']


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=30) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def start():
    p = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    out = []
    threading.Thread(target=lambda: [out.append(x.decode(errors='replace')) for x in p.stdout], daemon=True).start()
    t0 = time.time()
    while 'ZIGMon Gateway CLI' not in ''.join(out) and time.time() - t0 < 20:
        time.sleep(0.1)
    return p, out


proc = None
try:
    proc, out = start()
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    code, _ = web('/m/led/enabled', {'enabled': True})
    check(code == 200, 'led switched on: %s' % code)
    # three unclean ends within a minute: the fourth start is in safe mode
    for _ in range(4):
        time.sleep(1.5)                                  # its boot record written
        proc.send_signal(signal.SIGKILL)
        proc.wait(5)
        proc, out = start()
        if 'SAFE MODE' in ''.join(out):
            break
    code, st = web('/session')
    log = ''.join(out)
    check('SAFE MODE' in log, 'safe mode after the crashes: %r' % [x for x in log.splitlines() if 'health' in x or 'SAFE' in x][:6])
    code, s = web('/login', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or CSRF[0]
    code, r1 = web('/m/led/enabled', {'enabled': True})
    check(code == 409 and 'normal restart' in str(r1.get('error')), 'switched ON in safe mode: %s %r' % (code, r1))
    code, r2 = web('/m/led/enabled', {'enabled': False})
    check(code == 200, 'switched OFF in safe mode: %s %r' % (code, r2))
    check('switched off by' in ''.join(out) and 'in safe mode' in ''.join(out), 'said in the log')
    # Restart normally: it stays off
    code, lv = web('/recovery/leave-safe', {})
    check(code == 200, 'Restart normally: %s %r' % (code, lv))
    time.sleep(2)
    proc.send_signal(signal.SIGTERM)
    try:
        proc.wait(10)
    except subprocess.TimeoutExpired:
        proc.kill()
    proc, out = start()
    code, s = web('/login', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or CSRF[0]
    log = ''.join(out)
    check('SAFE MODE' not in log, 'still in safe mode after a normal restart: %r' % log[-600:])
    code, mods = web('/modules')
    led = next((m for m in mods.get('modules', []) if m.get('id') == 'led'), {})
    check(led.get('enabled') is False and 'led 1.' in log and 'is off' in log, 'led stays off after the normal restart: %r' % led)
finally:
    if proc is not None and proc.poll() is None:
        proc.kill()

print('review5953 safe mode switches a module off: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
