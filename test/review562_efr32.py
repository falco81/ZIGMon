#!/usr/bin/env python3
"""ZIGMon's side of esp32/PROTOCOL.md section 14 - the efr32radio module of an SLZB-06Mg26U gateway (its EFR32 as a
second radio) - against test/mockesp_efr32.py.

  * the module: off by default, described with its description; switched on from ZIGMon: its entities appear as
    devices, each carrying "category": "diagnostic" (a field older ZIGMon dropped);
  * the gateway's card in Settings: "radio2" - the EFR32's state, firmware, version, temperature, the 16 Zigbee
    channels' noise and the quietest Zigbee and Wi-Fi channels; none while the module is off; another firmware
    ("foreign") shown as such; a noise value that is not a number is left out;
  * the noise sensors' history: each channel's value is kept;
  * remote configuration: the module's section (spectrum, tx_power) set from ZIGMon, a bad TX power refused;
    switching the spectrum off leaves the noise sensors "gone" (kept offline until removed);
  * the card's script parses (web/index.php's block for "radio2").

    python3 test/review562_efr32.py < /dev/null

Ports 20970 (the API) and 20971 (the fake gateway). Every name is made up.
"""
import json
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
W = Path(tempfile.mkdtemp(prefix='zigmon-efr32-'))
API_PORT, GW_PORT = 20970, 20971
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


for p in (API_PORT, GW_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_efr32                                        # noqa: E402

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
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
GW_ID = 'c0ffee123456'
gw = mockesp_efr32.Efr32Gateway(GW_PORT, name='Stick', gw_id=GW_ID).start()
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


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


def mod():
    return next((m for m in (gwv() or {}).get('modules') or [] if m['id'] == 'efr32radio'), None)


def ents():
    return {e['id']: e for e in d.status()['esp']['entities']}


def dev(eid):
    return 'esp:%s:%s' % (GW_ID, eid)


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(S, 'the sign-in')

    print('the module: off by default, then on')
    gw.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.code[0], 'fingerprint': gw.fingerprint,
                     'confirmed': True})
    check(code == 200, 'pairing: %s %r' % (code, out))
    check(until(lambda: (gwv() or {}).get('online') is True, 8), 'not online')
    esp({'action': 'detect', 'id': GW_ID})
    g = gwv() or {}
    check(g.get('board') == 'slzb-06mg26u', 'the board: %r' % g.get('board'))
    m = mod() or {}
    check(m.get('enabled') is False and 'EFR32' in (m.get('description') or ''), 'efr32radio not described as off: %r' % m)
    check(g.get('radio2') is None, 'radio2 while off: %r' % g.get('radio2'))
    code, out = esp({'action': 'module', 'id': GW_ID, 'module': 'efr32radio', 'on': True})
    check(code == 200 and gw.efr_on, 'efr32radio on: %s %r' % (code, out))
    want = {dev('efr32radio.status'), dev('efr32radio.temperature'), dev('efr32radio.noise_11'), dev('efr32radio.noise_26')}
    check(until(lambda: want <= set(ents()), 8), 'its devices: %r' % sorted(ents()))
    e = ents().get(dev('efr32radio.noise_15')) or {}
    check(e.get('type') == 'sensor' and e.get('unit') == 'dBm' and e.get('category') == 'diagnostic', 'a noise sensor: %r' % e)
    check((ents().get(dev('efr32radio.status')) or {}).get('category') == 'diagnostic', 'the status sensor\'s category')
    check(zigmon.esp_clean_entity('x', {'id': 'x.y', 'type': 'sensor', 'category': 'evil'}).get('category') is None,
          'a category other than diagnostic kept')

    print('the gateway\'s card: radio2')
    gw.efr_push()
    r2 = until(lambda: ((gwv() or {}).get('radio2') or {}) if ((gwv() or {}).get('radio2') or {}).get('noise') else None, 8) or {}
    check(r2.get('state') == 'ready' and r2.get('firmware') == 'zigmon' and r2.get('version') == '1.0.0'
          and r2.get('temperature') == 31.8 and r2.get('best_zigbee') == 15 and r2.get('best_wifi') == 6, 'radio2: %r' % r2)
    check(r2.get('noise') == gw.efr_noise, 'the noise: %r' % r2.get('noise'))
    old16 = (r2.get('noise') or [None] * 16)[15]
    gw.efr_noise = [-70] * 15 + ['loud']
    gw.efr_push()
    # (one state event per channel: wait for all 16, not the first - the last one is the value that is not a number)
    r2 = until(lambda: (gwv() or {}).get('radio2') if (((gwv() or {}).get('radio2') or {}).get('noise') or [0])[:15] == [-70] * 15
               and len(((gwv() or {}).get('radio2') or {}).get('noise') or []) == 16 and ((gwv() or {}).get('radio2') or {})['noise'][15] != old16 else None, 8) or {}
    check(r2.get('noise', [])[:15] == [-70] * 15 and r2.get('noise', [0])[15] is None, 'a value that is not a number: %r' % r2.get('noise'))
    gw.efr_state = 'foreign'
    gw.efr_push()
    r2 = until(lambda: (gwv() or {}).get('radio2') if ((gwv() or {}).get('radio2') or {}).get('state') == 'foreign' else None, 8) or {}
    check(r2.get('firmware') == 'ezsp' and r2.get('version') is None and r2.get('noise') == [], 'another firmware: %r' % r2)
    gw.efr_state = 'ready'
    gw.efr_noise = [-80 - k for k in range(16)]
    gw.efr_push()

    print('the noise sensors\' history')
    d.store.flush(10)
    check(until(lambda: d.store.flush(10) or 'value' in set(d.store.keys_for(dev('efr32radio.noise_12'))), 8),
          'no history of noise_12: %r' % d.store.keys_for(dev('efr32radio.noise_12')))

    print('remote configuration')
    code, cfg = call('/api/esp', {'action': 'config_get', 'id': GW_ID}, S)
    secs = {s_['id']: s_ for s_ in (cfg.get('sections') or [])} if code == 200 else {}
    check('efr32radio' in secs, 'no efr32radio section in Configure: %s %r' % (code, list(secs)))
    code, out = esp({'action': 'config_set', 'id': GW_ID, 'section': 'efr32radio', 'values': {'tx_power': 99}})
    check(code != 200 and gw.efr['tx_power'] == 10, 'a TX power of 99 taken: %s %r' % (code, out))
    code, out = esp({'action': 'config_set', 'id': GW_ID, 'section': 'efr32radio', 'values': {'tx_power': 5, 'spectrum': False}})
    check(code == 200 and gw.efr['tx_power'] == 5 and gw.efr['spectrum'] is False, 'config_set: %s %r' % (code, out))
    # no longer described: kept, offline, until removed in Settings (as any entity a gateway stops describing)
    check(until(lambda: (ents().get(dev('efr32radio.noise_11')) or {}).get('gone') is True
                and (ents().get(dev('efr32radio.status')) or {}).get('gone') is not True, 8),
          'the noise sensors after the spectrum went off: %r' % {k: v.get('gone') for k, v in ents().items() if 'efr32' in k})

    print('the card\'s script')
    page = (HERE / 'web' / 'index.php').read_text()
    # (5.62.1) the second radio moved from the card into the gateway's sheet: its own section function
    a = page.index('function espShRadio(sec, g) {')
    b = page.index('\nfunction espShModules(', a)
    js = page[a:b]
    check('r2.noise' in js and 'Second radio' in js, 'the sheet\'s radio section no longer shows radio2 and its noise')
    p = subprocess.run(['node', '--check', '-'], input=js, capture_output=True, text=True)
    check(p.returncode == 0, 'the card\'s block does not parse: ' + p.stderr[-400:])
finally:
    gw.stop() if hasattr(gw, 'stop') else None

print('review562 EFR32: %s' % ('OK' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
