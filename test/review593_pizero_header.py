#!/usr/bin/env python3
"""(Pi) The 40-pin header on the Raspberry Pi build: the GPIO, I2C and 1-Wire modules, the real program:

  * the root helper's i2c and onewire verbs: config.txt blocks of their own (dtoverlay=i2c1; dtoverlay=w1-gpio,gpiopin=N),
    on/off idempotent, the Pirate Audio block and the user's lines untouched, a bad pin refused;
  * the three modules are listed on the Pi (no longer left out);
  * 1-Wire through the kernel's w1 devices (faked in ZGW_W1_DIR): a scan finds the DS18B20, a sensor set up reads its
    temperature (w1_therm's "temperature", millidegrees) as the entity's value;
  * I2C: the bus is GPIO 2/3 on the Pi (other pins refused); GPIO: the Pi's pin rules (GPIO 30 and the HAT EEPROM's
    0/1 refused, 17 taken);
  * install.sh loads i2c-dev at boot.

    python3 test/review593_pizero_header.py < /dev/null

Port 20561. Every name and password is made up.
"""
import http.cookiejar
import importlib.util
import json
import os
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pihdr-'))
GW = 20561
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.2):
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


print('the root helper')
spec = importlib.util.spec_from_file_location('zgwhelper', HERE / 'esp32' / 'linux' / 'pi' / 'zigmon-gw-helper.py')
H = importlib.util.module_from_spec(spec)
spec.loader.exec_module(H)
boot = W / 'boot'
boot.mkdir()
base = '# mine\ndtoverlay=vc4-kms-v3d\n[all]\n'
(boot / 'config.txt').write_text(H.config_pirate(base, True))
a = H.handle({'verb': 'i2c', 'args': {'on': True}}, boot=str(boot))
t = (boot / 'config.txt').read_text()
check(a['ok'] and a['reboot'] and t.count('dtoverlay=i2c1') == 1 and H.BEGIN in t and t.startswith(base.rstrip('\n')), 'i2c on: %r' % t)
check(not H.handle({'verb': 'i2c', 'args': {'on': True}}, boot=str(boot))['reboot'], 'i2c on again: no change')
a = H.handle({'verb': 'onewire', 'args': {'on': True, 'pin': 17}}, boot=str(boot))
t = (boot / 'config.txt').read_text()
check(a['ok'] and 'dtoverlay=w1-gpio,gpiopin=17' in t and 'dtoverlay=i2c1' in t, 'onewire on GPIO 17: %r' % t)
H.handle({'verb': 'onewire', 'args': {'on': True, 'pin': 4}}, boot=str(boot))
t = (boot / 'config.txt').read_text()
check('gpiopin=4' in t and 'gpiopin=17' not in t, 'onewire moved to GPIO 4')
for bad_pin in (1, 28, 'x', True):
    check(not H.handle({'verb': 'onewire', 'args': {'on': True, 'pin': bad_pin}}, boot=str(boot))['ok'], 'a bad 1-Wire pin taken: %r' % bad_pin)
H.handle({'verb': 'i2c', 'args': {'on': False}}, boot=str(boot))
H.handle({'verb': 'onewire', 'args': {'on': False}}, boot=str(boot))
check((boot / 'config.txt').read_text() == H.config_pirate(base, True), 'both off: the file as it was (the Pirate block stays)')
check('i2c-dev' in (HERE / 'esp32' / 'linux' / 'pi' / 'install.sh').read_text(), 'install.sh loads i2c-dev')

r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
w1 = W / 'w1'
(w1 / '28-0000a1b2c3d4').mkdir(parents=True)
(w1 / '28-0000a1b2c3d4' / 'temperature').write_text('21375\n')
(w1 / 'w1_bus_master1').mkdir()
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_W1_DIR=str(w1), ZGW_GPIOCHIP=str(W / 'nochip'), ZGW_I2C_DEV=str(W / 'noi2c'))
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()


def out():
    return ''.join(OUT)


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


try:
    check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'no start: ' + out()[-500:])
    code, s = web('/setup', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf') or 'x'
    print('the modules')
    code, ms = web('/modules')
    ids = {m.get('id') for m in (ms.get('modules') or [])}
    check({'gpio', 'i2c', 'onewire'} <= ids and 'button' not in ids and 'ir' not in ids, 'listed on the Pi: %r' % sorted(ids))

    print('1-Wire')
    code, r = web('/m/onewire/settings', {'enabled': True, 'pin': 4, 'interval_s': 5})
    check(code == 200, 'onewire on: %s %r' % (code, r))
    code, r = web('/m/onewire/x/scan', {})
    check(code in (200, 202), 'scan: %s %r' % (code, r))
    sc = until(lambda: (lambda c, d: d if not d.get('running') and d.get('found') else None)(*web('/m/onewire/x/scan')), 10) or {}
    check([f.get('rom') for f in sc.get('found') or []] == ['28-0000a1b2c3d4'] and sc['found'][0].get('ds18b20') is True, 'found: %r' % sc)
    code, r = web('/m/onewire/settings', {'sensors': [{'name': 'Kitchen', 'rom': '28-0000a1b2c3d4'}]})
    check(code == 200, 'a sensor: %s %r' % (code, r))
    ent = lambda: (web('/state')[1].get('entities') or {}).get('onewire.kitchen') or {}
    st = until(lambda: (lambda e: e if e.get('value') is not None else None)(ent()), 20) or {}
    check(abs((st.get('value') or 0) - 21.375) < 0.01, 'the temperature: %r' % st)
    (w1 / '28-0000a1b2c3d4' / 'temperature').write_text('22500\n')
    st = until(lambda: (lambda e: e if abs((e.get('value') or 0) - 22.5) < 0.01 else None)(ent()), 20) or {}
    check(st, 'the next reading: %r' % ent())

    print('I2C, GPIO')
    code, r = web('/m/i2c/settings', {'sda': 8, 'scl': 9})
    check(code == 400 and 'GPIO 2' in r.get('error', ''), 'I2C on other pins refused: %s %r' % (code, r))
    code, r = web('/m/i2c/settings', {'enabled': True})
    check(code == 200 and proc.poll() is None, 'I2C on (no /dev/i2c-1 here): %s %r' % (code, r))
    for pin, ok in ((30, False), (0, False), (17, True)):
        code, r = web('/m/gpio/settings', {'enabled': True, 'items': [{'name': 'Door', 'pin': pin, 'kind': 'input'}]})
        check((code == 200) == ok, 'GPIO %d: %s %r' % (pin, code, r))
    check(proc.poll() is None, 'still running')
finally:
    proc.terminate()
    try:
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()

if bad:
    print(out()[-1500:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_header: all good')
