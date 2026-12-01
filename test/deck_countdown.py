#!/usr/bin/env python3
"""5.63: a switch's way to off, told to the Stream Deck keys; a hand's "off" and the rules.

  * Settings' deck_countdowns (off as it comes): only when on does a key's state carry
    off_due / off_total / off_by, or off_held / off_held_wait;
  * a sensor rule's "then wait" towards off: its due as the countdown, moved on when the wait
    starts again, gone when its condition stops being true (and "held" back), nothing when its
    cooldown or its hourly cap would hold it back, a "must hold" towards off counted too;
  * ZIGMon's own "on for N" (by: timer) and the socket's own auto-off (by: device); the earliest
    of several wins; a scene the earliest among what it switches on;
  * a Stream Deck's timer called off while the switch stays on ("timer" with cancel: true), still
    under the switch capability, and a timer's minutes checked;
  * switched off by hand while the "on" rule's reason still holds: that rule does not switch it
    back on for the same reason (an edge started again: the rule switched off and on, a window or
    its people), only a fresh trigger (false, then true again) does, or another rule's own
    trigger; a hand's "on" ends the pause, so does twelve hours; the dashboard's "off" ends an
    "on for N"; an "off" rule still switches it off; the rule's status and dry run say it waits.

    python3 test/deck_countdown.py < /dev/null

Every name, number and address here is made up.
"""
import hashlib
import json
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-countdown-'))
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
    'db_file': str(W / 'z.db'), 'api_port': 20377, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'),
    'heating_enforce': 'never', 'deck_countdowns': 0})

RAN = []
d = zigmon.Daemon()
d.notify = lambda message, *a, **k: None
d.heating_apply = lambda *a, **k: None


def _run_binding(p, do, origin, pulse_ms=None, stagger=0.0):
    p.output_at = time.time()
    RAN.append((getattr(p, 'name', p), do, origin))
    if do in ('on', 'off', 'toggle'):
        power(p.name, do == 'on' or (do == 'toggle' and not p.output))


d._run_binding = _run_binding
d._run_zigbee_switch = lambda dev, key, do, origin, pulse_ms=None: RAN.append((dev, do, origin))

LIGHT, SOCKET = 'Svetlo-Test', 'Zasuvka-Test'
PIR_A, PIR_B, DOOR = '0x00158d00aa000001', '0x00158d00aa000002', '0x00158d00aa000003'
d.store.set_meta('managed', json.dumps({'plugs': [
    {'name': LIGHT, 'host': '127.0.0.1:1', 'switch_id': 0, 'kind': 'plug', 'role': 'light', 'host_state': 'enabled'},
    {'name': SOCKET, 'host': '127.0.0.1:2', 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'}],
    'sensors': []}))
d.reload_devices()


def power(name, on):
    p = d.plugs[name]
    p.flat = dict(p.flat or {}, **{'switch.output': bool(on), 'switch.apower': 9.0 if on else 0.0})
    p.output = 1 if on else 0
    p.generated = int(time.time())
    p.error = None
    d._deck_items_kept = None


power(LIGHT, False)
power(SOCKET, False)
for ident, name, exposes in ((PIR_A, 'PIR-Test-A', {'occupancy': {'access': 1, 'type': 'binary'}}),
                             (PIR_B, 'PIR-Test-B', {'occupancy': {'access': 1, 'type': 'binary'}}),
                             (DOOR, 'Dvere-Test', {'contact': {'access': 1, 'type': 'binary'}})):
    d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': exposes})
    d.names[name] = ident


def report(name, payload):
    """A sensor says something: kept as the house keeps it, then the rules, here and now."""
    d.handle_zigbee(name, json.dumps(payload).encode())
    d.fire_rules(d.names[name], name, payload)
    time.sleep(0.15)                 # the switching runs on a thread of its own
    d._deck_items_kept = None


RULE_ON = {'id': 'ron', 'device': PIR_A, 'key': 'occupancy', 'op': '==', 'value': 1, 'plug': LIGHT, 'do': 'on',
           'cooldown_s': 0}
RULE_OFF = {'id': 'roff', 'device': PIR_A, 'key': 'occupancy', 'op': '==', 'value': 0, 'plug': LIGHT, 'do': 'off',
            'cooldown_s': 0, 'after_s': 15, 'device2': PIR_B, 'key2': 'occupancy', 'op2': '==', 'value2': 0,
            'combine': 'and'}
RULE_DOOR = {'id': 'rdoor', 'device': DOOR, 'key': 'contact', 'op': '==', 'value': 0, 'plug': LIGHT, 'do': 'on',
             'cooldown_s': 0}
RULE_SOCKET = {'id': 'rsock', 'device': PIR_B, 'key': 'occupancy', 'op': '==', 'value': 1, 'plug': SOCKET, 'do': 'on',
               'cooldown_s': 0}


def rules(*rows):
    d.save_rules([dict(r) for r in rows])


INSTALL = 'c1c2c3d4e5f60718293a4b5c6d7e8f90'
XL = {'id': 'C0FFEE00XL77', 'type': 2, 'name': 'Stream Deck XL', 'cols': 8, 'rows': 4, 'approved': True}
TOKEN = 'zsd_' + 'R' * 40


def caps(**over):
    c = zigmon.Daemon.deck_default_caps()
    for k, v in over.items():
        c[k] = dict(c[k], **v)
    return c


EVERY = dict(switch={'on': True, 'all': True}, scenes={'on': True, 'all': True})
INST = {'id': INSTALL, 'name': 'DESK', 'decks': [XL], 'caps': caps(**EVERY),
        'hash': hashlib.sha256(TOKEN.encode()).hexdigest()}
d.store.set_meta('deck_installs', json.dumps([INST]))
d.store.set_meta('deck_enabled', '1')


def do(body, **over):
    d._deck_setup()
    d._deck_rates.clear()
    d._deck_items_kept = None
    got = d.deck_do(dict(INST, caps=caps(**(over or EVERY))), dict(body, deck=XL['id']))
    time.sleep(0.15)
    return got


def attrs(iid=LIGHT):
    d._deck_items_kept = None
    cat = {it['id']: it for it in d.deck_catalog(INST, True)['items']}
    return (cat.get(iid) or {}).get('state', {}).get('attrs', {})


def offs(a):
    return {k: v for k, v in a.items() if k.startswith('off_') and k != 'off_at'}


def paused(dm, rid):
    return getattr(dm, 'rule_paused_by_hand', lambda r: False)(rid)


def countdowns(on):
    zigmon.CONFIG['deck_countdowns'] = 1 if on else 0
    d._deck_items_kept = None


try:
    # ---- the countdowns --------------------------------------------------------------------------
    print('the countdowns')
    rules(RULE_ON, RULE_OFF)
    report('PIR-Test-B', {'occupancy': False})
    report('PIR-Test-A', {'occupancy': True})
    check((LIGHT, 'on', RAN[-1][2]) == RAN[-1] if RAN else False, 'the motion rule switches the light on: %r' % RAN)
    countdowns(False)
    check(offs(attrs()) == {}, 'setting off: nothing sent while somebody is there')
    countdowns(True)
    check(offs(attrs()) == {'off_held': True, 'off_held_wait': 15},
          'held while occupied, with the rule\'s wait: %r' % offs(attrs()))
    t0 = time.time()
    report('PIR-Test-A', {'occupancy': False})
    a = offs(attrs())
    check(a.get('off_by') == 'rule' and a.get('off_total') == 15 and abs(a.get('off_due', 0) - (t0 + 15)) <= 2,
          'the "then wait" counts down: %r' % a)
    countdowns(False)
    check(offs(attrs()) == {}, 'setting off: no countdown sent: %r' % offs(attrs()))
    old = d.deck_state(dict(INST), [LIGHT], None)['items'][LIGHT]['attrs']
    check(not offs(old), 'setting off: an older plugin\'s state has none either')
    countdowns(True)
    first = a.get('off_due', 0)
    time.sleep(1.2)
    report('PIR-Test-B', {'occupancy': True})        # somebody in the other room: the wait is called off
    check(offs(attrs()) == {'off_held': True, 'off_held_wait': 15}, 'condition stops: the countdown is gone, held: %r'
          % offs(attrs()))
    report('PIR-Test-B', {'occupancy': False})       # ...and starts again
    a = offs(attrs())
    check(a.get('off_due', 0) > first, 'the wait started again moves the due on: %r > %r' % (a.get('off_due'), first))
    # a rule that would be held back when its moment comes: no countdown
    d.rule_runtime['roff']['fired'] = time.time()
    rules(RULE_ON, dict(RULE_OFF, cooldown_s=600))
    d.rule_runtime['roff']['fired'] = time.time()
    check(offs(attrs()) == {}, 'blocked by its cooldown: no countdown: %r' % offs(attrs()))
    d.rule_runtime['roff']['fired'] = 0.0
    d.rule_runtime['roff']['fire_log'] = [time.time() - 60, time.time() - 30]
    rules(RULE_ON, dict(RULE_OFF, max_per_hour=2))
    check(offs(attrs()) == {}, 'blocked by max per hour: no countdown: %r' % offs(attrs()))
    d.rule_runtime['roff']['fire_log'] = []
    rules(RULE_ON, RULE_OFF)
    check(offs(attrs()).get('off_by') == 'rule', 'unblocked: the countdown again')
    # ZIGMon's own "on for N": the earliest wins
    d._fire_target(('plug', d.plugs[LIGHT]), 'for:10m', 'a test')
    time.sleep(0.15)
    a = offs(attrs())
    check(a.get('off_by') == 'rule', 'the rule\'s 15 s before the timer\'s 10 min: %r' % a)
    d.rule_waiting.pop('roff', None)
    d.rule_runtime['roff']['holds'] = None
    a = offs(attrs())
    check(a.get('off_by') == 'timer' and a.get('off_total') == 600 and abs(a.get('off_due', 0) - (time.time() + 600)) <= 2,
          'the timer\'s countdown: %r' % a)
    d._for_backs['plug:' + LIGHT]['due'] = time.time() + 5
    report('PIR-Test-A', {'occupancy': True})
    report('PIR-Test-A', {'occupancy': False})       # the rule's 15 s again, the timer's 5 s first
    check(offs(attrs()).get('off_by') == 'timer', 'the earliest wins: %r' % offs(attrs()))
    d._for_backs.clear()
    d.rule_waiting.pop('roff', None)
    report('PIR-Test-A', {'occupancy': True})
    # the socket's own auto-off, from its last status
    power(SOCKET, True)
    p = d.plugs[SOCKET]
    p.flat = dict(p.flat, **{'switch.timer_started_at': time.time() - 20, 'switch.timer_duration': 120})
    a = offs(attrs(SOCKET))
    check(a.get('off_by') == 'device' and a.get('off_total') == 120 and abs(a.get('off_due', 0) - (time.time() + 100)) <= 2,
          'the socket\'s own timer: %r' % a)
    power(SOCKET, False)
    check(offs(attrs(SOCKET)) == {}, 'off: nothing')
    # a "must hold" towards off
    rules(RULE_ON, dict(RULE_OFF, after_s=5, for_s=30, device2='', key2=''))
    report('PIR-Test-A', {'occupancy': False})
    a = offs(attrs())
    check(a.get('off_by') == 'rule' and a.get('off_total') == 35, 'must hold 30 s then wait 5 s: %r' % a)
    report('PIR-Test-A', {'occupancy': True})
    rules(RULE_ON, RULE_OFF)
    # a scene: the earliest among what it switches on
    d.store.set_meta('scenes', json.dumps([{'id': 'sc1', 'name': 'Vecer-Test', 'enabled': True,
                                            'actions': [{'target': LIGHT, 'do': 'on'}, {'target': SOCKET, 'do': 'on'}]}]))
    power(SOCKET, True)
    p = d.plugs[SOCKET]
    p.flat = dict(p.flat, **{'switch.timer_started_at': time.time(), 'switch.timer_duration': 60})
    a = offs(attrs('scene:sc1'))
    check(a.get('off_by') == 'device' and a.get('off_total') == 60, 'a scene\'s countdown: its earliest: %r' % a)
    power(SOCKET, False)
    d.store.set_meta('scenes', '[]')

    # ---- a Stream Deck's timer called off, the switch left on ---------------------------------------
    print('the timer of a key')
    code, out = do({'id': LIGHT, 'action': 'timer', 'minutes': 0})
    check(code == 400, 'a timer of 0 minutes is refused: %s' % code)
    code, out = do({'id': LIGHT, 'action': 'timer', 'minutes': 721})
    check(code == 400, 'a timer of 721 minutes is refused: %s' % code)
    code, out = do({'id': LIGHT, 'action': 'timer', 'minutes': 5}, switch={'on': False})
    check(code in (403, 404) and 'plug:' + LIGHT not in d._for_backs, 'a deck without switch may not: %s' % code)
    code, out = do({'id': LIGHT, 'action': 'timer', 'minutes': 5})
    a = offs(out['state']['attrs'])
    check(code == 200 and a.get('off_by') == 'timer' and a.get('off_total') == 300, 'the timer starts: %s %r' % (code, a))
    RAN.clear()
    code, out = do({'id': LIGHT, 'action': 'timer', 'cancel': True}, switch={'on': False})
    check(code in (403, 404) and 'plug:' + LIGHT in d._for_backs, 'a deck without switch may not call it off: %s' % code)
    code, out = do({'id': LIGHT, 'action': 'timer', 'cancel': True})
    check(code == 200 and 'plug:' + LIGHT not in d._for_backs and not RAN and d.plugs[LIGHT].output == 1
          and 'off_at' not in out['state']['attrs'] and offs(out['state']['attrs']).get('off_by') != 'timer',
          'cancel: the timer is gone, the light stays on: %s %r %r' % (code, out, RAN))
    do({'id': LIGHT, 'action': 'timer', 'minutes': 5})
    code, out = do({'id': LIGHT, 'action': 'toggle'})
    check('plug:' + LIGHT not in d._for_backs and d.plugs[LIGHT].output == 0, 'a short press (off) ends the timer')

    # ---- switched off by hand ------------------------------------------------------------------------
    print('switched off by hand')
    countdowns(False)
    rules(RULE_ON, RULE_OFF, RULE_DOOR, RULE_SOCKET)
    report('Dvere-Test', {'contact': True})
    report('PIR-Test-B', {'occupancy': False})
    report('PIR-Test-A', {'occupancy': False})
    d.rule_waiting.clear()
    report('PIR-Test-A', {'occupancy': True})
    check(d.plugs[LIGHT].output == 1, 'motion: on')
    code, out = do({'id': LIGHT, 'action': 'off'})
    check(code == 200 and d.plugs[LIGHT].output == 0, 'the key switches it off')
    for _ in range(3):
        report('PIR-Test-A', {'occupancy': True})
    check(d.plugs[LIGHT].output == 0, 'still occupied, several reports: stays off')
    # the rule's edge started again while the same reason holds (as its window opening, its people,
    # the rule switched off and on do): it is no new trigger
    d.rule_runtime['ron']['holds'] = None
    report('PIR-Test-A', {'occupancy': True})
    check(d.plugs[LIGHT].output == 0, 'its window again, still occupied: stays off')
    rules(dict(RULE_ON, enabled=False), RULE_OFF, RULE_DOOR, RULE_SOCKET)
    report('PIR-Test-A', {'occupancy': True})
    rules(RULE_ON, RULE_OFF, RULE_DOOR, RULE_SOCKET)
    report('PIR-Test-A', {'occupancy': True})
    check(d.plugs[LIGHT].output == 0, 'the rule switched off and on again, still occupied: stays off')
    st = {r['id']: r for r in d.status()['rules']}
    check(st['ron'].get('paused_by_hand') is True and st['rdoor'].get('paused_by_hand') is False,
          'the rule\'s status says it waits: %r' % {k: v.get('paused_by_hand') for k, v in st.items()})
    dry = d.what_would_happen('PIR-Test-A', 'occupancy', 1)
    check(any('switched off by hand' in r['why'] for r in dry['rules'] if r['id'] == 'ron'), 'the dry run says it: %r'
          % dry['rules'])
    report('PIR-Test-A', {'occupancy': False})
    report('PIR-Test-A', {'occupancy': True})
    check(d.plugs[LIGHT].output == 1, 'cleared, then moved again: on')
    # another sensor's own trigger
    do({'id': LIGHT, 'action': 'off'})
    report('PIR-Test-A', {'occupancy': True})
    check(d.plugs[LIGHT].output == 0, 'off by hand again: stays off')
    report('Dvere-Test', {'contact': False})
    check(d.plugs[LIGHT].output == 1, 'the door opens: on (another rule\'s trigger)')
    # a hand's on ends the pause
    do({'id': LIGHT, 'action': 'off'})
    check(paused(d, 'ron'), 'paused after the second off')
    do({'id': LIGHT, 'action': 'on'})
    check(not paused(d, 'ron'), 'on by hand: the pause is over')
    # twelve hours at most
    do({'id': LIGHT, 'action': 'off'})
    d.__dict__.setdefault('_manual_off_map', {}).setdefault('plug:' + LIGHT, {'rules': set()})['at'] = time.time() - 13 * 3600
    d.rule_runtime['ron']['holds'] = None
    report('PIR-Test-A', {'occupancy': True})
    check(d.plugs[LIGHT].output == 1, 'after twelve hours it is forgotten')
    # a socket, from the dashboard (its "off" ends an "on for N" too)
    report('PIR-Test-B', {'occupancy': True})
    check(d.plugs[SOCKET].output == 1, 'the socket on by its rule')
    d._fire_target(('plug', d.plugs[SOCKET]), 'for:10m', 'a scene')
    time.sleep(0.15)
    getattr(d, 'manual_command', lambda *a: None)(('plug', d.plugs[SOCKET]), 'off', 'the dashboard')
    d.set_plug_output = lambda p, on, origin='the dashboard': (_run_binding(p, 'on' if on else 'off', origin), (True, ''))[1]
    d.set_plug_output(d.plugs[SOCKET], False)
    check('plug:' + SOCKET not in d._for_backs, 'the dashboard\'s off ends the "on for N"')
    d.rule_runtime['rsock']['holds'] = None
    report('PIR-Test-B', {'occupancy': True})
    check(d.plugs[SOCKET].output == 0, 'a socket: stays off while the same reason holds')
    report('PIR-Test-B', {'occupancy': False})
    report('PIR-Test-B', {'occupancy': True})
    check(d.plugs[SOCKET].output == 1, 'a socket: on at the next trigger')
    # an off rule still switches it off
    report('PIR-Test-B', {'occupancy': False})
    report('PIR-Test-A', {'occupancy': False})
    check('roff' in d.rule_waiting, 'the off rule waits')
    d.rule_waiting['roff']['due'] = time.time() - 1
    d.check_rule_waiting()
    time.sleep(0.15)
    check(d.plugs[LIGHT].output == 0, 'the off rule switched it off')
    # a restart drops the pause (and the rules are primed, so a held condition is no fresh edge)
    report('PIR-Test-A', {'occupancy': True})
    do({'id': LIGHT, 'action': 'off'})
    check(paused(d, 'ron'), 'paused')
    d2 = zigmon.Daemon()
    check(not paused(d2, 'ron') and not d2.__dict__.get('_manual_off_map'), 'a restart keeps no pause')
finally:
    d.store.flush(5)

print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
