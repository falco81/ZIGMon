#!/usr/bin/env python3
"""5.61: ZIGMon's side of esp32/PROTOCOL.md section 11.9 - the Light remotes module of firmware 1.2.0 and its
entity type "light" - against test/mockesp_lightremote.py.

  * the module: off by default, described with its description; switched on from ZIGMon, its lights appear
    as devices (kind Light) with their features, remote family and "assumed";
  * the light end to end: on, off, toggle, set:40 / step:+10 (its brightness), set:color_temp=300,
    set:#ff8800 and set:color=#ff8800, set:night (its mode), night / full as actions; refused: a colour
    temperature out of range, a colour that is not #rrggbb, a colour on a lamp without one;
  * the assumed state from the lamp's own remote: lr_received - the light's state follows its state event,
    the key is a press of the module's receiver ("0x1a2b zone 1 off"), a button binding fires on it;
  * the history (brightness, color_temp, power), the editors' target (set to … = brightness), a rule that
    dims it, a scene that colours it, its script members (set_brightness, set_color, night);
  * permissions: an operator may, a viewer may not;
  * the Stream Deck: the item as a Zigbee light (kind light, cap switch, brightness / color_temp / hue),
    toggle / set / step of each attr, a colour as #rrggbb, its mode; and Zigbee colour lights: zb_hue;
  * BLE only (no nRF24L01+): the Mi-Light remote's lights go, the BLE lamp stays and is paired, driven and
    follows its heard remote;
  * the page: the light's card (switch, brightness, colour temperature, colour, its keys, "assumed") at a
    desktop's width and a phone's.

    python3 test/review561_lightremote.py < /dev/null
    SHOTS=/some/dir python3 test/review561_lightremote.py < /dev/null     # keeps the screenshots

Ports 20760 (the API), 20761 (the fake gateway) and 20763 (php -S). Every name is made up.
"""
import json
import os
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
W = Path(tempfile.mkdtemp(prefix='zigmon-lr-'))
API_PORT, HALL_PORT, PHP_PORT = 20760, 20761, 20763
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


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


for p in (API_PORT, HALL_PORT, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_lightremote                                  # noqa: E402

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
HALL_ID = 'a1b2c3d4e5f6'
hall = mockesp_lightremote.LightGateway(HALL_PORT, name='Hall gateway', gw_id=HALL_ID).start()
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def dev(eid):
    return 'esp:%s:%s' % (HALL_ID, eid)


SOFA, DINING, BED = dev('lightremote.living_1'), dev('lightremote.living_2'), dev('lightremote.bedroom_1')
RX = dev('lightremote.received')


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def esp(body, session=None):
    return call('/api/esp', body, session or S)


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def gwv():
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == HALL_ID), None)


def mod(mid):
    return next((m for m in (gwv() or {}).get('modules') or [] if m['id'] == mid), None)


def ents():
    return {e['id']: e for e in d.status()['esp']['entities']}


def live(dev_id):
    return (d.live.get(dev_id) or {}).get('payload') or {}


def keys(dev_id):
    d.store.flush(10)
    return set(d.store.keys_for(dev_id))


def cmds_since(n):
    return hall.lr_cmds[n:]


def sent(eid, n, want, secs=4):
    """the gateway got this (action, args) for the entity since n"""
    return until(lambda: any(c[0] == eid and (c[1], c[2]) == want for c in hall.lr_cmds[n:]), secs)


php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    d.account_add('tablet', 'viewer', 'tablet pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'tablet', 'password': 'tablet pass 12'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')

    # ---- 1. the module ------------------------------------------------------------------------------
    print('the module: off by default, then on')
    hall.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % HALL_PORT, 'code': hall.code[0],
                     'fingerprint': hall.fingerprint, 'confirmed': True})
    check(code == 200, 'pairing: %s %r' % (code, out))
    check(until(lambda: (gwv() or {}).get('online') is True, 8), 'not online')
    esp({'action': 'detect', 'id': HALL_ID})
    m = mod('lightremote') or {}
    check(m.get('enabled') is False and m.get('entities') == [] and 'nRF24' in (m.get('description') or ''),
          'lightremote not described as off: %r' % m)
    code, out = esp({'action': 'module', 'id': HALL_ID, 'module': 'lightremote', 'on': True}, SO)
    check(code == 403 and not hall.lr_on, 'an operator switched the module: %s %r' % (code, out))
    code, out = esp({'action': 'module', 'id': HALL_ID, 'module': 'lightremote', 'on': True})
    check(code == 200 and hall.lr_on and not out.get('reboot'), 'lightremote on: %s %r' % (code, out))
    check(until(lambda: {SOFA, DINING, BED} <= set(ents()), 6), 'the lights after on: %r' % sorted(ents()))
    e = ents().get(SOFA) or {}
    check(e.get('type') == 'light' and 'color' in (e.get('features') or []) and e.get('assumed') is True
          and e.get('protocol') == 'milight_rgb_cct' and e.get('name') == 'Sofa'
          and {'on', 'off', 'toggle', 'set', 'step', 'night', 'white', 'full', 'half', 'pair'} <= set(e.get('actions') or [])
          and {a['key']: a['type'] for a in e.get('attrs') or []}.get('color') == 'color', 'the Sofa light: %r' % e)
    check(len(e.get('actions') or []) > 12, 'a light\'s actions cut at 12: %r' % e.get('actions'))
    check((d.store.device(SOFA) or {}).get('kind') == 'Light'
          and ((d.store.device(SOFA) or {}).get('exposes') or {}).get('state', {}).get('values') == ['on', 'off'],
          'the device: %r' % d.store.device(SOFA))
    eb = ents().get(BED) or {}
    check('color' not in (eb.get('features') or []) and eb.get('protocol') == 'ble_lamp', 'the BLE lamp: %r' % eb)

    # ---- 2. commands --------------------------------------------------------------------------------
    print('commands')
    for do, want in (('on', ('on', {})), ('set:40', ('set', {'attr': 'brightness', 'value': 40})),
                     ('step:+10', ('set', {'attr': 'brightness', 'value': 50})),
                     ('set:color_temp=300', ('set', {'attr': 'color_temp', 'value': 300})),
                     ('set:#FF8800', ('set', {'attr': 'color', 'value': '#ff8800'})),
                     ('set:color=#00ff00', ('set', {'attr': 'color', 'value': '#00ff00'})),
                     ('set:hue=200', ('set', {'attr': 'hue', 'value': 200})),
                     ('set:night', ('set', {'attr': 'mode', 'value': 'night'})),
                     ('full', ('full', {})), ('night', ('night', {})), ('toggle', ('toggle', {}))):
        n = len(hall.lr_cmds)
        ok, words = d.esp_command(HALL_ID, 'lightremote.living_1', do, 'the test')
        check(ok and sent('lightremote.living_1', n, want), '%s: %s %r' % (do, words, cmds_since(n)))
        until(lambda: (d._esp_rt_of(HALL_ID).get('states') or {}).get('lightremote.living_1', {}).get('last'), 2)
        time.sleep(0.25)
    check(until(lambda: live(SOFA).get('state') == 'off' and live(SOFA).get('power') is False, 4),
          'toggled off (from night): %r' % live(SOFA))
    for do in ('set:color_temp=999', 'set:color=red', 'set:brightness=150'):
        n = len(hall.lr_cmds)
        ok, words = d.esp_command(HALL_ID, 'lightremote.living_1', do, 'the test')
        check(not ok and len(hall.lr_cmds) == n, '%s taken: %s' % (do, words))
    ok, words = d.esp_command(HALL_ID, 'lightremote.bedroom_1', 'set:#ff0000', 'the test')
    check(not ok, 'a colour on a lamp without colour: %s' % words)
    code, out = call('/api/esp/command', {'id': SOFA, 'action': 'set:brightness=30'}, SO)
    check(code == 202, 'an operator dims it: %s %r' % (code, out))
    code, out = call('/api/esp/command', {'id': SOFA, 'action': 'on'}, SV)
    check(code == 403, 'a viewer switched a light: %s %r' % (code, out))
    check(until(lambda: {'brightness', 'color_temp', 'power'} <= keys(SOFA), 6), 'the history keys: %r' % keys(SOFA))

    # ---- 3. the original remote ---------------------------------------------------------------------
    print('the original remote heard')
    ok, words = d.esp_command(HALL_ID, 'lightremote.living_1', 'on', 'the test')
    check(until(lambda: live(SOFA).get('state') == 'on', 4), 'on before the remote: %r' % live(SOFA))
    time.sleep(0.3)
    hall.lr_hear('0x1a2b', 1, 'off')
    check(until(lambda: live(SOFA).get('state') == 'off' and live(SOFA).get('source') == 'heard', 4),
          'the remote switched it off: %r' % live(SOFA))
    check(until(lambda: d.store.device(RX) is not None, 4), 'the module\'s receiver device')
    check(until(lambda: 'zone 1 off' in str(live(RX).get('action') or ''), 4), 'the key as a press: %r' % live(RX))
    hall.lr_hear('0x1a2b', 2, 'bright', 70)
    check(until(lambda: live(DINING).get('brightness') == 70 and live(DINING).get('state') == 'on', 4),
          'the remote dimmed Dining: %r' % live(DINING))

    # ---- 4. the editors, rules, scenes, scripts -----------------------------------------------------
    print('rules, scenes, scripts')
    tg = next((t for t in d.status()['switch_targets'] if t['value'] == SOFA), {})
    check(tg.get('kind') == 'number' and tg.get('key') == 'brightness' and tg.get('max') == 100
          and 'color' in tg.get('esp', {}).get('features', []) and any(a['key'] == 'color_temp' for a in tg['esp']['attrs']),
          'the target offered to the editors: %r' % tg)
    check(zigmon.valid_action('set:color_temp=370') and zigmon.valid_action('night') == 'night'
          and zigmon.valid_action('set:color=#ff0000'), 'the actions of a light')
    code, out = call('/api/scenes', {'scenes': [{'name': 'Film', 'actions': [{'target': SOFA, 'do': 'set:brightness=10'},
                                                                               {'target': SOFA, 'do': 'set:color=#a000ff'}]}]}, S)
    check(code == 200, 'a scene with the light: %s %r' % (code, out))
    n = len(hall.lr_cmds)
    sid = (d.scenes() or [{}])[0].get('id')
    code, out = call('/api/scene/run', {'id': sid}, SO)
    check(code == 200 and sent('lightremote.living_1', n, ('set', {'attr': 'brightness', 'value': 10}), 6)
          and sent('lightremote.living_1', n, ('set', {'attr': 'color', 'value': '#a000ff'}), 6),
          'the scene: %s %r' % (code, cmds_since(n)))
    code, out = call('/api/rules', {'rules': [{'device': SOFA, 'key': 'brightness', 'op': '>=', 'value': 60,
                                               'plug': BED, 'do': 'set:brightness=20', 'cooldown_s': 0}]}, S)
    check(code == 200, 'a rule: when the sofa light is bright, the bedroom at 20 %%: %s %r' % (code, out))
    time.sleep(0.4)
    n = len(hall.lr_cmds)
    hall.lr_hear('0x1a2b', 1, 'bright', 80)
    check(sent('lightremote.bedroom_1', n, ('set', {'attr': 'brightness', 'value': 20}), 8),
          'the rule did not dim the bedroom: %r' % cmds_since(n))
    call('/api/rules', {'rules': []}, S)
    mem = {mm['name']: mm for mm in d._obj_members('device', SOFA, d.store.device(SOFA), values=True)}
    check(mem.get('set_brightness', {}).get('kind') == 'proc' and 'set_color' in mem and 'set_color_temp' in mem
          and 'night' in mem and 'light' in mem.get('type', {}).get('doc', 'light'), 'the script members: %r' % sorted(mem))
    n = len(hall.lr_cmds)
    d.object_call('Sofa', 'set_color', '#0040ff', origin='the object view')
    check(sent('lightremote.living_1', n, ('set', {'attr': 'color', 'value': '#0040ff'})), 'Sofa.set_color: %r' % cmds_since(n))

    # ---- 5. the Stream Deck --------------------------------------------------------------------------
    print('the Stream Deck')
    time.sleep(0.4)
    items = {it['id']: it for it in d.deck_items(fresh=True)}
    it = items.get(SOFA) or {}
    check(it.get('kind') == 'light' and it.get('cap') == 'switch' and it.get('icon') == 'light'
          and [a['key'] for a in it.get('attrs') or []][:4] == ['brightness', 'color_temp', 'hue', 'saturation']
          and set(it.get('actions') or []) >= {'toggle', 'on', 'off', 'set', 'step'}
          and it['state']['attrs'].get('assumed') is True, 'the deck item: %r' % it)
    check(it['state'].get('on') in (True, False) and (it['state'].get('on') is False or '%' in (it['state'].get('value_text') or '')),
          'the item\'s state: %r' % it.get('state'))
    XL = {'id': 'C0FFEE00XL09', 'type': 2, 'name': 'Stream Deck XL', 'cols': 8, 'rows': 4, 'approved': True}
    caps = zigmon.Daemon.deck_default_caps()
    caps['switch'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    inst = {'id': 'b1' * 16, 'name': 'DESK', 'decks': [XL], 'caps': caps}
    out_item = d.deck_item_out(caps, it)
    check(out_item['allowed'] is True and out_item['kind'] == 'light', 'deck_item_out: %r' % out_item)

    def deck(body):
        d._deck_setup()
        d._deck_rates.clear()
        return d.deck_do(inst, dict(body, deck=XL['id']))
    for body, want in (({'action': 'on'}, ('on', {})),
                       ({'action': 'set', 'attr': 'brightness', 'value': 60}, ('set', {'attr': 'brightness', 'value': 60})),
                       ({'action': 'step', 'attr': 'brightness', 'delta': -20}, ('set', {'attr': 'brightness', 'value': 40})),
                       ({'action': 'set', 'attr': 'color_temp', 'value': 370}, ('set', {'attr': 'color_temp', 'value': 370})),
                       ({'action': 'step', 'attr': 'color_temp', 'delta': -50}, ('set', {'attr': 'color_temp', 'value': 320})),
                       ({'action': 'set', 'attr': 'hue', 'value': 120}, ('set', {'attr': 'hue', 'value': 120})),
                       ({'action': 'set', 'attr': 'color', 'value': '#FF0000'}, ('set', {'attr': 'color', 'value': '#ff0000'})),
                       ({'action': 'set', 'attr': 'mode', 'value': 'night'}, ('set', {'attr': 'mode', 'value': 'night'})),
                       ({'action': 'toggle'}, ('toggle', {}))):
        n = len(hall.lr_cmds)
        code, out = deck(dict(body, id=SOFA))
        check(code == 200 and sent('lightremote.living_1', n, want), 'the deck\'s %r: %s %r %r' % (body, code, out, cmds_since(n)))
        time.sleep(0.35)
    code, out = deck({'id': SOFA, 'action': 'set', 'attr': 'brightness', 'value': 140})
    check(code == 400, 'a brightness out of range from the deck: %s %r' % (code, out))
    code, out = deck({'id': BED, 'action': 'set', 'attr': 'hue', 'value': 30})
    check(code == 400, 'a hue on a lamp without colour: %s %r' % (code, out))
    caps['switch'] = {'on': False, 'all': False, 'targets': [], 'hold': True}
    code, out = deck({'id': SOFA, 'action': 'on'})
    check(code == 403, 'switch not granted: %s %r' % (code, out))
    # the Computed values count it among the lights
    cat = {x['id']: x for x in d.deck_catalog({'id': 'b2' * 16, 'name': 'DESK2', 'caps': zigmon.Daemon.deck_default_caps(),
                                                'decks': []}, True)['items']}
    lights_on = cat.get('calc:count:on:light') or cat.get('calc:count:light:on') or next(
        (x for k, x in cat.items() if k.startswith('calc:') and 'light' in k), None)
    check(lights_on is not None, 'no computed value over the lights: %r' % sorted(k for k in cat if k.startswith('calc:'))[:20])
    # Zigbee colour lights: the hue of a Zigbee2MQTT report
    check(zigmon.zb_hue({'hue': 365}) == 5 and zigmon.zb_hue({'x': 0.7, 'y': 0.3}) in range(0, 15)
          and zigmon.zb_hue({'x': 0.17, 'y': 0.7}) in range(100, 140) and zigmon.zb_hue(None) is None
          and 'color' in zigmon.SETTABLE_KEYS, 'zb_hue')

    # ---- 6. BLE only: no nRF24L01+ --------------------------------------------------------------------
    print('BLE only')
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'lightremote', 'values': {'nrf24': False}})
    check(code == 200 and hall.lr['nrf24'] is False, 'the nRF24 off: %s %r' % (code, out))
    check(until(lambda: BED in ents() and not ents()[BED].get('gone') and ents().get(SOFA, {}).get('gone'), 8),
          'the Mi-Light lights gone, the BLE lamp kept: %r' % {k: v.get('gone') for k, v in ents().items() if 'lightremote' in k})
    n = len(hall.lr_cmds)
    ok, words = d.esp_command(HALL_ID, 'lightremote.bedroom_1', 'pair', 'the test')
    check(ok and sent('lightremote.bedroom_1', n, ('pair', {})), 'pair the BLE lamp: %s %r' % (words, cmds_since(n)))
    time.sleep(0.3)
    n = len(hall.lr_cmds)
    ok, words = d.esp_command(HALL_ID, 'lightremote.bedroom_1', 'set:color_temp=200', 'the test')
    check(ok and sent('lightremote.bedroom_1', n, ('set', {'attr': 'color_temp', 'value': 200})), 'the BLE lamp\'s colour temperature')
    time.sleep(0.3)
    hall.lr_hear('0x5a1d2c3b', 1, 'off')
    check(until(lambda: live(BED).get('state') == 'off' and live(BED).get('source') == 'heard', 4), 'its remote heard: %r' % live(BED))
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'lightremote', 'values': {'nrf24': True}})
    check(code == 200 and until(lambda: SOFA in ents() and not ents()[SOFA].get('gone'), 8), 'the nRF24 on again')

    # ---- 7. the page ---------------------------------------------------------------------------------
    print('the page')
    d.esp_command(HALL_ID, 'lightremote.living_1', 'set:brightness=70', 'the test')
    time.sleep(0.4)
    d.esp_command(HALL_ID, 'lightremote.living_1', 'set:color_temp=300', 'the test')
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    tx = (web / 'zigmon-api.php').read_text()
    tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(tx)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='6'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if os.environ.get('NO_PAGE'):
        print('  (the page left out: NO_PAGE)')
    elif not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        (W / 'page.js').write_text((HERE / 'test' / 'review561_lightremote_ui.js').read_text())
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'shots': shots, 'sofa': SOFA, 'bed': BED}
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=600, cwd=str(W),
                             stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) >= 8, 'the page checked too little: %r' % res.get('checked'))
finally:
    try:
        hall.close()
    except Exception:
        pass
    if php is not None:
        php.terminate()
    try:
        d.store.flush(5)
    except Exception:
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
