#!/usr/bin/env python3
"""(5.63) The cards of an ESP32 gateway's things whose values are not figures, and the Rearrange bar's sorts - against
a fake SLZB-06Mg26U with the Wi-Fi sniffer on and "Send station MACs to ZIGMon" on (test/mockesp_wifisniff.py, made
to say what firmware 1.3.x says: the access points' hidden / open / WPA3, the alerts' last_kind / last_text / last_at,
13 station addresses and the networks searched for), a Yeelock lock whose "Last command" is a sentence, and a few
plain sensors with names to sort (Czech letters, numbers in them) in two rooms:

  * the sniffer's cards: no thermometer (Wi-Fi, devices, shield, gauge), the word under the big value says what it
    counts ("access points", "stations", "alerts", "channel", "utilisation"), never "reading";
  * "evil_twin" said as "Evil twin" on a warn chip with its age; the alert's sentence and the station addresses never in
    the big figure's font, the sentence wrapped (three lines at most, all of it on hover), the addresses the first
    three small and "+10 more"; the lock's "Last command" the same; nothing wider than its card;
  * a temperature as it was (the 28 px figure);
  * Rearrange: the bar only while it is on (Sensors, Overview); A-Z (Czech, "Okno-2" before "Okno-10", "Router"
    before "Router2"), Z-A, type then name, room then name - each saved like a drag (still so after a reload); Undo
    puts back the order before, and is gone once Rearrange is off;
  * desktop and phone: no page error, nothing wider than the window; screenshots.
Fails before: thermometers, "READING", "evil_twin", the sentence and the addresses in the big font past the card's
edge; no sort buttons.

    python3 test/review563_esp_text_cards.py < /dev/null
    SHOTS=/some/dir python3 test/review563_esp_text_cards.py < /dev/null     # keeps the screenshots
    WEB_SRC=/some/web python3 test/review563_esp_text_cards.py < /dev/null   # another page (a "before")

Ports 21880 (the API), 21881 (the gateway), 21886 (php -S). Every name and address is made up (02:00:5E:..).
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-esptext-'))
API_PORT, GW_PORT, PHP_PORT = 21880, 21881, 21886
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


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


for p_ in (API_PORT, GW_PORT, PHP_PORT):
    if not port_free(p_):
        print('port %d stays busy' % p_)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_wifisniff                                    # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'webproxy': 0})

MACS = ['02:00:5E:10:00:%02X' % i for i in range(13)]
PROBES = ['Cafe Guest', 'Train Net', 'Hotel Lobby', 'Office 2']
ALERT_TEXT = ('Your network "Home Net" on an unknown access point 02:00:5E:AA:BB:01 (channel 11, WPA2): an evil twin, '
              'or a new access point of yours')
TIMING = 'connect 1311 ms, discover 1000 ms, send 249 ms, UNLOCK_CMP acknowledged after 2 retries, notify 88 ms'


class Sniff(mockesp_wifisniff.SniffGateway):
    """What firmware 1.3.x describes and reports (esp32/ZigmonGateway/mod_wifisniff.cpp)."""
    def ws_entities(self):
        out = mockesp_wifisniff.SniffGateway.ws_entities(self)
        for e in out:
            if e['id'] == 'wifisniff.aps':
                e['attrs'] = [{'key': 'hidden', 'label': 'Hidden networks', 'type': 'number'},
                              {'key': 'open', 'label': 'Open networks', 'type': 'number'},
                              {'key': 'wpa3', 'label': 'WPA3 networks', 'type': 'number'}]
            if e['id'] == 'wifisniff.alerts':
                e['attrs'] = [{'key': 'last_kind', 'label': 'Last alert', 'type': 'text'},
                              {'key': 'last_text', 'label': 'What happened', 'type': 'text'},
                              {'key': 'last_at', 'label': 'When', 'type': 'number'}]
        return out

    def ws_states(self):
        st = lambda v, a: {'available': True, 'value': v, 'busy': False, 'attrs': a, 'last': None}
        out = mockesp_wifisniff.SniffGateway.ws_states(self)
        out['wifisniff.aps'] = st(23, {'hidden': 4, 'open': 0, 'wpa3': 2})
        sa = {'randomised': 90}
        if self.ws['share_macs']:
            sa.update(macs=','.join(MACS), probes=','.join(PROBES))
        out['wifisniff.stations'] = st(128, sa)
        out['wifisniff.alerts'] = st(26, {'last_kind': 'evil_twin', 'last_text': ALERT_TEXT, 'last_at': int(time.time()) - 300})
        out['wifisniff.busiest'] = st(1, {'util': 24.2})
        out['wifisniff.quietest'] = st(6, {'util': 5.7})
        out['wifisniff.own_util'] = st(24.2, {'channel': 1})
        return out


d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
GW_ID = 'c0ffee563e01'
gw = Sniff(GW_PORT, name='Hall', gw_id=GW_ID)
gw.ws_on = True
gw.ws['share_macs'] = True
# the lock's timings (firmware: attrs battery, rssi, timing "Last command"), and plain sensors with names to sort
for e in gw.entities:
    if e['id'] == 'yeelock.front':
        e['attrs'] = e['attrs'] + [{'key': 'rssi', 'label': 'Signal', 'type': 'number', 'unit': 'dBm'},
                                   {'key': 'timing', 'label': 'Last command', 'type': 'text'}]
        gw.states['yeelock.front']['attrs'].update(rssi=-71, timing=TIMING)
    if e['id'] == 'climate.box':
        e['name'] = 'Čidlo-10'
PLAIN = [('climate.k2', 'sensor', 'Čidlo-2', '°C', 20.5), ('climate.r1', 'sensor', 'Router', '', 3),
         ('climate.r2', 'sensor', 'Router2', '', 4), ('climate.o2', 'binary_sensor', 'Okno-2', None, False),
         ('climate.o10', 'binary_sensor', 'Okno-10', None, True)]
for eid, typ, name, unit, val in PLAIN:
    e = {'id': eid, 'module': 'climate', 'type': typ, 'name': name, 'actions': [], 'attrs': [], 'confirm': []}
    if unit is not None:
        e['unit'] = unit
    if typ == 'binary_sensor':
        e['device_class'] = 'window'
    gw.entities.append(e)
    gw.states[eid] = {'available': True, 'value': val, 'busy': False, 'attrs': {}, 'last': None}
gw._mod_sync()
gw.start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
PASSWORD = 'owner pass 12'


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(), method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def esp(body):
    return call('/api/esp', body, S)


def gwv():
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == GW_ID), None)


def dev(eid):
    return 'esp:%s:%s' % (GW_ID, eid)


try:
    d.account_add('owner', 'admin', PASSWORD, must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORD})[1].get('token') or ''
    check(S, 'the sign-in')
    gw.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.code[0], 'fingerprint': gw.fingerprint,
                     'confirmed': True})
    check(code == 200, 'pairing: %s %r' % (code, out))
    check(until(lambda: (gwv() or {}).get('online') is True, 10), 'not online')
    esp({'action': 'detect', 'id': GW_ID})
    want = {dev('wifisniff.' + k) for k in ('aps', 'stations', 'busiest', 'quietest', 'own_util', 'alerts')} | \
        {dev(x[0]) for x in PLAIN} | {dev('yeelock.front')}
    ents = lambda: {e['id']: e for e in d.status()['esp']['entities']}
    check(until(lambda: want <= set(ents()), 10), 'the devices: %r' % sorted(ents()))
    gw.ws_push()
    check(until(lambda: (ents().get(dev('wifisniff.alerts')) or {}).get('values', {}).get('last_kind') == 'evil_twin', 10),
          'the alerts\' state did not arrive')
    check(until(lambda: MACS[5] in json.dumps(ents().get(dev('wifisniff.stations')) or {}), 10), 'the station addresses did not arrive')
    check((ents().get(dev('climate.o2')) or {}).get('device_class') == 'window', 'device_class not on the dashboard\'s entity')
    # two rooms: Kuchyň (Čidlo-10, Router), Obývák (Okno-2)
    d.save_rooms([{'id': 'r1', 'name': 'Obývák'}, {'id': 'r2', 'name': 'Kuchyň'}])
    d.save_room_map({dev('climate.box'): 'r2', dev('climate.r1'): 'r2', dev('climate.o2'): 'r1'})

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    if os.environ.get('WEB_SRC'):
        shutil.copy(str(Path(os.environ['WEB_SRC']) / 'index.php'), str(web / 'index.php'))
    tx = (web / 'zigmon-api.php').read_text()
    tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(tx)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
    try:
        until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
        if os.environ.get('HOLD'):
            print('holding: http://127.0.0.1:%d/  (owner / %s)' % (PHP_PORT, PASSWORD), flush=True)
            while True:
                time.sleep(1)
        if not node_path or not (Path(node_path) / 'playwright').exists():
            check(False, 'no playwright here')
        else:
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            got = subprocess.run(['node', str(HERE / 'test' / 'review563_esp_text_cards.js')], capture_output=True, text=True,
                                 timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'gw': GW_ID, 'password': PASSWORD,
                                     'macs': MACS, 'alert': ALERT_TEXT, 'timing': TIMING})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            for s_ in res.get('said') or []:
                print('  ' + s_)
            check(res.get('checked', 0) >= 60, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
            # the sorts were saved like a drag: in the daemon's order
            order = d.overview_order() if hasattr(d, 'overview_order') else {}
            check(isinstance(order, dict) and len(order.get('sensors') or []) >= 10, 'no sensors order saved in the daemon: %r' % order)
    finally:
        php.terminate()
finally:
    try:
        gw.stop()
    except Exception:                                       # noqa: BLE001
        pass
    shutil.rmtree(str(W / 'web'), ignore_errors=True)

print('review563 the ESP cards\' text values and the Rearrange sorts: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
