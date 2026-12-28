#!/usr/bin/env python3
"""(Pi) The gateway built for Linux (the Raspberry Pi Zero 2 W, esp32/linux/), as a real program, against ZIGMon's
real code: no fake gateway.

  * esp32/linux/build.sh builds it for this machine (the same sketch, -DGW_BOARD=GW_BOARD_RPIZERO2W);
  * it starts with an empty data folder but the SD card's first start values (firstboot.json): a certificate made, the
    HTTPS server on ZGW_HTTPS_PORT, the CLI on stdin; the name, host name, time zone and admin password taken, what
    was and was not applied in its log (never the password), the file deleted;
  * `pair` on its CLI gives a code; ZIGMon probes the address (the fingerprint the CLI shows), pairs with the code,
    holds the long poll (online), Detect lists its modules and entities with the Pi's board id and name;
  * a command from ZIGMon's dashboard (the status LED off) answers 202 and its result comes back as an event over the
    long poll;
  * identify from ZIGMon blinks the Pi's ACT LED (a folder standing for /sys/class/leds/ACT: its trigger taken over,
    its brightness written);
  * the web UI's page is served (gzip, the CSP header);
  * silent mode set from ZIGMon darkens it, the status LED lights it again after;
  * a reboot asked by ZIGMon: the program replaces itself, comes back with a new boot id, its settings (the pairing key)
    kept in its NVS file, and ZIGMon is online with it again without pairing.

    python3 test/review593_pizero.py < /dev/null

Ports 20390 (ZIGMon's API) and 20391 (the gateway). Every name and number here is made up.
"""
import gzip
import json
import os
import re
import socket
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
W = Path(tempfile.mkdtemp(prefix='zigmon-pizero-'))
API_PORT, GW_PORT = 20390, 20391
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


def port_free(port):
    for _ in range(60):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


for p in (API_PORT, GW_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

# ---- 1. the build --------------------------------------------------------------------------------------------------
print('the Linux build')
env = dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test'))
r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True, env=env)
if not check(r.returncode == 0, 'esp32/linux/build.sh: %s' % (r.stdout[-2000:] + r.stderr[-2000:])):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
check(os.access(BIN, os.X_OK), 'no program: %r' % BIN)

# ---- 2. the gateway, started ---------------------------------------------------------------------------------------
print('the gateway')
ACT = W / 'act'
ACT.mkdir()
(ACT / 'trigger').write_text('[mmc0] none\n')
(ACT / 'brightness').write_text('0\n')
# the SD card's first start values, as zigmon-gw-firstboot.py leaves them (test/review593_pizero_firstboot.py)
(W / 'gw').mkdir()
FB = W / 'gw' / 'firstboot.json'
FB.write_text(json.dumps({'name': 'Kitchen Pi', 'hostname': 'kitchen-pi', 'admin_password': 'admin pass 12',
                          'timezone': 'Europe/Prague', 'tz_posix': 'CET-1CEST,M3.5.0,M10.5.0/3', 'wifi_ssid': 'Home',
                          'applied': ['Wi-Fi: Home'], 'problems': ['static_ip: an address with its prefix']}))
FB.chmod(0o600)
genv = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW_PORT), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(ACT),
            ZGW_MAC_SALT='review593')
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=genv)
OUT = []


def reader():
    for line in proc.stdout:
        OUT.append(line.decode(errors='replace'))


threading.Thread(target=reader, daemon=True).start()


def out():
    return ''.join(OUT)


def cli(line):
    proc.stdin.write((line + '\n').encode())
    proc.stdin.flush()


check(until(lambda: 'ZIGMon Gateway CLI' in out(), 15), 'the CLI never came: %s' % out()[-1500:])
check('board rpi-zero2w' in out() and 'Raspberry Pi Zero 2 W' in out(), 'the board at boot: %s' % out()[:600])
check(until(lambda: 'listening on :443' in out(), 5), 'the HTTPS server: %s' % out()[-800:])

print('the SD card\'s first start values')
check(until(lambda: 'the admin password set from the SD card' in out(), 5), 'the admin password: %s' % out()[-800:])
for want in ('from the SD card: Wi-Fi: Home', 'from the SD card, NOT applied: static_ip:', 'name: Kitchen Pi',
             'host name: kitchen-pi', 'time zone: Europe/Prague'):
    check(want in out(), 'not in the log: %r' % want)
check(not FB.exists(), 'firstboot.json left behind')
check('admin pass 12' not in out(), 'the admin password in the log')

# the web UI's page, as a browser gets it
ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
try:
    with urllib.request.urlopen(urllib.request.Request('https://127.0.0.1:%d/' % GW_PORT, headers={'Accept-Encoding': 'gzip'}),
                                context=ctx, timeout=10) as rr:
        page = rr.read()
        enc = rr.headers.get('Content-Encoding')
        csp = rr.headers.get('Content-Security-Policy') or ''
    html = gzip.decompress(page) if enc == 'gzip' else page
    check(rr.status == 200 and b'<html' in html.lower() and 'script-src' in csp, 'the page: %s %s %r' % (rr.status, enc, csp[:80]))
except Exception as e:                                      # noqa: BLE001
    check(False, 'the page: %r' % e)

# (1.15.5) a clean flash: every module starts off; the status LED is switched on here for the checks below
n0 = len(out())
cli('modules')
check(until(lambda: 'localrules' in out()[n0:] and 'yeelock' in out()[n0:], 5), 'the modules list: %s' % out()[-800:])
time.sleep(0.3)
mlines = [l for l in out()[n0:].splitlines() if re.match(r'^[a-z0-9]+ \d+\.\d+\.\d+ - ', l)]
on = [l.split()[0] for l in mlines if not l.rstrip().endswith('[off]')]
check(len(mlines) >= 8 and not on, 'a clean flash: modules on: %r of %r' % (on, [l.split()[0] for l in mlines]))
cli('led enable')
check(until(lambda: 'led is on' in out() or 'led started' in out(), 5), 'led enable: %s' % out()[-400:])

cli('pair')
m = until(lambda: re.search(r'Pairing code:\s+(\d{6})', out()), 5)
check(m, 'no pairing code: %s' % out()[-600:])
CODE = m.group(1) if m else ''
fpm = re.search(r'Fingerprint:\s+([0-9A-F:]{95})', out())
CLI_FP = fpm.group(1).replace(':', '').lower() if fpm else ''
check(len(CLI_FP) == 64, 'the fingerprint on the CLI: %r' % CLI_FP)
check(CODE not in out().split('Pairing code:')[0], 'the code was logged before it was shown')

# ---- 3. ZIGMon ------------------------------------------------------------------------------------------------------
print('ZIGMon pairs with it')
sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'heating_enforce': 'never'})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=40) as rr:
            return rr.status, json.loads(rr.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def events():
    d.store.flush(10)
    with d.store.lock:
        return [x[0] for x in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


ADDR = '127.0.0.1:%d' % GW_PORT
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(S, 'the sign-in')
    code, pr = call('/api/esp', {'action': 'probe', 'address': ADDR}, S)
    check(code == 200 and pr.get('fingerprint') == CLI_FP, 'probe: %s %r (the CLI said %s)' % (code, pr, CLI_FP))
    code, po = call('/api/esp', {'action': 'pair', 'address': ADDR, 'code': CODE, 'fingerprint': CLI_FP,
                                 'confirmed': True, 'name': 'Pi kitchen'}, S)
    GWID = po.get('id') or ''
    check(code == 200 and re.fullmatch(r'[0-9a-f]{12}', GWID), 'pairing: %s %r' % (code, po))
    check(until(lambda: 'paired with ZIGMon' in out(), 5), 'the gateway did not say it was paired: %s' % out()[-500:])

    def gwrow():
        return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == GWID), None)

    g = until(lambda: (gwrow() or {}).get('online') is True and gwrow(), 15)
    check(g, 'not online after pairing: %r' % gwrow())
    g = g or {}
    check(g.get('board') == 'rpi-zero2w' and g.get('board_name') == 'Raspberry Pi Zero 2 W', 'the board: %r %r' %
          (g.get('board'), g.get('board_name')))
    check((g.get('hello') or {}).get('model') == 'linux' and (g.get('hello') or {}).get('identify') is True
          and (g.get('hello') or {}).get('name') == 'Kitchen Pi', 'the hello: %r' % g.get('hello'))
    BOOT0 = g.get('boot')

    print('detect')
    code, dt = call('/api/esp', {'action': 'detect', 'id': GWID}, S)
    mods = [mm['id'] for mm in dt.get('modules') or []]
    check(code == 200 and 'led' in mods and 'audio' in mods and 'wifisniff' not in mods and 'ir' not in mods and dt.get('entities', 0) >= 1, 'detect: %s %r' % (code, mods))
    check(not any(mm in mods for mm in ('blehid', 'lightremote', 'efr32radio', 'tiradio', 'screen')),
          'a module the Linux build does not have: %r' % mods)
    # (Pi) BlueZ: the BLE modules and the locks are there
    check(all(mm in mods for mm in ('yeelock', 'tuyalock', 'blesense', 'blepresence', 'blesniff', 'bleproxy')),
          'the BLE modules over BlueZ: %r' % mods)

    print('a command, its result over the long poll')
    LST = 'esp:%s:led.status' % GWID
    code, co = call('/api/esp/command', {'id': LST, 'action': 'off', 'confirmed': True}, S)
    check(code == 202, 'the command: %s %r' % (code, co))
    check(until(lambda: any(e.startswith('Status LED: switched off') for e in events()), 10),
          'the result event: %r' % events()[-4:])

    print('identify: the ACT LED')
    seen = set()
    code, io = call('/api/esp', {'action': 'identify', 'id': GWID, 'seconds': 3}, S)
    check(code == 200, 'identify: %s %r' % (code, io))
    end = time.time() + 4
    while time.time() < end:
        seen.add((ACT / 'brightness').read_text()[:1])
        time.sleep(0.02)
    check('1' in seen and '0' in seen, 'the ACT LED did not blink: %r' % seen)
    check((ACT / 'trigger').read_text().strip() == 'none', 'the kernel\'s trigger not taken over: %r' % (ACT / 'trigger').read_text())

    print('silent mode: the ACT LED dark')
    call('/api/esp/command', {'id': LST, 'action': 'on', 'confirmed': True}, S)   # the status LED back on
    check(until(lambda: (ACT / 'brightness').read_text()[:1] == '1', 8), 'the status LED never lit the ACT LED')
    d.esp_config_set(GWID, 'system', {'silent_mode': 'always'}, by='the test')
    time.sleep(1.5)
    lit = set()
    for _ in range(60):
        lit.add((ACT / 'brightness').read_text()[:1])
        time.sleep(0.02)
    check(lit == {'0'}, 'the ACT LED in silent mode: %r' % lit)
    d.esp_config_set(GWID, 'system', {'silent_mode': 'off'}, by='the test')

    print('a reboot from ZIGMon')
    d.esp_system(GWID, 'reboot', by='the test')
    g2 = until(lambda: (gwrow() or {}).get('online') is True and (gwrow() or {}).get('boot') not in (None, '', BOOT0) and gwrow(), 30)
    check(g2, 'not back after the reboot: %r' % gwrow())
    check(until(lambda: out().count('ZIGMon Gateway CLI') >= 2, 10), 'the program did not start again: %s' % out()[-600:])
    check('id %s' % GWID in out().split('ZIGMon Gateway CLI')[-2], 'another id after the reboot')
    check(proc.poll() is None, 'the process ended instead of replacing itself')
    check(os.path.exists(W / 'gw' / 'nvs.bin'), 'no settings file')
finally:
    try:
        proc.terminate()
        proc.wait(5)
    except Exception:                                       # noqa: BLE001
        proc.kill()
    api.stop() if hasattr(api, 'stop') else None

check(proc.returncode == 0, 'the gateway did not end cleanly on SIGTERM: %r' % proc.returncode)
check(not os.path.exists(W / 'gw' / 'running'), 'the running mark left after a clean stop')
for line in OUT:
    check(CODE not in line or 'Pairing code:' in line, 'the pairing code in a log line: %r' % line)
if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero: all good')
