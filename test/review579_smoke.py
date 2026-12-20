#!/usr/bin/env python3
"""5.79: smoke, gas and carbon monoxide detectors (an Aqara JY-GZ-01AQ and the like), the daemon's side.

  * a detector is a kind of its own ("smoke"), not a door: for the desktop app's alerts, the watchdog, the cards;
  * its card leads with Smoke and the density in dB/m (not its battery's voltage), and is red (crit, "SMOKE")
    the moment it says smoke - gas and carbon monoxide the same;
  * a binary setting (the green blink, the linkage alarm) reaches Zigbee2MQTT as true / false, not as the words
    "true" / "false" (its converter took the string "false" for true);
  * the self-test: asked from the dashboard it goes out as {"selftest": "selftest"} and its time is kept; heard
    from the detector (test: true) it is kept too, said once, and its end is an event;
  * the desktop app's Smoke window (topic "smoke", app-only, in hello's list) and the Stream Deck's key: alarm
    first, the room, the battery, the last self-test; never a Zigbee address.

    python3 test/review579_smoke.py < /dev/null

Every name and address here is made up.
"""
import json
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-smoke-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': 0, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'notifier_dir': str(W / 'noapp'),
    'heating_enforce': 'never'})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.heating_apply = lambda *a, **k: None
d._ntf_setup()

SMOKE, GASD, DOOR = '0x54ef441000000001', '0x54ef441000000002', '0x00158d0003000103'
AQARA = {'smoke': {'access': 5, 'type': 'binary'}, 'smoke_density': {'access': 5, 'type': 'numeric'},
         'smoke_density_dbm': {'access': 5, 'type': 'numeric', 'unit': 'dB/m'},
         'selftest': {'access': 2, 'type': 'enum', 'values': ['selftest']}, 'test': {'access': 1, 'type': 'binary'},
         'buzzer': {'access': 2, 'type': 'enum', 'values': ['mute', 'alarm']},
         'heartbeat_indicator': {'access': 7, 'type': 'binary'}, 'linkage_alarm': {'access': 7, 'type': 'binary'},
         'battery': {'access': 1, 'type': 'numeric'}, 'voltage': {'access': 1, 'type': 'numeric'},
         'power_outage_count': {'access': 1, 'type': 'numeric'}}
for ident, name, exposes in ((SMOKE, 'Smoke-Satna', AQARA),
                             (GASD, 'Plyn-Kuchyne', {'gas': {'access': 1, 'type': 'binary'},
                                                     'gas_density': {'access': 1, 'type': 'numeric'}}),
                             (DOOR, 'Dvere-Vchod', {'contact': {'access': 1, 'type': 'binary'}})):
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': exposes})
    d.names[name] = ident


def report(name, payload):
    d.handle_zigbee(name, json.dumps(payload).encode())


report('Smoke-Satna', {'smoke': False, 'smoke_density': 0, 'smoke_density_dbm': 0, 'test': False, 'battery': 100,
                       'voltage': 3073, 'power_outage_count': 10, 'heartbeat_indicator': False, 'linkage_alarm': True,
                       'buzzer_manual_mute': False, 'linkquality': 172})
report('Plyn-Kuchyne', {'gas': False, 'gas_density': 0, 'linkquality': 120})
report('Dvere-Vchod', {'contact': True, 'battery': 90})
d.store.set_meta('rooms', json.dumps([{'id': 'r1', 'name': 'Šatna'}]))
d.store.set_meta('room_of', json.dumps({SMOKE: 'r1'}))
d.reload_devices()


def desc(ident):
    d._described.pop(ident, None)
    return d.describe(d.store.device(ident), d.live.get(ident))


print('a detector is a kind of its own')
check(d._ntf_dev_kind(d.store.device(SMOKE)) == 'smoke', 'the desktop app\'s kind of the smoke detector')
check(d._ntf_dev_kind(d.store.device(GASD)) == 'smoke', 'the desktop app\'s kind of the gas detector')
check(d._ntf_dev_kind(d.store.device(DOOR)) == 'contact', 'a door stays a door')
check(d.device_kind(d.store.device(SMOKE)) == 'smoke', 'the watchdog\'s kind of the detector')
check(d.WATCH_SILENT.get('smoke') == 12 * 3600, 'the watchdog\'s patience with a detector')

print('its card: Smoke first, clear; then red on smoke')
one = desc(SMOKE)
keys = [h['key'] for h in one['headline']]
check(keys[:2] == ['smoke', 'smoke_density_dbm'], 'the headline leads with smoke and the density: %s' % keys)
check(one['level'] == 'ok', 'clear is ok: %s %s' % (one['level'], one['reasons']))
check(one['values']['smoke_density_dbm']['unit'] == 'dB/m', 'the density in dB/m')
check(one['values']['power_outage_count']['label'] == 'Power outages', 'its words: %s' % one['values']['power_outage_count'])
check(one.get('smoke_tested') is None, 'never tested yet')
check(desc(DOOR).get('smoke_tested') is None, 'a door has no self-test')
report('Smoke-Satna', {'smoke': True, 'smoke_density_dbm': 0.2})
one = desc(SMOKE)
check(one['level'] == 'crit' and 'SMOKE' in one['reasons'], 'smoke is critical: %s %s' % (one['level'], one['reasons']))
report('Plyn-Kuchyne', {'gas': True})
check('GAS' in desc(GASD)['reasons'], 'gas is critical too')
report('Plyn-Kuchyne', {'gas': False})
report('Smoke-Satna', {'smoke': False, 'smoke_density_dbm': 0})
check(desc(SMOKE)['level'] == 'ok', 'clear again')

print('commands to it')
for k in ('selftest', 'buzzer', 'heartbeat_indicator', 'linkage_alarm'):
    check(d._valid_target('zb:%s:%s' % (SMOKE, k)) == 'zb:%s:%s' % (SMOKE, k), 'the dashboard may set %s' % k)
    check(any(t['value'] == 'zb:%s:%s' % (SMOKE, k) for t in d.zigbee_targets()), '%s among the targets' % k)
check(d._valid_target('zb:%s:test' % SMOKE) is None, 'a read-only key is not a target')
sent = []
d.connected, d.client = True, object()
d.say = lambda topic, payload, **k: sent.append((topic, json.loads(payload)))
ok, msg = d.zigbee_switch(SMOKE, 'heartbeat_indicator', 'set:false', 'the dashboard')
check(ok and sent and sent[-1][1] == {'heartbeat_indicator': False}, 'false as false: %s' % sent[-1:])
ok, msg = d.zigbee_switch(SMOKE, 'linkage_alarm', 'set:true', 'the dashboard')
check(ok and sent[-1][1] == {'linkage_alarm': True}, 'true as true: %s' % sent[-1:])
ok, msg = d.zigbee_switch(SMOKE, 'buzzer', 'set:mute', 'the dashboard')
check(ok and sent[-1][1] == {'buzzer': 'mute'}, 'the siren muted: %s' % sent[-1:])
before = time.time()
ok, msg = d.zigbee_switch(SMOKE, 'selftest', 'set:selftest', 'the dashboard')
check(ok and sent[-1][1] == {'selftest': 'selftest'}, 'the self-test asked for: %s' % sent[-1:])
check(sent[-1][0].endswith('/Smoke-Satna/set'), 'to its own topic: %s' % sent[-1][0])
t = d.smoke_tested_at(SMOKE)
check(t is not None and t >= int(before), 'its time kept: %s' % t)
check(json.loads(d.store.get_meta('smoke_tested') or '{}').get(SMOKE) == t, 'and written down')
check(desc(SMOKE).get('smoke_tested') == t, 'on its card')
d._smoke_tested[SMOKE] = int(time.time()) - 40 * 86400       # long ago, then heard from the detector itself
report('Smoke-Satna', {'test': True})
check(d.smoke_tested_at(SMOKE) >= int(before), 'a test the detector ran (its button) kept too')
report('Smoke-Satna', {'test': False})
d.store.flush(10)
with d.store.lock:
    ev = [r[0] for r in d.store.db.execute('SELECT detail FROM events WHERE device = ? ORDER BY id', (SMOKE,)).fetchall()]
check(sum(1 for e in ev if e.startswith('self-test started')) == 2, 'started said once each time: %s' % ev)
check('self-test finished' in ev, 'its end said: %s' % ev)

print('the desktop app\'s Smoke window and the deck\'s key')
check('smoke' in d.NOTIFIER_MORE_TOPICS, 'the Smoke window is a topic')
report('Smoke-Satna', {'smoke': True})
top = d._ntf_topic_smoke()
check(top['alarm'] == 1 and top['detectors_n'] == 2, 'one in alarm of two: %s' % {k: top[k] for k in ('alarm', 'detectors_n')})
first = top['detectors'][0]
check(first['name'] == 'Smoke-Satna' and first['state'] == 'smoke' and first['room'] == 'Šatna',
      'the alarm first, with its room: %s' % first)
check(first['battery'] == 100 and first['outages'] == 10 and first['tested_at'], 'its battery, outages and test: %s' % first)
check(first['detects'] == ['smoke'] and top['detectors'][1]['detects'] == ['gas'], 'what each detects')
check('0x54ef' not in json.dumps(top), 'no Zigbee address in the window')
item = d._deck_smoke_item(d._ntf_rooms())
check(item and item[0]['id'] == 'house:smoke' and item[0]['kind'] == 'smoke', 'the deck key: %s' % item)
check(item[0]['state']['value_text'] == 'SMOKE: Smoke-Satna' and item[0]['state']['on'] is False, 'says which: %s' % item[0]['state'])
report('Smoke-Satna', {'smoke': False})
item = d._deck_smoke_item(d._ntf_rooms())
check(item[0]['state']['value_text'] == 'all clear' and item[0]['state']['on'] is True, 'all clear: %s' % item[0]['state'])

print('the Sensors page: the detectors a kind of their own')
check(d.set_sensors_hidden(['cat:smoke']) == ['cat:smoke'], 'the detectors can be left off the Sensors page')
d.set_sensors_hidden([])

print('FAILED: %d' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
