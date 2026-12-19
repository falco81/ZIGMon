#!/usr/bin/env python3
"""5.60: ZIGMon's side of esp32/PROTOCOL.md section 11 - module switches, the climate type, the four
new modules (BLE sensors, BLE presence, IR, 433 MHz) - against test/mockesp_modules.py.

  * module switches: every module off by default, described as such (name, description, no entities);
    switched on from ZIGMon (at once, and through the restart the gateway says it makes), its devices
    appear; switched off, its devices are kept, marked gone (module_off), their history kept; on again,
    the same devices back; an operator may not; a firmware without the switch says so;
  * the Configure dialog's lists: an objects field (item_fields, read-only fields, can_add false)
    edited as a whole - renamed, added, removed - with the gateway's own errors per item; bulk apply
    of a module section to two gateways; a template keeps the lists;
  * the climate entity end to end: its card's data (mode, target, fan, swing, current), set:mode=cool,
    set:target=22, step:+1, toggle, its history (target, current, power, mode_cool), a rule on a BLE
    thermometer that sets its mode, a scene that sets its target, its script members (set_mode,
    set_target), the Stream Deck item (kind thermostat, cap climate, attrs target/mode/fan/swing) and the
    Thermostat key's set (mode cycled, target turned);
  * blesense readings as ZIGMon readings: temperature, humidity, battery into the history (no nameless
    "state"), the device row's temperature and battery, a low battery said once, a computed value
    (calc:avg:temperature) and the Reading key;
  * presence: a BLE tag in a person's device list - here, they arrive; gone, they leave (the grace);
  * received codes: ir_received and rf_received as presses of the module's receiver, a button
    binding fired by a named code and by an unnamed one.

    python3 test/review560_esp32_modules.py < /dev/null
    SHOTS=/some/dir python3 test/review560_esp32_modules.py < /dev/null     # keeps the screenshots

Ports 20400 (the API), 20401-20402 (the fake gateways) and 20403 (php -S). Every name is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-espmod-'))
API_PORT, HALL_PORT, GAR_PORT, PHP_PORT = 20400, 20401, 20402, 20403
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


for p in (API_PORT, HALL_PORT, GAR_PORT, PHP_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_modules                                      # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'battery_warn': 25, 'battery_crit': 10})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_RESULT_S = 8
HALL_ID, GAR_ID = 'a1b2c3d4e5f6', 'b1b2c3d4e5f7'
hall = mockesp_modules.ModuleGateway(HALL_PORT, name='Hall gateway', gw_id=HALL_ID).start()
gar = mockesp_modules.ModuleGateway(GAR_PORT, name='Garage gateway', gw_id=GAR_ID).start()
hall.fw_reboot_s = gar.fw_reboot_s = 0.4
GWS = {HALL_ID: hall, GAR_ID: gar}
import threading                                            # noqa: E402
threading.Thread(target=d.rule_worker, daemon=True).start()          # the rules, as the daemon runs them
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def dev(eid, gw=HALL_ID):
    return 'esp:%s:%s' % (gw, eid)


AC, TV, LIVING, BATH, KEYS = dev('ir.ac_ac_living_room'), dev('ir.tv_power'), dev('blesense.living_room'), \
    dev('blesense.bathroom'), dev('blepresence.jana_keys')
BELL, SOCKET = dev('rf433.doorbell'), dev('rf433.garden_socket')
IR_RX, RF_RX = dev('ir.received'), dev('rf433.received')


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


def had(text, since=0):
    return any(text in e for e in events()[since:])


def gwv(gwid=HALL_ID):
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == gwid), None)


def mod(mid, gwid=HALL_ID):
    return next((m for m in (gwv(gwid) or {}).get('modules') or [] if m['id'] == mid), None)


def ents():
    return {e['id']: e for e in d.status()['esp']['entities']}


def live(dev_id):
    return (d.live.get(dev_id) or {}).get('payload') or {}


def keys(dev_id):
    d.store.flush(10)
    return set(d.store.keys_for(dev_id))


def pair(gw):
    gw.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % gw.port, 'code': gw.code[0],
                     'fingerprint': gw.fingerprint, 'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (gw.name, code, out))
    check(until(lambda: (gwv(gw.gw_id) or {}).get('online') is True, 8), '%s not online' % gw.name)
    code, out = esp({'action': 'detect', 'id': gw.gw_id})
    check(code == 200, 'detect %s: %s %r' % (gw.name, code, out))
    return out


def switch(mid, on, gwid=HALL_ID, session=None):
    return esp({'action': 'module', 'id': gwid, 'module': mid, 'on': on}, session)


php = None
try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    check(S and SO, 'the sign-ins')

    # ---- 1. module switches ------------------------------------------------------------------
    print('module switches: off by default')
    out = pair(hall)
    mods = {m['id']: m for m in out.get('modules') or []}
    for mid in ('blesense', 'blepresence', 'ir', 'rf433'):
        m = mod(mid) or {}
        check(m.get('enabled') is False and m.get('entities') == [] and m.get('name') and len(m.get('description') or '') > 20,
              '%s not described as off: %r' % (mid, m))
    check((mod('yeelock') or {}).get('enabled') is True and len((mod('yeelock') or {}).get('entities') or []) == 2,
          'yeelock not on as before: %r' % mod('yeelock'))
    check(not any(k.startswith(dev('ir.')) or k.startswith(dev('blesense.')) for k in ents()), 'a device of an off module')
    gl = next(g for g in d.status()['esp']['gateways'] if g['id'] == HALL_ID)
    check({m['id']: m['enabled'] for m in gl['module_list']}.get('ir') is False, 'the dashboard\'s module list: %r'
          % gl['module_list'])

    print('switched on at once: ir and rf433')
    code, out = switch('ir', True, session=SO)
    check(code == 403 and not hall.modules_on['ir'], 'an operator switching a module: %s %r' % (code, out))
    n = len(events())
    code, out = switch('ir', True)
    check(code == 200 and out.get('reboot') is False and out.get('module') == {'id': 'ir', 'enabled': True}
          and hall.modules_on['ir'], 'ir on: %s %r' % (code, out))
    check(hall.module_posts[-1] == ('ir', {'enabled': True}), 'what the gateway was sent: %r' % hall.module_posts[-1:])
    check(AC in ents() and TV in ents() and (d.store.device(AC) or {}).get('kind') == 'Climate',
          'the AC and the TV button after ir on: %r' % sorted(ents()))
    check(had('ESP32 gateway Hall gateway: module Infrared switched on by owner', n), 'ir on said: %r' % events()[n:])
    code, out = switch('rf433', True)
    check(code == 200 and BELL in ents() and SOCKET in ents() and ents()[SOCKET]['type'] == 'switch'
          and ents()[BELL]['type'] == 'binary_sensor', 'rf433 on: %s %r' % (code, sorted(ents())))

    print('switched on through a restart: blesense, blepresence')
    boot0 = (d.esp_row(HALL_ID) or {}).get('boot')
    n = len(events())
    code, out = switch('blesense', True)
    check(code == 200 and out.get('reboot') is True and 'restarts' in out.get('message', ''), 'blesense on: %s %r' % (code, out))
    check((mod('blesense') or {}).get('restarting') is True, 'not "restarting": %r' % mod('blesense'))
    check(until(lambda: LIVING in ents() and BATH in ents(), 12), 'the BLE sensors after the restart: %r' % sorted(ents()))
    check((d.esp_row(HALL_ID) or {}).get('boot') != boot0 and not (mod('blesense') or {}).get('restarting'),
          'the restart not taken as one')
    check(had('module BLE sensors switched on by owner - it restarts for it', n)
          and not had('Hall gateway is offline', n), 'the restart said: %r' % events()[n:])
    code, out = switch('blepresence', True)
    check(code == 200 and out.get('reboot') is True, 'blepresence on: %s %r' % (code, out))
    check(until(lambda: KEYS in ents(), 12), 'the tag after the restart')
    check((mod('blesense') or {}).get('enabled') is True and len((mod('blesense') or {}).get('entities') or []) == 2,
          'blesense in the admin view: %r' % mod('blesense'))

    # ---- 2. blesense readings ------------------------------------------------------------------
    print('BLE sensors as readings')
    check(until(lambda: live(LIVING).get('temperature') == 22.4 and live(LIVING).get('humidity') == 48, 6),
          'the first reading: %r' % live(LIVING))
    hall.push_ble('Living room', temperature=23.1, humidity=50)
    check(until(lambda: live(LIVING).get('temperature') == 23.1, 6), 'a new reading: %r' % live(LIVING))
    check({'temperature', 'humidity', 'battery', 'rssi'} <= keys(LIVING) and 'state' not in keys(LIVING),
          'the history keys: %r' % keys(LIVING))
    row = next((x for x in d.status()['devices'] if x['id'] == LIVING), {})
    check(row.get('temperature') == 23.1 and row.get('humidity') == 50 and row.get('battery') == 87,
          'the device row (Overview card): %r' % {k: row.get(k) for k in ('temperature', 'humidity', 'battery')})
    check([h.get('key') for h in row.get('headline') or []][:2] == ['temperature', 'humidity'],
          'the headline: %r' % row.get('headline'))
    check(until(lambda: had('battery 9% - change it soon'), 6), 'the low battery of the bathroom: %r' % events()[-6:])
    check(sum(1 for e in events() if 'battery 9%' in e) == 1, 'the low battery said more than once')
    hall.push_ble('Bathroom', battery=8)
    time.sleep(0.6)
    brow = next((x for x in d.status()['devices'] if x['id'] == BATH), {})
    check(brow.get('level') == 'crit' and any('battery' in r for r in brow.get('reasons') or []),
          'the bathroom\'s level: %r' % {k: brow.get(k) for k in ('level', 'reasons')})
    items = {it['id']: it for it in d.deck_items(fresh=True)}
    check('read:%s:temperature' % LIVING in items and items['read:%s:temperature' % LIVING]['state']['value'] == 23.1,
          'the Reading key\'s item: %r' % sorted(k for k in items if LIVING in k))
    cat = {it['id']: it for it in d.deck_catalog({'id': 'b1' * 16, 'name': 'DESK', 'caps': zigmon.Daemon.deck_default_caps(),
                                                  'decks': []}, True)['items']}
    avg = cat.get('calc:avg:temperature:all') or {}
    check(avg and abs((avg['state'].get('value') or 0) - round((23.1 + 24.1) / 2, 1)) < 0.11,
          'calc:avg:temperature:all: %r' % avg.get('state'))
    check(d.object_function('device', LIVING, d.store.device(LIVING), 'max', 'temperature, 1h') == 23.1,
          'max(temperature, 1h) of the living room')

    # ---- 3. the climate entity -----------------------------------------------------------------
    print('the climate entity')
    e = ents()[AC]
    check(e['type'] == 'climate' and e['actions'] == ['set', 'on', 'off'] and e['value'] == 'off'
          and {a['key']: a.get('options') for a in e['attrs']}.get('mode') == mockesp_modules.MODES
          and next(a for a in e['attrs'] if a['key'] == 'target').get('step') == 1
          and e['values'].get('current') == 26.5 and e['values'].get('target') == 24, 'the tile\'s data: %r' % e)
    check(live(AC).get('state') == 'off' and live(AC).get('power') is False and live(AC).get('mode_cool') is False,
          'the payload: %r' % live(AC))
    n = len(hall.climate_cmds)
    code, out = call('/api/esp/command', {'id': AC, 'action': 'set:mode=cool'}, SO)
    check(code == 202 and hall.climate_cmds[n:] == [('ir.ac_ac_living_room', 'set', {'attr': 'mode', 'value': 'cool'})],
          'set:mode=cool: %s %r %r' % (code, out, hall.climate_cmds[n:]))
    check(until(lambda: live(AC).get('mode') == 'cool' and live(AC).get('power') is True and live(AC).get('mode_cool') is True, 6),
          'cool in live: %r' % live(AC))
    check(until(lambda: had('AC living room: set mode cool from the dashboard (jana)'), 6), 'said: %r' % events()[-3:])
    for do, want in (('set:target=22', {'attr': 'target', 'value': 22}), ('set:21', {'attr': 'target', 'value': 21}),
                     ('step:+1', {'attr': 'target', 'value': 22}), ('set:fan=high', {'attr': 'fan', 'value': 'high'}),
                     ('set:heat', {'attr': 'mode', 'value': 'heat'})):
        n = len(hall.climate_cmds)
        ok, words = d.esp_command(HALL_ID, 'ir.ac_ac_living_room', do, 'the test')
        check(ok and until(lambda: len(hall.climate_cmds) > n, 3) and hall.climate_cmds[n][2] == want,
              '%s: %s %r' % (do, words, hall.climate_cmds[n:]))
        time.sleep(0.25)
    for do in ('set:mode=disco', 'set:target=40', 'set:fan=turbo'):
        n = len(hall.climate_cmds)
        ok, words = d.esp_command(HALL_ID, 'ir.ac_ac_living_room', do, 'the test')
        check(not ok and len(hall.climate_cmds) == n, '%s taken: %s' % (do, words))
    ok, words = d.esp_command(HALL_ID, 'ir.ac_ac_living_room', 'toggle', 'the test')
    check(ok and until(lambda: live(AC).get('mode') == 'off', 4), 'toggle off: %s %r' % (words, live(AC)))
    check({'target', 'current', 'power', 'mode_cool'} <= keys(AC), 'the AC\'s history: %r' % keys(AC))
    tg = next(t for t in d.status()['switch_targets'] if t['value'] == AC)
    check(tg['kind'] == 'number' and tg['key'] == 'target' and tg['min'] == 16 and tg['max'] == 30
          and any(a['key'] == 'fan' for a in tg['esp']['attrs']), 'the target offered to the editors: %r' % tg)
    check(d._valid_target(AC) == AC and zigmon.valid_action('set:mode=cool') == 'set:mode=cool', 'the target, the action')

    print('a rule, a scene, a script')
    code, out = call('/api/rules', {'rules': [{'device': LIVING, 'key': 'temperature', 'op': '>=', 'value': 26,
                                               'plug': AC, 'do': 'set:mode=cool', 'cooldown_s': 0}]}, S)
    check(code == 200, 'a rule on the thermometer: %s %r' % (code, out))
    hall.push_ble('Living room', temperature=25.0)
    time.sleep(0.4)
    n = len(hall.climate_cmds)
    hall.push_ble('Living room', temperature=26.4)
    check(until(lambda: any(c[2] == {'attr': 'mode', 'value': 'cool'} for c in hall.climate_cmds[n:]), 6),
          'the rule did not cool: %r' % hall.climate_cmds[n:])
    code, out = call('/api/rules', {'rules': [{'device': AC, 'key': 'current', 'op': '>=', 'value': 28,
                                               'plug': AC, 'do': 'off', 'cooldown_s': 0}]}, S)
    check(code == 200, 'a rule on the AC\'s own reading: %s %r' % (code, out))
    code, out = call('/api/scenes', {'scenes': [{'name': 'Evening', 'actions': [{'target': AC, 'do': 'set:target=23'},
                                                                                  {'target': AC, 'do': 'set:swing=on'}]}]}, S)
    check(code == 200, 'a scene with the AC: %s %r' % (code, out))
    n = len(hall.climate_cmds)
    sid = (d.scenes() or [{}])[0].get('id')
    code, out = call('/api/scene/run', {'id': sid}, SO)
    check(code == 200 and until(lambda: {('target', 23), ('swing', 'on')} <= {(c[2].get('attr'), c[2].get('value'))
                                                                              for c in hall.climate_cmds[n:]}, 6),
          'the scene: %s %r' % (code, hall.climate_cmds[n:]))
    until(lambda: live(AC).get('target') == 23 and live(AC).get('swing') == 'on', 4)
    mem = {m['name']: m for m in d._obj_members('device', AC, d.store.device(AC), values=True)}
    check(mem.get('set_mode', {}).get('kind') == 'proc' and mem.get('set_target', {}).get('takes') == 'value'
          and 'set_swing' in mem and mem.get('target', {}).get('value') == 23 and mem.get('current') is not None
          and 'climate' in mem.get('type', {}).get('doc', ''), 'the script members: %r' % sorted(mem))
    n = len(hall.climate_cmds)
    said = d.object_call('AC living room', 'set_mode', 'dry', origin='the object view')
    check(until(lambda: any(c[2] == {'attr': 'mode', 'value': 'dry'} for c in hall.climate_cmds[n:]), 4),
          'AC living room.set_mode(dry): %r %r' % (said, hall.climate_cmds[n:]))
    time.sleep(0.3)

    print('the Stream Deck')
    items = {it['id']: it for it in d.deck_items(fresh=True)}
    it = items.get(AC) or {}
    check(it.get('kind') == 'thermostat' and it.get('cap') == 'climate' and it.get('icon') == 'thermostat'
          and [a['key'] for a in it.get('attrs') or []] == ['target', 'mode', 'fan', 'swing']
          and it['attrs'][1].get('values') == mockesp_modules.MODES and it['attrs'][0].get('step') == 1
          and set(it.get('actions') or []) >= {'set', 'step', 'on', 'off', 'toggle'}
          and it['state']['attrs'].get('mode') == 'dry' and it['state']['value'] == 26.5
          and it['state']['attrs'].get('local_temperature') == 26.5, 'the deck item: %r' % it)
    XL = {'id': 'C0FFEE00XL09', 'type': 2, 'name': 'Stream Deck XL', 'cols': 8, 'rows': 4, 'approved': True}
    caps = zigmon.Daemon.deck_default_caps()
    caps['climate'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
    inst = {'id': 'b1' * 16, 'name': 'DESK', 'decks': [XL], 'caps': caps}
    out_item = d.deck_item_out(caps, it)
    check(out_item['allowed'] is True and out_item['kind'] == 'thermostat' and out_item['hold'] is False
          and out_item['attrs'][1]['type'] == 'enum', 'deck_item_out: %r' % out_item)

    def deck(body):
        d._deck_setup()
        d._deck_rates.clear()
        return d.deck_do(inst, dict(body, deck=XL['id']))
    # the Thermostat key: its press cycles the mode (set, attr mode), its dial turns the target (step)
    n = len(hall.climate_cmds)
    code, out = deck({'id': AC, 'action': 'set', 'attr': 'mode', 'value': 'fan'})
    check(code == 200 and until(lambda: any(c[2] == {'attr': 'mode', 'value': 'fan'} for c in hall.climate_cmds[n:]), 4),
          'the key\'s mode: %s %r %r' % (code, out, hall.climate_cmds[n:]))
    time.sleep(0.3)
    n = len(hall.climate_cmds)
    code, out = deck({'id': AC, 'action': 'step', 'attr': 'target', 'delta': 2})
    check(code == 200 and until(lambda: any(c[2] == {'attr': 'target', 'value': 25} for c in hall.climate_cmds[n:]), 4),
          'the dial\'s target: %s %r %r' % (code, out, hall.climate_cmds[n:]))
    code, out = deck({'id': AC, 'action': 'set', 'attr': 'target', 'value': 40})
    check(code == 400, 'a target out of range from the deck: %s %r' % (code, out))
    code, out = deck({'id': AC, 'action': 'set', 'attr': 'mode', 'value': 'disco'})
    check(code == 400, 'a mode it has not got: %s %r' % (code, out))
    time.sleep(0.3)
    n = len(hall.climate_cmds)
    code, out = deck({'id': AC, 'action': 'off'})
    check(code == 200 and until(lambda: any(c[1] == 'off' for c in hall.climate_cmds[n:]), 4), 'off from the deck: %s %r' % (code, out))
    caps['climate'] = {'on': False, 'all': False, 'targets': [], 'hold': True}
    code, out = deck({'id': AC, 'action': 'on'})
    check(code == 403, 'climate not granted: %s %r' % (code, out))

    # ---- 4. the Configure dialog's lists -------------------------------------------------------
    print('the configure lists')
    code, out = esp({'action': 'config_get', 'id': HALL_ID})
    secs = {s['id']: s for s in out.get('sections') or []}
    bs = secs.get('blesense') or {'fields': []}
    check(bs['fields'][0]['key'] == 'enabled' and bs['fields'][0]['type'] == 'bool' and bs['fields'][0]['value'] is True,
          'enabled first: %r' % bs['fields'][:1])
    devs = next((f for f in bs['fields'] if f['key'] == 'devices'), {})
    check(devs.get('type') == 'objects' and [f['key'] for f in devs.get('item_fields') or []] == ['name', 'mac', 'kind']
          and devs['value'][0] == {'name': 'Living room', 'mac': 'a4:c1:38:11:22:33', 'kind': 'pvvx'}
          and devs['item_fields'][2]['options'][0]['value'] == 'pvvx' and devs.get('max_items') == 16,
          'the devices field: %r' % devs)
    btn = next((f for f in secs['ir']['fields'] if f['key'] == 'buttons'), {})
    check(btn.get('can_add') is False and [f['key'] for f in btn['item_fields'] if f['readonly']] == ['protocol', 'code'],
          'the learned buttons field: %r' % btn)
    new = [{'name': 'Living room', 'mac': 'a4:c1:38:11:22:33', 'kind': 'pvvx', '_was': 0},
           {'name': 'Kids room', 'mac': 'a4:c1:38:aa:bb:cc', 'kind': 'atc'}]
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'blesense', 'values': {'devices': new}})
    check(code == 200 and hall.mods['blesense']['devices'] == [{'name': 'Living room', 'mac': 'a4:c1:38:11:22:33', 'kind': 'pvvx'},
                                                              {'name': 'Kids room', 'mac': 'a4:c1:38:aa:bb:cc', 'kind': 'atc'}],
          'a sensor added, one removed: %s %r %r' % (code, out, hall.mods['blesense']['devices']))
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'blesense',
                     'values': {'devices': [{'name': 'X', 'mac': 'not a mac', 'kind': 'atc'}]}})
    check(code == 400 and 'MAC' in (out.get('errors') or {}).get('devices', ''), 'the gateway\'s own error: %s %r' % (code, out))
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'blesense',
                     'values': {'devices': [{'name': 'X', 'mac': 'a4:c1:38:aa:bb:cd', 'kind': 'nope'}]}})
    check(code == 400 and 'Kind' in (out.get('errors') or {}).get('devices', ''), 'an option it has not: %s %r' % (code, out))
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'blesense',
                     'values': {'devices': [{'name': 'X', 'mac': 'a4:c1:38:aa:bb:cd', 'colour': 'red'}]}})
    check(code == 400 and 'colour' in (out.get('errors') or {}).get('devices', ''), 'an unknown key: %s %r' % (code, out))
    # learned buttons: renamed, the code kept as it was (read only), a typed one refused
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'ir',
                     'values': {'buttons': [{'name': 'TV on/off', 'remote': 'TV', 'code': 'forged', '_was': 0}]}})
    check(code == 200 and hall.mods['ir']['buttons'] == [{'name': 'TV on/off', 'remote': 'TV', 'protocol': 'NEC',
                                                         'code': '0x20DF10EF'}], 'a learned button renamed: %s %r %r'
          % (code, out, hall.mods['ir']['buttons']))
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'ir',
                     'values': {'buttons': [{'name': 'Typed', 'remote': 'TV'}]}})
    check(code == 400 and 'learn' in (out.get('errors') or {}).get('buttons', ''), 'a typed code: %s %r' % (code, out))
    # the list of strings, as before
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'time', 'values': {'ntp': ['a.pool', 'b.pool']}})
    check(code == 200 and hall.config['time']['ntp'] == ['a.pool', 'b.pool'], 'a list of strings: %s %r' % (code, out))
    # bulk: a module section to two gateways
    pair(gar)
    code, out = esp({'action': 'config_bulk', 'ids': [HALL_ID, GAR_ID], 'section': 'rf433',
                     'values': {'radio': 'cc1101', 'enabled': True}})
    res = {r['id']: r for r in out.get('results') or []}
    check(code == 200 and res.get(HALL_ID, {}).get('ok') and res.get(GAR_ID, {}).get('ok')
          and hall.mods['rf433']['radio'] == 'cc1101' and gar.mods['rf433']['radio'] == 'cc1101'
          and gar.modules_on['rf433'], 'the bulk apply: %s %r' % (code, out))
    check(until(lambda: dev('rf433.doorbell', GAR_ID) in ents(), 6), 'the garage\'s 433 MHz devices after the bulk')
    code, out = esp({'action': 'template_save', 'id': HALL_ID, 'name': 'House modules'})
    t = (out.get('template') or {}).get('sections') or {}
    check(code == 200 and t.get('blesense', {}).get('devices', [{}])[0].get('name') == 'Living room'
          and t.get('blesense', {}).get('enabled') is True, 'a template keeps the lists: %s %r' % (code, t.get('blesense')))

    # ---- 5. presence --------------------------------------------------------------------------
    print('presence by a BLE tag')
    tags = d.status().get('esp_tags') or []
    check(tags and tags[0]['value'] == KEYS and tags[0]['module'] == 'blepresence', 'the tags offered: %r' % tags)
    code, out = call('/api/people', {'people': [{'name': 'Jana', 'macs': [KEYS], 'grace_s': 1, 'notify': False}]}, S)
    check(code == 200, 'a person with a tag: %s %r' % (code, out))
    pid = (d.people() or [{}])[0].get('id')
    check(until(lambda: (d.presence.get(pid) or {}).get('home') is False, 4), 'not out at first: %r' % d.presence.get(pid))
    n = len(events())
    hall.tag('Jana keys', True)
    check(until(lambda: (d.presence.get(pid) or {}).get('home') is True, 5), 'the tag here, not home: %r' % d.presence.get(pid))
    check(had('Jana arrived', n), 'the arrival said: %r' % events()[n:])
    ps = next(p for p in d.presence_state()['people'] if p['id'] == pid)
    check('in range' in ps['reason'] and d.presence_state()['known'] is True and d.presence_state()['anyone_home'] is True,
          'the presence state: %r %r' % (ps['reason'], d.presence_state()['known']))
    code, out = call('/api/people', {'people': [{'name': 'Jana', 'macs': ['esp:nothing']}]}, S)
    check(code == 400, 'a tag that is not one: %s %r' % (code, out))
    hall.tag('Jana keys', False)
    check(until(lambda: (d.presence.get(pid) or {}).get('home') is False, 6), 'the tag gone, still home: %r' % d.presence.get(pid))
    check(had('Jana left', n), 'the departure said: %r' % events()[n:])

    # ---- 6. received codes ---------------------------------------------------------------------
    print('received codes as button presses')
    code, out = call('/api/bindings', {'bindings': [{'device': IR_RX, 'action': 'TV on/off', 'plug': AC, 'do': 'off'},
                                                    {'device': IR_RX, 'action': 'NEC 0x00FF00FF', 'plug': AC, 'do': 'on'},
                                                    {'device': RF_RX, 'action': 'Doorbell', 'plug': SOCKET, 'do': 'on'}]}, S)
    check(code == 200, 'the bindings: %s %r' % (code, out))
    d.ESP_RESULT_S = 8
    n = len(hall.climate_cmds)
    hall.ir_receive('TV on/off')
    check(until(lambda: any(c[1] == 'off' for c in hall.climate_cmds[n:]), 5), 'the named code did not fire: %r' % hall.climate_cmds[n:])
    rx = d.store.device(IR_RX) or {}
    check(rx.get('kind') == 'Receiver' and 'TV on/off' in ((rx.get('exposes') or {}).get('action') or {}).get('values', []),
          'the receiver device: %r' % rx)
    row = next((x for x in d.status()['devices'] if x['id'] == IR_RX), {})
    check(row.get('has_action') and 'TV on/off' in row.get('actions') or [], 'the receiver as a button: %r' % row.get('actions'))
    time.sleep(0.3)
    n = len(hall.climate_cmds)
    hall.ir_receive(None, 'NEC', '0x00FF00FF')
    check(until(lambda: any(c[1] == 'on' for c in hall.climate_cmds[n:]), 5), 'the unnamed code did not fire')
    check(until(lambda: live(IR_RX).get('last_code') == 'NEC 0x00FF00FF', 3), 'its last code: %r' % live(IR_RX))
    hall.rf_receive('Doorbell')
    check(until(lambda: live(SOCKET).get('state') == 'on', 5), 'the doorbell did not switch the socket: %r' % live(SOCKET))
    check(until(lambda: live(BELL).get('state') is True, 3), 'the doorbell sensor: %r' % live(BELL))
    check(had('Doorbell') and any(e == 'TV on/off' for e in events()), 'the presses as events')

    # ---- 7. switched off: gone, kept, back ------------------------------------------------------
    print('switched off: its devices kept, marked gone')
    d.store.flush(10)
    before = keys(AC)
    n = len(events())
    code, out = switch('ir', False)
    check(code == 200 and out.get('module') == {'id': 'ir', 'enabled': False} and not hall.modules_on['ir'], 'ir off: %s %r'
          % (code, out))
    # (5.77.5) kept while its module is off: no card of its own on the dashboard - the gateway's window lists it
    check(AC not in ents(), 'the AC kept with no card of its own: %r' % ents().get(AC))
    g = gwv() or {}
    gone = {x['id']: x for x in g.get('gone') or []}
    check(gone.get('ir.ac_ac_living_room', {}).get('module_off') is True and 'ir.tv_power' in gone, 'the gone list: %r' % gone)
    check(d.store.device(AC) and not d.store.device(AC).get('removed') and keys(AC) == before,
          'its device or history lost: %r %r' % (d.store.device(AC), keys(AC)))
    check((d.live.get(AC) or {}).get('availability') == 'offline', 'the AC not offline')
    check(had('switched off: Infrared (2 devices kept, marked gone)', n) or had('module Infrared switched off', n),
          'ir off said: %r' % events()[n:])
    check((d.live.get(IR_RX) or {}).get('availability') == 'offline', 'the IR receiver not offline')
    code, out = call('/api/esp/command', {'id': AC, 'action': 'on'}, SO)
    check(code in (404, 502), 'a command to a gone AC: %s %r' % (code, out))
    code, out = switch('ir', True)
    check(code == 200 and until(lambda: not (ents().get(AC) or {}).get('gone'), 6) and AC in ents(), 'ir on again: %r' % ents().get(AC))
    check(until(lambda: (d.live.get(AC) or {}).get('availability') == 'online', 6), 'the AC back online')
    check(not [x for x in (gwv() or {}).get('gone') or [] if x['module'] == 'ir' and x['module_off']]
          and 'ir.ac_ac_living_room' not in {x['id'] for x in (gwv() or {}).get('gone') or []},
          'still gone: %r' % (gwv() or {}).get('gone'))
    code, out = switch('blesense', False)
    check(code == 200 and out.get('reboot') is True, 'blesense off: %s %r' % (code, out))
    # (5.77.5) kept while blesense is off: on the gateway's kept list, no card of its own
    check(until(lambda: LIVING not in ents() and any(x.get('module_off') and LIVING.endswith(':' + x['id'])
                                                     for x in (gwv() or {}).get('gone') or []), 12),
          'the thermometer not kept after the restart')
    check('temperature' in keys(LIVING), 'the thermometer\'s history lost')

    # a firmware without the switch
    old = hall.mod_sections

    def no_switch():
        secs_ = old()
        for s in secs_:
            s['fields'] = [f for f in s['fields'] if f['key'] != 'enabled']
        return secs_
    hall.mod_sections = no_switch
    code, out = switch('rf433', False)
    check(code == 400 and '1.1.0' in out.get('error', ''), 'no switch in its firmware: %s %r' % (code, out))
    hall.mod_sections = old

    # ---- 8. the page ---------------------------------------------------------------------------
    print('the page')
    switch('ir', True)
    switch('blepresence', True) if not hall.modules_on['blepresence'] else None
    code, out = switch('blesense', True)
    until(lambda: LIVING in ents() and not ents()[LIVING].get('gone'), 12)
    # a few readings for its history chart
    with d.store.lock:
        now = int(time.time())
        for i in range(48):
            d.store.db.execute('INSERT INTO samples (device, ts, key, value) VALUES (?, ?, ?, ?)',
                               (LIVING, now - (48 - i) * 1800, 'temperature', 21 + 2.5 * __import__('math').sin(i / 5.0)))
            d.store.db.execute('INSERT INTO samples (device, ts, key, value) VALUES (?, ?, ?, ?)',
                               (LIVING, now - (48 - i) * 1800, 'humidity', 45 + 6 * __import__('math').cos(i / 7.0)))
        d.store.db.commit()
    d.esp_command(HALL_ID, 'ir.ac_ac_living_room', 'set:mode=cool', 'the test')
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
        (W / 'page.js').write_text((HERE / 'test' / 'review560_esp32_modules_ui.js').read_text())
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'hall': HALL_ID, 'shots': shots, 'ac': AC, 'living': LIVING}
        got = subprocess.run(['node', str(W / 'page.js')], capture_output=True, text=True, timeout=900, cwd=str(W),
                             stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) > 10, 'the page checked too little: %r' % res.get('checked'))
        check(hall.modules_on['blepresence'] is not None, 'the page')
finally:
    for g in GWS.values():
        try:
            g.close()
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
