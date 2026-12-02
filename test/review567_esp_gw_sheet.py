#!/usr/bin/env python3
"""Settings -> Devices -> ESP32 gateways as a grid of equal tiles, everything else in one large sheet per gateway -
against three fake gateways (test/mockesp_efr32modes.py: an SLZB-06Mg26U with its EFR32 radio and radio modes;
test/mockesp_modules.py: a gateway with locks, the LED and the BLE / IR / 433 MHz modules, a firmware update waiting
for it in the repository; test/mockesp.py: one paired and then gone, offline):

  * the overview: one tile per gateway, all of one height and lined up; each with only the essentials - its name, its
    status, address and board, its link (Wi-Fi bars or Ethernet), the firmware and "update available", its radio and
    the radio's state, what is in use ("n of m"), its modules as small icons ("n on · m off") and what wants attention
    as small badges - and NONE of a module's devices, switches, firmware or radio controls; the bar above it: the
    counts as filters (All, Online, Offline, Needs attention, Update available), a search, Tiles or List;
  * the sheet (a click, Enter on a focused tile, or #control/dev-devices/gw-<id>): large - at least 85 % of a
    1920 x 1080 desktop's width, the whole of a phone's - with a section nav (Overview, Firmware, Radio, Modules, Address
    & key, Advanced) and its own scroll; every control the old card had reachable in it: Detect again, Rename, Change
    address…, Configure, Switch off, Unpair…, the firmware's Update… and Roll back, the radio firmware's Update…, the
    radio mode's Switch mode… and Refresh, the Status LED, every module's switch; Escape closes it (and only the popup
    over it, when one is open), Tab stays inside it;
  * the modules in it: equal tiles (icon, name, version, switch, a short state); one opened shows its devices - a
    switched-off module ONE line and no list of devices it does not carry; a long list (the EFR32 radio's channel
    sensors) its first ones and "Show all"; a module switched off from its tile asks the gateway (action module);
  * 100 gateways: compact (a list), found by a search, filtered by Needs attention; no page wider than a phone.
Fails before: the gateways were tall cards with every module's devices under them, no sheet, no search.

    python3 test/review567_esp_gw_sheet.py < /dev/null

Ports 21670 (the API), 21671-21673 (the gateways), 21676 (php -S). Screenshots into $SHOTS. Every name is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import base64
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE / 'tools'))
W = Path(tempfile.mkdtemp(prefix='zigmon-gwsheet-'))
API_PORT, PHP_PORT = 21670, 21676
GW_PORTS = {'slzb': 21671, 'esp': 21672, 'gone': 21673}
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


for p_ in [API_PORT, PHP_PORT] + list(GW_PORTS.values()):
    if not port_free(p_):
        print('port %d stays busy' % p_)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402
import mockesp_modules                                      # noqa: E402
import mockesp_efr32modes                                   # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'webproxy': 0})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
IDS = {'slzb': 'c0ffee567001', 'esp': 'c0ffee567002', 'gone': 'c0ffee567003'}
NAMES = {'slzb': 'ZigmonSLZB-GW', 'esp': 'ZigmonESP-GW', 'gone': 'Garage gateway'}
G = {'slzb': mockesp_efr32modes.Efr32ModesGateway(GW_PORTS['slzb'], name=NAMES['slzb'], gw_id=IDS['slzb']).start(),
     'esp': mockesp_modules.ModuleGateway(GW_PORTS['esp'], name=NAMES['esp'], gw_id=IDS['esp'], fw='1.2.0').start(),
     'gone': mockesp.FakeGateway(GW_PORTS['gone'], name=NAMES['gone'], gw_id=IDS['gone']).start()}
G['esp'].fw_other = {'version': '1.1.0', 'build': 1764300000, 'valid': True}     # Roll back offered
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
PASSWORDS = ['owner pass 12']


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


def gwv(k):
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == IDS[k]), None)


try:
    d.account_add('owner', 'admin', PASSWORDS[0], must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': PASSWORDS[0]})[1].get('token') or ''
    check(S, 'the sign-in')
    print('three gateways paired: the SLZB with its radio, one with modules (an update waiting), one gone')
    for k in G:
        G[k].new_code()
        code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORTS[k], 'code': G[k].code[0],
                         'fingerprint': G[k].fingerprint, 'confirmed': True})
        check(code == 200, 'pairing %s: %s %r' % (k, code, out))
    check(until(lambda: all((gwv(k) or {}).get('online') is True for k in G), 10), 'not online')
    for k, mods in (('slzb', ('efr32radio', 'blesense')), ('esp', ('blesense', 'rf433'))):
        esp({'action': 'detect', 'id': IDS[k]})
        for m in mods:
            code, out = esp({'action': 'module', 'id': IDS[k], 'module': m, 'on': True})
            check(code == 200, '%s on %s: %s %r' % (m, k, code, out))
    for k in ('slzb', 'esp'):
        esp({'action': 'detect', 'id': IDS[k]})
    esp({'action': 'radio_mode_read', 'id': IDS['slzb']})
    # a newer firmware for the module gateway's chip in the repository: "Update 1.3.0" on its tile
    img = mockesp.fw_image('1.3.0', chip='esp32s3', size=40000)
    code, out = call('/api/esp/firmware', {'part': 1, 'of': 1, 'upload_id': 'gwsheet01', 'notes': '',
                                           'data': base64.b64encode(img).decode()}, S)
    check(code == 200, 'the firmware upload: %s %r' % (code, out))
    # switching the BLE module on restarts those gateways (the radio starts with it): the page is opened once they
    # are back, as a person would find them - not in the second of the restart
    check(until(lambda: all(getattr(G[k], 'reboots', 0) >= 1 and getattr(G[k], 'server', None) is not None
                            for k in ('slzb', 'esp')), 20), 'the gateways did not come back from the restart')
    check(until(lambda: all((gwv(k) or {}).get('online') is True for k in ('slzb', 'esp')), 20),
          'not online after the restart')
    G['gone'].stop()
    check(until(lambda: (gwv('gone') or {}).get('online') is False, 20), 'the gone gateway is not offline')
    v = {k: gwv(k) for k in G}
    check(((v['esp'] or {}).get('fw') or {}).get('update') == '1.3.0', 'no update said for the module gateway: %r' % (v['esp'] or {}).get('fw'))
    check(bool((v['slzb'] or {}).get('radio_mode')), 'the SLZB says no radio mode')
    mods = {m['id']: m for m in (v['slzb'] or {}).get('modules') or []}
    check('efr32radio' in mods and len(mods['efr32radio'].get('entities') or []) > 10,
          'the EFR32 radio module\'s sensors: %r' % [(m, len(x.get('entities') or [])) for m, x in mods.items()])

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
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
            # (for working on the page) the page and its gateways stay up until interrupted
            print('holding: http://127.0.0.1:%d/  (owner / %s)' % (PHP_PORT, PASSWORDS[0]), flush=True)
            while True:
                time.sleep(1)
        if os.environ.get('NO_PAGE') or not node_path or not (Path(node_path) / 'playwright').exists():
            print('(the page left out: NO_PAGE or no playwright)')
        else:
            print('the page: the tiles, the sheet, its modules, 100 gateways, a phone')
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            got = subprocess.run(['node', str(HERE / 'test' / 'review567_esp_gw_sheet.js')], capture_output=True, text=True, timeout=600,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({
                                     'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'names': NAMES, 'ids': IDS})))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            for s_ in res.get('said') or []:
                print('  ' + s_)
            check(res.get('checked', 0) >= 60, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
            # the module switched off on its tile in the sheet reached the gateway
            check(G['esp'].modules_on.get('rf433') is False, 'switching 433 MHz off in the sheet did not reach the gateway: %r' % G['esp'].modules_on)
    finally:
        php.terminate()
finally:
    for g_ in G.values():
        try:
            g_.stop()
        except Exception:                                   # noqa: BLE001
            pass
    shutil.rmtree(str(W), ignore_errors=True)

print('review567 the gateways as tiles and a sheet: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
