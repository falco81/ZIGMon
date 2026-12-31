#!/usr/bin/env python3
"""Bug hunt (round 2): the automation core - rules, schedules, waits.

  * "A OR B, AND C": C becoming true while A already holds is the edge the rule fires on
    (it waited for A or B to change again, and never fired when C was the last to come true);
  * the hourly cap ("max per hour") in the week's dry run and in "What would happen";
  * "must hold" finished by the clock, then a wait: the cooldown is minded when it acts, not when it
    is armed (stamped at arming, the light never went off with a cooldown longer than the wait);
  * a text command taking a word aimed at who:me: "set:home" is home (it marked the sender out);
  * two heating changes at once (a scene with two rooms, a knob's burst) each keep what they set;

    python3 test/hunt2_automation.py < /dev/null

Every name, number and address here is made up.
"""
import json
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-hunt2-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    else:
        print('  ok: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': 20871, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
    'heating_enforce': 'never'})

RAN = []
d = zigmon.Daemon()
d.notify = lambda message, *a, **k: None
d.heating_apply = lambda *a, **k: None


def power(name, on):
    p = d.plugs[name]
    p.flat = dict(p.flat or {}, **{'switch.output': bool(on), 'switch.apower': 9.0 if on else 0.0})
    p.output = 1 if on else 0
    p.generated = int(time.time())
    p.error = None


def _run_binding(p, do, origin, pulse_ms=None, stagger=0.0):
    p.output_at = time.time()
    RAN.append((getattr(p, 'name', p), do, origin))
    if do in ('on', 'off', 'toggle'):
        power(p.name, do == 'on' or (do == 'toggle' and not p.output))


d._run_binding = _run_binding
d._run_zigbee_switch = lambda dev, key, do, origin, pulse_ms=None: RAN.append((dev, do, origin))

LAMP = 'Light-Hunt-Test'
PIR1, PIR2, DOOR = '0x00158d00cc000001', '0x00158d00cc000002', '0x00158d00cc000003'
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': LAMP, 'host': '127.0.0.1:1', 'switch_id': 0, 'kind': 'plug', 'role': 'light', 'host_state': 'enabled'}],
    'sensors': []}))
d.reload_devices()
power(LAMP, False)
for ident, name, ex in ((PIR1, 'PIR-Hunt-1', 'occupancy'), (PIR2, 'PIR-Hunt-2', 'occupancy'),
                        (DOOR, 'Door-Hunt', 'contact')):
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': 'EndDevice',
                           'exposes': {ex: {'access': 1, 'type': 'binary'}}})
    d.names[name] = ident


def report(name, payload):
    d.handle_zigbee(name, json.dumps(payload).encode())
    d.fire_rules(d.names[name], name, payload)
    time.sleep(0.15)


try:
    print('"PIR1 OR PIR2, AND the door open": the door opening last is the edge')
    d.save_rules([{'id': 'or3', 'device': PIR1, 'key': 'occupancy', 'op': '==', 'value': 1, 'plug': LAMP,
                   'do': 'on', 'cooldown_s': 0, 'device2': PIR2, 'key2': 'occupancy', 'op2': '==',
                   'value2': 1, 'combine': 'or', 'device3': DOOR, 'key3': 'contact', 'op3': '==',
                   'value3': 0, 'combine3': 'and'}])
    report('Door-Hunt', {'contact': True})                # shut
    report('PIR-Hunt-2', {'occupancy': False})
    report('PIR-Hunt-1', {'occupancy': True})            # somebody there, the door shut: nothing
    check(d.plugs[LAMP].output == 0, 'motion with the door shut: the lamp stays off')
    report('Door-Hunt', {'contact': False})               # the door opens, PIR1 still occupied
    check(d.plugs[LAMP].output == 1, 'the door opens while PIR1 still sees somebody: the lamp on (RAN %r)' % RAN)
    check(RAN and 'Door-Hunt contact 0 == 0' in RAN[0][2], 'the origin names the door and its own key: %r' % RAN)
    del RAN[:]
    report('Door-Hunt', {'contact': False})               # the same again: no new edge
    check(not RAN, 'the door still open: no second firing (RAN %r)' % RAN)
    power(LAMP, False)
    report('PIR-Hunt-2', {'occupancy': True})            # the other side of the OR, its own event
    check(d.plugs[LAMP].output == 1, 'PIR2 sees somebody too: its own event, the lamp on')

    print('the hourly cap in "When would it have fired" and "What would happen"')
    THERM = '0x00158d00cc000004'
    d.store.upsert_device({'id': THERM, 'name': 'Therm-Hunt', 'source': 'zigbee', 'kind': 'EndDevice',
                           'exposes': {'temperature': {'access': 1, 'type': 'numeric'}}})
    d.names['Therm-Hunt'] = THERM
    base = int(time.time()) - 3 * 3600
    with d.store.lock:
        for i in range(12):                                   # 30 -> 20 -> 30 ... every 5 minutes
            d.store.db.execute('INSERT OR IGNORE INTO samples (ts,device,key,value) VALUES (?,?,?,?)',
                               (base + i * 300, THERM, 'temperature', 30.0 if i % 2 == 0 else 20.0))
        d.store.db.commit()
    hot = {'id': 'hot', 'device': THERM, 'key': 'temperature', 'op': '>', 'value': 25, 'plug': LAMP, 'do': 'on',
           'cooldown_s': 0, 'max_per_hour': 2}
    got = d.dryrun_rule(dict(hot))
    check(got['count'] == 2, 'six edges within the hour, at most 2 per hour: 2 fires (%r)' % got)
    got = d.dryrun_rule(dict(hot, max_per_hour=0))
    check(got['count'] == 6, 'no cap: all six edges (%r)' % got)
    d.save_rules([hot])
    d.rule_runtime['hot'] = {'holds': False, 'fired': 0.0, 'reading': 20.0,
                             'fire_log': [time.time() - 60, time.time() - 30]}
    report('Therm-Hunt', {'temperature': 20.0})
    w = d.what_would_happen(THERM, 'temperature', 28)
    one = [x for x in w['rules'] if x['id'] == 'hot']
    check(one and not one[0]['would_fire'] and 'hour' in one[0]['why'],
          'two fires in the last hour, at most 2: "What would happen" says it is held (%r)' % one)

    print('heating: two rooms set at once (a scene, "all night") both keep what they were told')
    import threading as _th
    d.save_rooms([{'id': 'rA', 'name': 'Hunt Bedroom'}, {'id': 'rB', 'name': 'Hunt Kitchen'}])
    d.save_heating({'rooms': {'rA': {'mode': 'plan'}, 'rB': {'mode': 'plan'}}})
    real_cfg = zigmon.Daemon.heating_config

    def slow_cfg(self):
        got = real_cfg(self)
        time.sleep(0.05)                  # a database busy for a moment, as a backup makes it
        return got
    d.heating_config = slow_cfg.__get__(d)
    ts = [_th.Thread(target=d.heat_target, args=('room:' + rid, 'set:night', 'a scene')) for rid in ('rA', 'rB')]
    [t.start() for t in ts]
    [t.join() for t in ts]
    d.heating_config = real_cfg.__get__(d)
    modes = {rid: (d.heating_config()['rooms'].get(rid) or {}).get('mode') for rid in ('rA', 'rB')}
    check(modes == {'rA': 'night', 'rB': 'night'}, 'both rooms on night: %r' % modes)
    d.heating_config = slow_cfg.__get__(d)
    ts = [_th.Thread(target=d.heat_target, args=('temp:rA', 'set:+0.5', 'a knob')) for _ in range(3)]
    [t.start() for t in ts]
    [t.join() for t in ts]
    d.heating_config = real_cfg.__get__(d)
    held = (d.heating_config()['rooms'].get('rA') or {}).get('hold_c')
    check(held == 18.5, 'three clicks of +0.5 from night (17): 18.5, not %r' % held)

    d.heat_target('room:rB', 'set:comfort', 'a test')
    d.heating_config = slow_cfg.__get__(d)
    ts = [_th.Thread(target=d.heat_target, args=('room:rB', 'cycle:comfort.eco.night', 'a button')) for _ in range(2)]
    [t.start() for t in ts]
    [t.join() for t in ts]
    d.heating_config = real_cfg.__get__(d)
    mode = (d.heating_config()['rooms'].get('rB') or {}).get('mode')
    check(mode == 'night', 'two presses of "in turn" from comfort: night, two steps on (%r)' % mode)
    print('"must hold 1 s, then wait 1 s" with a cooldown of 300, finished by the clock, still acts')
    d.save_rules([{'id': 'quiet', 'device': PIR1, 'key': 'occupancy', 'op': '==', 'value': 0, 'plug': LAMP,
                   'do': 'off', 'cooldown_s': 300, 'for_s': 1, 'after_s': 1}])
    power(LAMP, True)
    report('PIR-Hunt-1', {'occupancy': True})
    report('PIR-Hunt-1', {'occupancy': False})               # quiet from now; the sensor says nothing more
    time.sleep(1.2)
    d.check_rule_for()
    check('quiet' in d.rule_waiting, 'held 1 s: the wait is armed')
    time.sleep(1.2)
    d.check_rule_waiting()
    time.sleep(0.2)
    check(d.plugs[LAMP].output == 0, 'after the wait the lamp goes off (it was refused by its own cooldown)')

    print('a text command that takes a word, aimed at who:me: "jsem home" marks the sender home')
    d.save_people([{'id': 'pHunt', 'name': 'Hunt Person', 'macs': [], 'phone': '+420700000001',
                    'sms_commands': True}])
    d.save_sms_commands([{'phrase': 'jsem', 'target': 'who:me', 'takes_value': True, 'answer': False}])
    d.presence['pHunt'] = {'home': False, 'last_seen': None, 'since': time.time() - 3600, 'device': None,
                           'on_wifi': False}
    zigmon.CONFIG['sms_reply'] = False
    d.sms_handle('+420700000001', 'jsem home')
    time.sleep(0.5)
    check((d.presence.get('pHunt') or {}).get('home') is True, '"jsem home": home (%r)' % d.presence.get('pHunt'))
    d.sms_handle('+420700000001', 'jsem away')
    time.sleep(0.5)
    check((d.presence.get('pHunt') or {}).get('home') is False, '"jsem away": out (%r)' % d.presence.get('pHunt'))
finally:
    d.store.flush(5)

print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
