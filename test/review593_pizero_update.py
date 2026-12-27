#!/usr/bin/env python3
"""(Pi) Updating the Raspberry Pi build from its Firmware page, the real programs:

  * two builds: the installed one (the version in gw_config.h) and an update (9.9.9, built with another GW_FW_VERSION);
  * the update uploaded as the web page sends it (begin, chunks, finish): written into the other slot
    ($ZGW_DATA/fw/app1), the boot slot set, the program restarts into it, it is on trial and confirms itself (fw/valid);
  * refused: an ESP image, an ELF without the marker, a wrong SHA-256;
  * the starter's safety net: an update that does not come up (a program that ends at once, never confirmed) is
    started 3 times, then the confirmed slot starts again;
  * install.sh resets the boot slot, so a new install bundle's program is the one that runs.

    python3 test/review593_pizero_update.py < /dev/null

Port 20551. Every name and password is made up.
"""
import hashlib
import http.cookiejar
import json
import os
import re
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
W = Path(tempfile.mkdtemp(prefix='zigmon-piupd-'))
GW = 20551
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.1):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = fn()
        except Exception:                                   # noqa: BLE001
            got = None
        if got:
            return got
        time.sleep(step)
    return None


def build(out, extra=''):
    env = dict(os.environ, OUT=str(out))
    if extra:
        env['EXTRA_FLAGS'] = extra
    r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True, env=env)
    if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
        sys.exit(1)
    return r.stdout.strip().splitlines()[-1]


tmp = Path(os.environ.get('TMPDIR', '/tmp'))
A = build(tmp / 'zigmon-gw-linux-test')
B = build(tmp / 'zigmon-gw-linux-upd-999', '-DGW_FW_VERSION="9.9.9"')   # a folder of its own: build.sh keeps objects
base = W / 'opt' / 'zigmon-gw'
base.parent.mkdir(parents=True)
shutil.copy(A, base)
data = W / 'gw'
env = dict(os.environ, ZGW_DATA=str(data), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_BASE=str(base))
proc = subprocess.Popen([str(base)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()


def out():
    return ''.join(OUT)


ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
jar = http.cookiejar.CookieJar()
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(jar))
CSRF = ['x']


def web(path, body=None, raw=None):
    data_ = raw if raw is not None else (None if body is None else json.dumps(body).encode())
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=data_, method='GET' if data_ is None else 'POST',
                               headers={'Content-Type': 'application/octet-stream' if raw is not None else 'application/json',
                                        'X-Gw-Csrf': CSRF[0]})
    try:
        with op.open(q, timeout=30) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')
    except OSError:
        return 0, {}


def send(blob, version, sha=None):
    code, b = web('/fw/begin', {'size': len(blob), 'sha256': sha or hashlib.sha256(blob).hexdigest(), 'version': version, 'chip': 'linux'})
    if code != 200:
        return code, b
    chunk = b.get('chunk') or 16384
    off = 0
    while off < len(blob):
        code, r = web('/fw/chunk?offset=%d' % off, raw=blob[off:off + chunk])
        if code != 200:
            return code, r
        off = r['received']
    return web('/fw/finish', {})


try:
    check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'no start: ' + out()[-500:])
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'

    print('refused images')
    esp = (HERE / 'esp32' / 'dist').glob('ZigmonGateway-*-esp32s3.bin')
    esp = next(iter(sorted(esp)), None)
    if esp:
        code, r = send(esp.read_bytes(), '9.9.9')
        check(code == 400 and 'Raspberry Pi package' in r.get('error', ''), 'an ESP image: %s %r' % (code, r))
    code, r = send(Path('/bin/true').read_bytes(), '9.9.9')
    check(code == 400 and 'marker' in r.get('error', ''), 'an ELF without the marker: %s %r' % (code, r))
    blob = Path(B).read_bytes()
    code, r = send(blob, '9.9.9', sha='0' * 64)
    check(code == 400 and 'SHA-256' in r.get('error', ''), 'a wrong SHA-256: %s %r' % (code, r))

    print('the update')
    code, r = send(blob, '9.9.9')
    check(code == 200, 'finish: %s %r' % (code, r))
    check(until(lambda: (data / 'fw' / 'app1').is_file() and (data / 'fw' / 'boot').read_text().strip() == 'app1', 10),
          'written into app1, boot app1')
    check(until(lambda: out().count('ZIGMon Gateway CLI') >= 2, 20), 'restarted')
    check(until(lambda: 'ZIGMon Gateway 9.9.9' in out(), 10), 'the update runs: ' + out()[-600:])
    code, s = until(lambda: (lambda c, d: (c, d) if c == 200 else None)(*web('/session')), 20) or (0, {})
    check(s.get('fw') == '9.9.9' and s.get('logged_in') is True, 'the session after the update: %r' % s)
    check(until(lambda: (data / 'fw' / 'valid').is_file() and (data / 'fw' / 'valid').read_text().strip() == 'app1', 40),
          'confirmed on trial (fw/valid app1): ' + ' | '.join(l.strip() for l in OUT if ' ota' in l or 'trial' in l))
    code, f = web('/fw')
    check(code == 200 and (f.get('running') or {}).get('version') == '9.9.9', 'the Firmware page: %r' % f.get('running'))
finally:
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()

print('the starter\'s safety net')
shutil.copy('/bin/false', data / 'fw' / 'app0')
(data / 'fw' / 'boot').write_text('app0\n')
for i in range(3):
    r = subprocess.run([str(base)], stdin=subprocess.DEVNULL, capture_output=True, text=True, env=env, timeout=20)
    check(r.returncode != 0 and 'starting app0' in r.stderr, 'start %d: the update tried: %r' % (i + 1, r.stderr[-300:]))
p4 = subprocess.Popen([str(base)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
O4 = []
threading.Thread(target=lambda: [O4.append(l.decode(errors='replace')) for l in p4.stdout], daemon=True).start()
try:
    check(until(lambda: 'ZIGMon Gateway 9.9.9' in ''.join(O4), 15) and 'did not come up in 3 starts' in ''.join(O4),
          'the 4th start: back to the confirmed app1: ' + ''.join(O4)[-500:])
    check((data / 'fw' / 'boot').read_text().strip() == 'app1', 'boot back to app1')
finally:
    p4.terminate()
    try:
        p4.wait(5)
    except Exception:                                       # noqa: BLE001
        p4.kill()

inst = (HERE / 'esp32' / 'linux' / 'pi' / 'install.sh').read_text()
check(re.search(r'rm -f "\$R/var/lib/zigmon-gw/fw/boot"', inst), 'install.sh resets the boot slot')

if bad:
    print(out()[-1500:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_update: all good')
