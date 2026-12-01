#!/usr/bin/env python3
"""After 5.63: a motion sensor's own hold time, and the switch-off countdown it gives.

A PIR says occupancy=1 on motion and occupancy=0 by itself a while after the last one (its
keep time). With "occupancy = 0 -> off" and no "then wait", that hold is the only thing deciding
when the light goes off:

  * the hold: from the device (keep_time "60", occupancy_timeout...), else learned - the time from
    the last occupancy=1 report to the occupancy=0 after it, the median of the shortest group of
    at least three that agree among the last ten (long stays and a lone short one left out), kept
    across a restart; the broker's retained copy is no motion;
  * the countdown: off_by "sensor", off_est, off_due = last motion + hold + the rule's wait (and
    "must hold"), off_total = hold + wait, off_held_wait = wait; for wait 0 and wait 15; two PIRs
    in AND: the later of the two; new motion moves it on; held back (cooldown) -> nothing; hold
    unknown or the estimate run out -> off_held (wait 0 too); a "then wait" the sensor's clearing
    started counts from its last motion (the frame goes on draining); Settings off -> nothing;
  * never a countdown of no length or already over (the key held "0:00" with a full frame):
    the user's own rules, PIR still 1 / just cleared / switched on by hand.

    python3 test/deck_pir_hold.py < /dev/null

Every name, number and address here is made up.
"""
import json
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pirhold-'))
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

if not hasattr(zigmon.Daemon, 'pir_hold'):
    # the code before this (5.63.0): every check still runs and says what it does not do
    for _n in ('pir_hold', 'pir_hold_words', 'pir_holds_keep', '_pir_heard'):
        setattr(zigmon.Daemon, _n, lambda self, *a, **k: None)
    zigmon.Daemon._pir_map = lambda self: self.__dict__.setdefault('_pir', {})
    zigmon.Daemon.pir_estimate = staticmethod(lambda s: (None, False))
    zigmon.Daemon._pir_seconds = staticmethod(lambda v: None)

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': 20378, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
    'heating_enforce': 'never', 'deck_countdowns': 1})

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
    d._deck_items_kept = None


def _run_binding(p, do, origin, pulse_ms=None, stagger=0.0):
    p.output_at = time.time()
    RAN.append((getattr(p, 'name', p), do, origin))
    if do in ('on', 'off', 'toggle'):
        power(p.name, do == 'on' or (do == 'toggle' and not p.output))


d._run_binding = _run_binding
d._run_zigbee_switch = lambda dev, key, do, origin, pulse_ms=None: RAN.append((dev, do, origin))

KITCHEN, HALL = 'Light-Kuchyne-Test', 'Light-Chodba-Test'
PIR_K, PIR_H1, PIR_H2 = '0x00158d00bb000001', '0x00158d00bb000002', '0x00158d00bb000003'
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': KITCHEN, 'host': '127.0.0.1:1', 'switch_id': 0, 'kind': 'plug', 'role': 'light', 'host_state': 'enabled'},
    {'name': HALL, 'host': '127.0.0.1:2', 'switch_id': 0, 'kind': 'plug', 'role': 'light', 'host_state': 'enabled'}],
    'sensors': []}))
d.reload_devices()
power(KITCHEN, False)
power(HALL, False)
PIR_EXPOSES = {'occupancy': {'access': 1, 'type': 'binary'}, 'illuminance': {'access': 1, 'type': 'numeric'}}
for ident, name in ((PIR_K, 'PIR-Kuchyne-Test'), (PIR_H1, 'PIR-Chodba-Test-1'), (PIR_H2, 'PIR-Chodba-Test-2')):
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': PIR_EXPOSES})
    d.names[name] = ident


def report(name, payload):
    d.handle_zigbee(name, json.dumps(payload).encode())
    d.fire_rules(d.names[name], name, payload)
    time.sleep(0.15)
    d._deck_items_kept = None


# the user's own kitchen: on with motion in the dark, off when the PIR clears (no "then wait")
K_ON = {'id': 'kon', 'device': PIR_K, 'key': 'occupancy', 'op': '==', 'value': 1, 'plug': KITCHEN, 'do': 'on',
        'cooldown_s': 0, 'device2': PIR_K, 'key2': 'illuminance', 'op2': '<', 'value2': 10, 'combine': 'and'}
K_OFF = {'id': 'koff', 'device': PIR_K, 'key': 'occupancy', 'op': '==', 'value': 0, 'plug': KITCHEN, 'do': 'off',
         'cooldown_s': 0}
# the hall: two PIRs, off 15 s after both are clear
H_ON = {'id': 'hon', 'device': PIR_H1, 'key': 'occupancy', 'op': '==', 'value': 1, 'plug': HALL, 'do': 'on',
        'cooldown_s': 0}
H_OFF = {'id': 'hoff', 'device': PIR_H1, 'key': 'occupancy', 'op': '==', 'value': 0, 'plug': HALL, 'do': 'off',
         'cooldown_s': 0, 'after_s': 15, 'device2': PIR_H2, 'key2': 'occupancy', 'op2': '==', 'value2': 0,
         'combine': 'and'}


def rules(*rows):
    d.save_rules([dict(r) for r in rows])


INST = {'id': 'd1d2d3d4e5f60718293a4b5c6d7e8f90', 'name': 'DESK', 'decks': [], 'hash': 'x'}


def attrs(iid=KITCHEN):
    d._deck_items_kept = None
    cat = {it['id']: it for it in d.deck_items(fresh=True)}
    return (cat.get(iid) or {}).get('state', {}).get('attrs', {})


def offs(a):
    return {k: v for k, v in a.items() if k.startswith('off_') and k != 'off_at'}


def sane(a, what):
    """Never a countdown of no length or one already over."""
    if 'off_due' in a:
        check(a.get('off_total', 0) >= 1 and a['off_due'] > time.time(), '%s: a countdown with time to go: %r'
              % (what, a))


def learn(dev, samples):
    """Occupancy 1 then 0, `s` seconds apart, as the sensor would (made-up times, no sleeping)."""
    t = time.time() - 100000
    for s in samples:
        d._pir_heard(dev, {'occupancy': True}, {'occupancy': False}, t)
        d._pir_heard(dev, {'occupancy': False}, {'occupancy': True}, t + s)
        t += s + 50


try:
    print('the user\'s rules, as 5.63.0 had them (hold not known)')
    rules(K_ON, K_OFF)
    report('PIR-Kuchyne-Test', {'occupancy': False, 'illuminance': 3})
    report('PIR-Kuchyne-Test', {'occupancy': True, 'illuminance': 3})
    check(d.plugs[KITCHEN].output == 1, 'motion in the dark: the kitchen light on')
    a = offs(attrs())
    sane(a, 'PIR still 1')
    check(a == {'off_held': True, 'off_held_wait': 0}, 'PIR still 1, hold unknown: held (wait 0): %r' % a)
    report('PIR-Kuchyne-Test', {'occupancy': False, 'illuminance': 3})
    check(d.plugs[KITCHEN].output == 0, 'the PIR clears: off at once')
    check(offs(attrs()) == {}, 'off: nothing on the key')
    power(KITCHEN, True)                                 # on by hand, nobody there
    a = offs(attrs())
    sane(a, 'on by hand')
    check(a == {}, 'on by hand, the PIR clear (its rule true and done): nothing: %r' % a)
    report('PIR-Kuchyne-Test', {'occupancy': True, 'illuminance': 3})
    a = offs(attrs())
    sane(a, 'on by hand, motion')
    check(a == {'off_held': True, 'off_held_wait': 0}, 'on by hand, then motion: held: %r' % a)

    print('the hold, from the device')
    d.live[PIR_K]['payload']['keep_time'] = '60'
    check(d.pir_hold(PIR_K) == (60.0, 'device'), 'keep_time "60": %r' % (d.pir_hold(PIR_K),))
    check(d.pir_hold_words(PIR_K) == 'clears after 60 s, from the sensor', 'the page: %r' % d.pir_hold_words(PIR_K))
    d.live[PIR_K]['payload']['keep_time'] = '0'
    check(d.pir_hold(PIR_K) == (None, None), 'keep_time "0": not known')
    d.live[PIR_K]['payload']['keep_time'] = '60'
    for raw, want in ((120, 120.0), ('30s', 30.0), ('2min', 120.0), ('x', None), (True, None), (0, None)):
        check(zigmon.Daemon._pir_seconds(raw) == want, 'a hold said as %r: %r' % (raw, want))
    t0 = time.time()
    report('PIR-Kuchyne-Test', {'occupancy': True, 'illuminance': 3, 'keep_time': '60'})
    a = offs(attrs())
    sane(a, 'keep_time 60')
    check(a.get('off_by') == 'sensor' and a.get('off_est') is True and a.get('off_total') == 60
          and abs(a.get('off_due', 0) - (t0 + 60)) <= 2 and a.get('off_held_wait') == 0,
          'wait 0: last motion + 60 s, an estimate: %r' % a)
    zigmon.CONFIG['deck_countdowns'] = 0
    check(offs(attrs()) == {}, 'Settings off: nothing')
    zigmon.CONFIG['deck_countdowns'] = 1
    first = a.get('off_due', 0)
    time.sleep(1.1)
    report('PIR-Kuchyne-Test', {'occupancy': True, 'illuminance': 3})
    a = offs(attrs())
    check(a.get('off_due', 0) > first and a.get('off_total') == 60, 'new motion: the countdown starts again: %r > %r'
          % (a.get('off_due'), first))
    d._pir_map().setdefault(PIR_K, {})['on'] = time.time() - 61                 # the estimate has run out: the PIR is late
    a = offs(attrs())
    check(a == {'off_held': True, 'off_held_wait': 0}, 'the estimate run out: held again: %r' % a)
    d._pir_map().setdefault(PIR_K, {})['on'] = time.time()
    rules(K_ON, dict(K_OFF, cooldown_s=600))
    d.rule_runtime.setdefault('koff', {'holds': False, 'fired': 0.0})['fired'] = time.time()
    check(offs(attrs()) == {}, 'held back by its cooldown then: nothing: %r' % offs(attrs()))
    d.rule_runtime['koff']['fired'] = 0.0
    rules(K_ON, dict(K_OFF, from_='', to=''))
    rules(K_ON, K_OFF)
    del d.live[PIR_K]['payload']['keep_time']

    print('the hold, learned')
    check(zigmon.Daemon.pir_estimate([60.2, 59.8, 61.0]) == (60.2, True), 'three alike: their median')
    check(zigmon.Daemon.pir_estimate([4.0, 60.0, 61.0, 59.0, 300.0, 600.0, 62.0])[0] == 60.5,
          'a lone short one and two long stays left out: %r' % (zigmon.Daemon.pir_estimate([4.0, 60.0, 61.0, 59.0, 300.0, 600.0, 62.0]),))
    check(zigmon.Daemon.pir_estimate([60.0, 300.0])[1] is False, 'two that do not agree: not sure')
    check(zigmon.Daemon.pir_estimate([]) == (None, False), 'none: nothing')
    learn(PIR_K, [1.0, 30.0])                                     # under 5 s is no hold
    check(d._pir_map().get(PIR_K, {}).get('samples') == [30.0] and d.pir_hold(PIR_K) == (None, None),
          'one sample: not known yet: %r' % d._pir_map().get(PIR_K))
    check(d.pir_hold_words(PIR_K) == 'learning when it clears (1 of 3)', 'the page: %r' % d.pir_hold_words(PIR_K))
    learn(PIR_K, [31.0, 29.5, 400.0] + [30.5] * 19)
    check(len(d._pir_map().get(PIR_K, {}).get('samples') or []) == 20, 'the last twenty kept')
    check(d.pir_hold(PIR_K) == (30.5, 'learned'), 'learned: %r' % (d.pir_hold(PIR_K),))
    check(d.pir_hold_words(PIR_K) == 'clears after ~30 s, learned', 'the page: %r' % d.pir_hold_words(PIR_K))
    st = {r['id']: r for r in d.status()['rules']}
    check(st['koff'].get('sensor_clears') == 'clears after ~30 s, learned' and st['kon'].get('sensor_clears'),
          'the rule\'s status says it: %r' % st['koff'].get('sensor_clears'))
    t0 = time.time()
    report('PIR-Kuchyne-Test', {'occupancy': True, 'illuminance': 3})
    a = offs(attrs())
    check(a.get('off_by') == 'sensor' and a.get('off_total') == 31 and abs(a.get('off_due', 0) - (t0 + 30.5)) <= 2,
          'learned 30.5 s, wait 0: %r' % a)
    # kept across a restart
    d.pir_holds_keep()
    d.store.flush(5)
    d2 = zigmon.Daemon()
    d2.pir_holds_keep()
    check(d2.pir_hold(PIR_K) == (30.5, 'learned'), 'read back after a restart: %r' % (d2.pir_hold(PIR_K),))
    # the broker's retained copy is no motion
    d._retained_msg = True
    try:
        before = d._pir_map().get(PIR_K, {}).get('on')
        d.handle_zigbee('PIR-Kuchyne-Test', json.dumps({'occupancy': True}).encode())
        check(d._pir_map().get(PIR_K, {}).get('on') == before, 'a retained occupancy=1: not a motion')
    finally:
        d._retained_msg = False

    print('the hall: two PIRs, then wait 15 s')
    rules(K_ON, K_OFF, H_ON, H_OFF)
    learn(PIR_H1, [60.0] * 3)
    learn(PIR_H2, [40.0] * 3)
    report('PIR-Chodba-Test-2', {'occupancy': True})
    report('PIR-Chodba-Test-1', {'occupancy': True})
    check(d.plugs[HALL].output == 1, 'the hall light on')
    now = time.time()
    d._pir_map().setdefault(PIR_H1, {})['on'] = now - 30             # clears in 30 s
    d._pir_map().setdefault(PIR_H2, {})['on'] = now - 5              # clears in 35 s: the later
    a = offs(attrs(HALL))
    sane(a, 'two PIRs')
    check(a.get('off_by') == 'sensor' and abs(a.get('off_due', 0) - (now + 35 + 15)) <= 2 and a.get('off_total') == 55
          and a.get('off_held_wait') == 15, 'AND: the later clear + 15 s, total its hold + 15: %r' % a)
    d._pir_map().setdefault(PIR_H2, {})['on'] = now - 39             # now the first is the later
    a = offs(attrs(HALL))
    check(abs(a.get('off_due', 0) - (now + 30 + 15)) <= 2 and a.get('off_total') == 75, 'the other one later: %r' % a)
    report('PIR-Chodba-Test-2', {'occupancy': False})
    a = offs(attrs(HALL))
    check(a.get('off_by') == 'sensor' and abs(a.get('off_due', 0) - (now + 30 + 15)) <= 2,
          'one clear already: the other\'s clear + 15: %r' % a)
    t_motion = time.time() - 60
    d._pir_map().setdefault(PIR_H1, {})['on'] = t_motion
    report('PIR-Chodba-Test-1', {'occupancy': False})  # cleared by itself after its 60 s: the wait starts
    a = offs(attrs(HALL))
    check(a.get('off_by') == 'rule' and 'off_est' not in a and abs(a.get('off_due', 0) - (time.time() + 15)) <= 2
          and abs(a.get('off_total', 0) - 75) <= 2, 'the wait, counted from the last motion (the frame drains on): %r' % a)
    report('PIR-Chodba-Test-1', {'occupancy': True})
    d._pir_map().setdefault(PIR_H1, {}).pop('on', None)               # last motion not known (as after a restart)
    a = offs(attrs(HALL))
    check(a == {'off_held': True, 'off_held_wait': 15}, 'last motion not known: held: %r' % a)

    print('somebody keeps moving (the user\'s kitchen, the hold 60 s from the sensor)')
    rules(K_ON, K_OFF)
    power(KITCHEN, True)
    pay = d.live[PIR_K]['payload']
    pay.update(occupancy=True, keep_time='60', illuminance=3)
    d._pir_map()[PIR_K] = {'samples': []}
    key = 'plug:' + KITCHEN
    T0 = time.time()

    def fc(at):
        return d.switch_off_forecast(now=at).get(key)
    d._pir_heard(PIR_K, {'occupancy': True, 'illuminance': 3, 'linkquality': 90},
                 {'occupancy': False, 'illuminance': 3, 'linkquality': 80}, T0)
    wrong = []
    for i in range(1, 16):                       # five minutes, the sensor saying occupancy every 20 s
        t = T0 + 20 * i
        d._pir_heard(PIR_K, {'occupancy': True, 'illuminance': 3, 'linkquality': 100 + i},
                     {'occupancy': True, 'illuminance': 3, 'linkquality': 99 + i}, t)
        for probe in (t + 1, t + 19.5):
            f = fc(probe)
            if not f or f.get('by') != 'sensor' or abs(f['at'] - (t + 60)) > 0.01 or f['at'] <= probe + 0.5:
                wrong.append((i, probe - T0, f))
    check(not wrong, 'moving for 5 min, said every 20 s: the countdown starts again each time, never at 0: %r' % wrong[:3])
    d._pir_map()[PIR_K]['on'] = T0                # a sensor that said occupancy once, at T0
    f = fc(T0 + 30)
    check(f and f.get('by') == 'sensor' and abs(f['at'] - (T0 + 60)) < 0.01 and f.get('wait') == 0,
          'said once: counting down from it: %r' % f)
    late = [fc(T0 + x) for x in (59.7, 61, 120, 300)]
    check(all(x == {'held': True, 'wait': 0} for x in late), 'said once, run out, still occupied: held, never 0:00: %r'
          % late)
    d._pir_map()[PIR_K]['on'] = time.time() - 70
    a = offs(attrs())
    check(a == {'off_held': True, 'off_held_wait': 0}, 'and the key says held: %r' % a)
    # Zigbee2MQTT publishing the whole state again for an illuminance (or battery) change: no motion
    d._pir_map()[PIR_K]['on'] = T0
    d._pir_heard(PIR_K, {'occupancy': True, 'illuminance': 7, 'linkquality': 50},
                 {'occupancy': True, 'illuminance': 3, 'linkquality': 60}, T0 + 10)
    check(d._pir_map()[PIR_K]['on'] == T0, 'occupancy 1 again with a new illuminance: no motion')
    d._pir_heard(PIR_K, {'occupancy': True, 'battery': 80}, {'occupancy': True, 'battery': 81}, T0 + 11)
    check(d._pir_map()[PIR_K]['on'] == T0, '...with a new battery: no motion')
    d._pir_heard(PIR_K, {'occupancy': True, 'illuminance': 7, 'linkquality': 40},
                 {'occupancy': True, 'illuminance': 7, 'linkquality': 50}, T0 + 12)
    check(d._pir_map()[PIR_K]['on'] == T0 + 12, 'occupancy said again, nothing else changed: motion')
    report('PIR-Kuchyne-Test', {'occupancy': True, 'illuminance': 9})       # through the house's own path
    check(d._pir_map()[PIR_K]['on'] == T0 + 12, 'a real report with a new illuminance: no motion')
    report('PIR-Kuchyne-Test', {'occupancy': True, 'illuminance': 9})
    check(abs(d._pir_map()[PIR_K]['on'] - time.time()) < 1, 'the same report again: motion')
    a = offs(attrs())
    check(a.get('off_by') == 'sensor' and a.get('off_total') == 60, 'and the key counts down again: %r' % a)

    print('learning from mixed visits')
    import random
    rnd = random.Random(7)
    short = [60 + rnd.uniform(0, 1.5) for _ in range(6)]
    long_ = [60 + rnd.uniform(20, 600) for _ in range(14)]     # stays the sensor renewed without a word
    mixed = short + long_
    rnd.shuffle(mixed)
    d._pir_map()['0xmixed'] = {'samples': []}
    learn('0xmixed', mixed + [2.0])                               # and a lone glitch, under 5 s
    got = d._pir_map()['0xmixed']
    check(got.get('sure') and abs(got['hold'] - 60.7) < 1.5, 'short and long visits: about the true 60 s: %r'
          % got.get('hold'))
    check(zigmon.Daemon.pir_estimate([14.0] + [60.0, 60.5, 61.0] + [200.0] * 5) == (60.5, True),
          'a lone short sample does not pull it down')

    print('(5.65) a sensor that stays on silently while somebody moves: no guessed countdown, a fresh frame after')
    check(d.pir_renews_silently('0xmixed', got['hold']), 'many long stays: it renews silently')
    check('stays on silently while somebody moves' in d.pir_hold_words('0xmixed'), 'the page says so: %r' % d.pir_hold_words('0xmixed'))
    check(not d.pir_renews_silently(PIR_H1, 60.0), 'stays as long as its hold: it does not')
    check(not d.pir_renews_silently('0xnone', 60.0) and not d.pir_renews_silently('0xmixed', None), 'nothing known: no')
    rules(K_ON, K_OFF, H_ON, H_OFF)
    learn(PIR_H1, [60.0] * 3 + [200.0, 400.0, 900.0])               # the hall's first sensor: a TS0601
    check(d.pir_renews_silently(PIR_H1, d.pir_hold(PIR_H1)[0]), 'the hall PIR renews silently: %r' % d._pir_map()[PIR_H1])
    report('PIR-Chodba-Test-2', {'occupancy': False})
    report('PIR-Chodba-Test-1', {'occupancy': True})
    power(HALL, True)
    d._pir_map().setdefault(PIR_H1, {})['on'] = time.time() - 5
    a = offs(attrs(HALL))
    check(a == {'off_held': True, 'off_held_wait': 15}, 'somebody moving under it: held, no countdown guessed: %r' % a)
    d._pir_map()[PIR_H1]['on'] = time.time() - 300                  # five minutes: a long stay, then it clears
    report('PIR-Chodba-Test-1', {'occupancy': False})
    a = offs(attrs(HALL))
    check(a.get('off_by') == 'rule' and abs(a.get('off_due', 0) - (time.time() + 15)) <= 2 and a.get('off_total') == 15,
          'after a long stay the 15 s start with a full frame (not from five minutes ago): %r' % a)
    d._pir_map()[PIR_H1] = {'samples': [60.0] * 3}                   # a sensor that says every motion
    report('PIR-Chodba-Test-1', {'occupancy': True})
    d._pir_map()[PIR_H1]['on'] = time.time() - 60
    report('PIR-Chodba-Test-1', {'occupancy': False})
    a = offs(attrs(HALL))
    check(a.get('off_by') == 'rule' and abs(a.get('off_total', 0) - 75) <= 2, 'on time: the frame drains on, as before: %r' % a)
finally:
    d.store.flush(5)

print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
