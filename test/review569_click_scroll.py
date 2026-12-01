#!/usr/bin/env python3
"""5.62.3: a press on a card's control leaves the page where it was, against the daemon with fakes
(test/mocktv.py, test/mockesp.py), eighty Zigbee thermometers and php -S (Playwright).

  * the Sensors page scrolled down, the Samsung TV's card in the middle of the window: its arrows,
    OK, the volume, mute, Back / Home / Source, the apps and the power pressed again and again
    while the house keeps reporting (every card's "12 s ago", a temperature, the TV's own state
    and "On for 6 min · remote ready", the apps coming in) - the page does not move (2 px);
  * the same on the locks (Open / Unlock / Lock, the refresh) and on a thermometer card's menu;
  * a card drawn again under the pointer or the focus keeps the button pressed (its replacement
    takes the focus back) and the page keeps its place even where the new card is shorter for a
    moment;
  * the render of the Sensors page with eighty cards, all of it and with one card changed;
  * desktop (2000 x 1100) and a phone (390 x 844).

    python3 test/review569_click_scroll.py < /dev/null
    KEEP=1 python3 test/review569_click_scroll.py < /dev/null   # holds the servers for a hand at it

Ports 23960 (the API), 23961 (php -S), 23962 (the fake gateway), 23963-23965 (the fake Samsung).
Every name and number is made up.
"""
import json
import os
import random
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-clickscroll-'))
API_PORT, PHP_PORT, GW_PORT = 23960, 23961, 23962
SAM = (23963, 23964, 23965)
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def port_free(port, udp=False):
    for _ in range(60):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM if udp else socket.SOCK_STREAM)
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


def until(fn, secs=10.0, step=0.05):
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


for p in (API_PORT, PHP_PORT, GW_PORT, SAM[0], SAM[1]):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)
if not port_free(SAM[2], udp=True):
    print('port %d (udp) stays busy' % SAM[2])
    sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402
import mocktv                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.TV_POLL_S = 1.0
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 6
gw = mockesp.FakeGateway(GW_PORT)
gw.start()
sam = mocktv.FakeTV(*SAM).start()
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
        with urllib.request.urlopen(req, timeout=40) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


# ---- the house: eighty thermometers, some with a battery and some without ---------------------------
NAMES = ['Room %02d thermometer' % i for i in range(1, 81)]
devs = [{'ieee_address': '0x%016x' % (0x1000 + i), 'friendly_name': n, 'type': 'EndDevice',
         'definition': {'model': 'WSDCGQ11LM', 'vendor': 'Aqara', 'description': 'thermometer',
                        'exposes': [{'type': 'numeric', 'property': 'temperature', 'name': 'temperature', 'unit': '°C'},
                                    {'type': 'numeric', 'property': 'humidity', 'name': 'humidity', 'unit': '%'},
                                    {'type': 'numeric', 'property': 'battery', 'name': 'battery', 'unit': '%'}]}}
        for i, n in enumerate(NAMES)]
d.handle_zigbee('bridge/devices', json.dumps(devs).encode())
d.devices_settled(10)
for i, n in enumerate(NAMES):
    d.handle_zigbee(n, json.dumps({'temperature': 20 + (i % 7) / 2.0, 'humidity': 40 + i % 9, 'battery': 60 + i % 40,
                                   'linkquality': 90 + i}).encode())

STOP = threading.Event()


def reports():
    # the house keeps talking: a temperature every 150 ms, so a card is built again all the time
    rnd = random.Random(7)
    while not STOP.is_set():
        n = rnd.choice(NAMES)
        try:
            d.handle_zigbee(n, json.dumps({'temperature': round(19 + rnd.random() * 5, 1), 'humidity': rnd.randint(35, 60),
                                           'battery': rnd.randint(50, 99), 'linkquality': rnd.randint(60, 200)}).encode())
        except Exception:                                   # noqa: BLE001
            pass
        STOP.wait(0.15)


php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(S, 'the sign-in')
    # the gateway with its locks
    code, out = call('/api/esp', {'action': 'probe', 'address': '127.0.0.1:%d' % GW_PORT}, S)
    code, out = call('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.new_code(),
                                  'fingerprint': out.get('fingerprint'), 'confirmed': True, 'name': 'Hall'}, S)
    check(code == 200, 'the gateway paired: %s %r' % (code, out))
    GWID = mockesp.GW_ID
    call('/api/esp', {'action': 'detect', 'id': GWID}, S)
    # the Samsung, paired, its favourites
    code, out = call('/api/tv', {'action': 'add', 'address': '127.0.0.1', 'name': 'Living room TV', 'ws_port': SAM[0],
                                 'http_port': SAM[1], 'wol_address': '127.0.0.1', 'wol_port': SAM[2]}, S)
    TVID = out.get('id')
    call('/api/tv', {'action': 'pair', 'id': TVID}, S)
    check(until(lambda: (d._tv_rt_of(TVID).get('pair') or {}).get('state') == 'ok', 8), 'the Samsung paired')
    until(lambda: len((d.tv_row(TVID) or {}).get('apps') or []) >= 4, 8)
    call('/api/tv', {'action': 'favourites', 'id': TVID, 'favourites': ['3201907018807', '111299001912', '3201606009684']}, S)
    threading.Thread(target=reports, daemon=True).start()

    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    if os.environ.get('H_PAGE'):                            # another index.php (the old one, for fail-on-old)
        shutil.copy(os.environ['H_PAGE'], str(web / 'index.php'))
    t = (web / 'zigmon-api.php').read_text()
    t = t.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    t = t.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(t)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='8'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    if os.environ.get('KEEP'):
        print('http://127.0.0.1:%d/  (owner / owner pass 12)  web in %s' % (PHP_PORT, web), flush=True)
        while True:
            time.sleep(3600)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        (W / 'page.js').write_text((HERE / 'test' / 'review569_click_scroll.js').read_text())
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT}
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=900, cwd=str(W),
                             stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
        for b in res.get('bad') or []:
            check(False, 'page: ' + b)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) > 10, 'the page checked too little: %r' % res.get('checked'))
        check(len(sam.keys) >= 10, 'the presses reached the TV: %d' % len(sam.keys))
finally:
    STOP.set()
    if php is not None:
        php.terminate()
    for x in (gw, sam):
        try:
            x.stop()
        except Exception:                                  # noqa: BLE001
            pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
