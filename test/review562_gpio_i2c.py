#!/usr/bin/env python3
"""5.62: ZIGMon's side of esp32/PROTOCOL.md section 16 - firmware 1.3's GPIO, I2C sensors, 1-Wire and local
rules - against test/mockesp_generic.py.

  * the entities: a relay (switch), a door contact and a button (binary_sensor), a dimmer (light), a meter (sensor
    with value_attr "total"), an I2C BME280 / SCD41 and a DS18B20 (sensors with value_attr): devices of the house;
  * a sensor whose value is one of its attrs is recorded as that attr only (history: temperature, co2, total), and
    its value is said "Value", not "State";
  * commands: the relay on / toggle, the dimmer's brightness (set:40);
  * a button's presses (gpio_received): presses of the module's receiver "GPIO buttons" ("Doorbell double");
  * a local rule that ran on the gateway (localrule_fired): said in the events;
  * remote configuration: an objects field with more than 16 item fields kept whole, each with its `when`;
    the gpio section saved back with its items;
  * the Stream Deck: the relay a switch (cap switch), the meter a reading (cap view), the door a state;
  * permissions: a viewer may not switch the relay.

    python3 test/review562_gpio_i2c.py < /dev/null

Ports 21010 (the API) and 21011 (the fake gateway). Every name is made up.
"""
import json
import socket
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-562g-'))
API_PORT, HALL_PORT = 21010, 21011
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


for p in (API_PORT, HALL_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp_generic                                      # noqa: E402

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
hall = mockesp_generic.GenericGateway(HALL_PORT, name='Hall gateway', gw_id=HALL_ID).start()
threading.Thread(target=d.rule_worker, daemon=True).start()
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def dev(eid):
    return 'esp:%s:%s' % (HALL_ID, eid)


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


def ents():
    return {e['id']: e for e in d.status()['esp']['entities']}


def live(dev_id):
    return (d.live.get(dev_id) or {}).get('payload') or {}


def keys(dev_id):
    d.store.flush(10)
    return set(d.store.keys_for(dev_id))


RELAY, DOOR, BELL, STRIP, METER = dev('gpio.relay'), dev('gpio.door'), dev('gpio.bell'), dev('gpio.strip'), dev('gpio.meter')
LIVING, OFFICE, BOILER, RULE = dev('i2c.living'), dev('i2c.office'), dev('onewire.boiler'), dev('localrules.bell_pump')

try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('tablet', 'viewer', 'tablet pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'tablet', 'password': 'tablet pass 12'})[1].get('token') or ''
    check(S and SV, 'the sign-ins')

    print('pairing, the entities')
    hall.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % HALL_PORT, 'code': hall.code[0],
                     'fingerprint': hall.fingerprint, 'confirmed': True})
    check(code == 200, 'pairing: %s %r' % (code, out))
    check(until(lambda: (d.esp_row(HALL_ID) or {}).get('id'), 8), 'not paired')
    code, out = esp({'action': 'detect', 'id': HALL_ID})
    check(code == 200, 'detect: %s %r' % (code, out))
    check(until(lambda: {RELAY, DOOR, BELL, STRIP, METER, LIVING, OFFICE, BOILER, RULE} <= set(ents()), 10),
          'the entities: %r' % sorted(ents()))
    e = ents()
    check(e.get(RELAY, {}).get('type') == 'switch' and e.get(DOOR, {}).get('type') == 'binary_sensor'
          and e.get(STRIP, {}).get('type') == 'light' and e.get(METER, {}).get('type') == 'sensor', 'the types: %r'
          % {k: v.get('type') for k, v in e.items()})
    row = d.esp_row(HALL_ID)
    used = {x['id']: x for x in d.esp_used(row)}
    check(used.get('gpio.meter', {}).get('value_attr') == 'total' and used.get('i2c.office', {}).get('value_attr') == 'co2'
          and used.get('gpio.door', {}).get('device_class') == 'door', 'value_attr / device_class kept: %r' % used.get('gpio.meter'))
    check(((d.store.device(METER) or {}).get('exposes') or {}).get('total', {}).get('unit') == 'kWh'
          and 'state' not in ((d.store.device(METER) or {}).get('exposes') or {}), 'the meter exposes its total, not a state: %r'
          % (d.store.device(METER) or {}).get('exposes'))

    print('history: a value that is an attr is recorded once')
    check(until(lambda: live(OFFICE).get('co2') == 784, 8), 'the SCD41 read: %r' % live(OFFICE))
    check('state' not in live(OFFICE) and live(OFFICE).get('temperature') == 23.1, 'its value twice: %r' % live(OFFICE))
    check(until(lambda: live(BOILER).get('temperature') == 58.44, 6) and 'state' not in live(BOILER), 'the DS18B20: %r' % live(BOILER))
    # (the first events after the start may be read as the state it starts from: said again until heard)
    check(until(lambda: hall.set_value('gpio.meter', 14830.25) or live(METER).get('total') == 14830.25, 8, 0.7) and 'state' not in live(METER), 'the meter: %r %r' % (live(METER), hall.events[-3:]))
    check(until(lambda: 'total' in keys(METER) and 'co2' in keys(OFFICE), 6), 'the history keys: %r %r' % (keys(METER), keys(OFFICE)))
    hall.set_value('gpio.door', True)
    check(until(lambda: live(DOOR).get('state') is True, 6), 'the door opened: %r' % live(DOOR))

    print('commands')
    ok, words = d.esp_command(HALL_ID, 'gpio.relay', 'on', 'the test')
    check(ok and until(lambda: ('gpio.relay', 'on', {}) in hall.gen_cmds, 4), 'relay on: %s %r' % (words, hall.gen_cmds))
    ok, words = d.esp_command(HALL_ID, 'gpio.strip', 'set:40', 'the test')
    check(ok and until(lambda: any(c[0] == 'gpio.strip' and c[1] == 'set' and (c[2].get('value') == 40 or
                                                                                 c[2].get('values', {}).get('brightness') == 40)
                                   for c in hall.gen_cmds), 4), 'the dimmer: %s %r' % (words, hall.gen_cmds))
    code, out = call('/api/esp/command', {'id': RELAY, 'action': 'off'}, SV)
    check(code in (401, 403), 'a viewer switched the relay: %s %r' % (code, out))

    print('presses and local rules')
    hall.press('bell', 'double')
    RX = dev('gpio.received')
    check(until(lambda: live(RX).get('action') == 'Doorbell double', 6), 'the press: %r' % live(RX))
    check('GPIO buttons' in ((d.store.device(RX) or {}).get('name') or ''), 'the receiver\'s name: %r' % d.store.device(RX))
    hall.fire_rule()
    check(until(lambda: any('ran its local rule Bell toggles the pump' in x for x in events()), 6), 'the rule in the events')

    print('remote configuration: objects with more than 16 item fields, and when')
    cfg = d.esp_config_get(HALL_ID)
    sec = next((s for s in cfg.get('sections') or [] if s['id'] == 'gpio'), {})
    items = next((f for f in sec.get('fields') or [] if f['key'] == 'items'), {})
    fl = items.get('item_fields') or []
    check(len(fl) == 25, 'all item fields kept: %d' % len(fl))
    check(any(f.get('when') == {'kind': ['counter']} for f in fl) and next(f for f in fl if f['key'] == 'gpio').get('when') is None,
          'when kept: %r' % [f.get('when') for f in fl][:6])
    check(any(x.get('gpio') == 15 for x in items.get('value') or []), 'the GPIO of an item shown (not taken for a secret): %r'
          % (items.get('value') or [])[:1])
    new = [dict(x, _was=i) for i, x in enumerate(items['value'])] + [{'name': 'Garage contact', 'kind': 'input', 'gpio': 39}]
    code, out = esp({'action': 'config_set', 'id': HALL_ID, 'section': 'gpio', 'values': {'items': new}})
    check(code == 200 and any(x.get('name') == 'Garage contact' for x in hall.items('gpio'))
          and any(x.get('id') == 'relay' for x in hall.items('gpio')), 'saved, the ids kept: %s %r' % (code, hall.items('gpio')))
    check(any(s['id'] == 'wifinets' for s in cfg.get('sections') or []) and any(s['id'] == 'recovery' for s in cfg.get('sections') or []),
          'the wifinets and recovery sections')

    print('the Stream Deck')
    items = {x['id']: x for x in d._deck_esp_items({})}
    check(items.get(RELAY, {}).get('cap') == 'switch' and items.get(METER, {}).get('cap') == 'view'
          and items.get(DOOR, {}).get('icon') == 'contact' and items.get(STRIP, {}).get('kind') == 'light',
          'deck items: %r' % {k: (v.get('cap'), v.get('kind')) for k, v in items.items()})
    check(items.get(DOOR, {}).get('state', {}).get('on') is True, 'the door as a state: %r' % items.get(DOOR, {}).get('state'))
finally:
    try:
        hall.close()
    except Exception:
        pass
    try:
        d.store.flush(5)
    except Exception:
        pass

if bad:
    print('\n'.join(LOG[-12:]))
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
