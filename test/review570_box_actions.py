#!/usr/bin/env python3
"""(5.70) The sockets of a multi-socket box together: every one of them, or the ones picked by name - in
every editor, and in one request where the box takes it (Shelly firmware 2.2+, Switch.SetMany).

Against the daemon and fake Shelly strips (test/mockplug.py): one on firmware 2.2.1 that knows
Switch.SetMany, one on 1.7.1 that does not, one plug of its own.

  * the words: box:on, box:off, box:toggle, box:<what>:<relays> (sorted, each once); nothing else passes;
  * every socket of the new strip on: ONE Switch.SetMany with all four relays, each socket said as on;
  * the picked ones off (box:off:1.3): one request with [1, 3], the other two left alone;
  * toggled together as a scene toggles: anything on means all off, else all on;
  * the old strip: its "no such method" is the cue - one Switch.Set per socket, in relay order, and it is
    not asked for Switch.SetMany again (six hours);
  * a socket that refuses (overpower): said as missed, the others switched;
  * a socket taken over by hand is left alone when the rule or scene minds that; one monitor only is never
    one of them; plug_set_many off: one by one even on the new strip;
  * a scene with box actions beside plain ones on the same box (the road that took "for:" as off once);
  * a box action on something that is not a socket of a box does nothing (and says so);
  * the dashboard's plug knows its strip: the sockets by name, whether they go in one request;
  * (the page, since 5.70.1 a strip of its own with a drop-down: test/review5701_strip.py)

    python3 test/review570_box_actions.py < /dev/null

Ports 20700-20705. Every name and address here is made up.
"""
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-box-'))
API_PORT, PHP_PORT, NEW_PORT, OLD_PORT, ONE_PORT, FAIL_PORT = 20700, 20701, 20702, 20703, 20704, 20705
PROCS = []
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


def until(fn, secs=8.0, step=0.05):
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


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

print('the words')
va = zigmon.valid_action
check(va('box:on') == 'box:on' and va('BOX:Off') == 'box:off' and va('box:toggle') == 'box:toggle', 'every socket')
check(va('box:on:3.1.1') == 'box:on:1.3' and va('box:toggle:0') == 'box:toggle:0', 'the picked ones, sorted, once each')
check(all(va(x) is None for x in ('box:on:', 'box:on:8', 'box:dance', 'box:on:1,2', 'box:', 'box:on:1..2')),
      'nothing else passes')
check(zigmon.action_words('box:off') == 'every socket of its box off'
      and zigmon.action_words('box:on:1.3') == 'sockets #1, #3 of its box on', 'said in words')
check(zigmon.Daemon._rule_turns_off('box:off') and zigmon.Daemon._rule_turns_off('box:off:2')
      and not zigmon.Daemon._rule_turns_off('box:on'), 'a rule switching a box off turns things off')

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 1, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0,
    'plug_command_gap': 0.0, 'plug_min_request_gap': 0.0, 'plug_timeout': 3.0})


def box(port, ver, setmany, fails=''):
    env = dict(os.environ, MOCKPLUG_VER=ver, MOCKPLUG_SETMANY='1' if setmany else '0', MOCKPLUG_FAIL_RELAYS=fails)
    PROCS.append(subprocess.Popen([sys.executable, str(HERE / 'test' / 'mockplug.py'), str(port), '', '4'],
                                  env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))


box(NEW_PORT, '2.2.1', True)
box(OLD_PORT, '1.7.1', False)
box(FAIL_PORT, '2.2.1', True, '2')
PROCS.append(subprocess.Popen([sys.executable, str(HERE / 'test' / 'mockplug.py'), str(ONE_PORT), '', '1'],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
for port in (NEW_PORT, OLD_PORT, FAIL_PORT, ONE_PORT):
    until(lambda: socket.create_connection(('127.0.0.1', port), 0.2).close() or True)

NAMES = {NEW_PORT: ['PlugX4-TVLoznice-AppleTV', 'PlugX4-TVLoznice-PS5', 'PlugX4-TVLoznice-Switch',
                    'PlugX4-TVLoznice-SamsungTV'],
         OLD_PORT: ['Strip-Old-1', 'Strip-Old-2', 'Strip-Old-3', 'Strip-Old-4'],
         FAIL_PORT: ['Strip-Hot-A', 'Strip-Hot-B', 'Strip-Hot-C', 'Strip-Hot-D']}
PLUGS = []
for port, names in NAMES.items():
    for ch, name in enumerate(names):
        PLUGS.append({'name': name, 'host': '127.0.0.1:%d' % port, 'switch_id': ch, 'kind': 'plug',
                      'role': 'light' if name.endswith('SamsungTV') else 'plug', 'host_state': 'enabled',
                      'mqtt_name': 'box-%d' % port, 'enabled': True, 'monitor_only': name == 'Strip-Hot-D'})
PLUGS.append({'name': 'Plug-Alone', 'host': '127.0.0.1:%d' % ONE_PORT, 'switch_id': 0, 'kind': 'plug',
              'role': 'plug', 'host_state': 'enabled', 'mqtt_name': 'alone', 'enabled': True})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.store.set_meta('managed', json.dumps({'plugs': PLUGS, 'sensors': []}))
d.reload_devices()
P = d.plug_by_name


def calls(port):
    with urllib.request.urlopen('http://127.0.0.1:%d/calls' % port, timeout=5) as r:
        return [c for c in json.loads(r.read()) if c[0] in ('Switch.Set', 'Switch.SetMany', 'Switch.Toggle')]


def outputs(port):
    return [P(n).output for n in NAMES[port]]


def fresh():
    for p in list(d.plugs.values()):
        d.poll_plug(p, force=True)


fresh()
try:
    print('every socket of the new strip on: one request')
    seen = len(calls(NEW_PORT))
    ok, msg = d.box_command(P('PlugX4-TVLoznice-PS5'), 'box:on', 'test')
    got = calls(NEW_PORT)[seen:]
    check(ok and got == [['Switch.SetMany', {'ids': [0, 1, 2, 3], 'on': True}]], 'one Switch.SetMany: %r %r' % (got, msg))
    check(outputs(NEW_PORT) == [1, 1, 1, 1], 'each said as on: %r' % outputs(NEW_PORT))

    print('the picked ones off')
    seen = len(calls(NEW_PORT))
    d._fire_target(('plug', P('PlugX4-TVLoznice-AppleTV')), 'box:off:1.3', 'test')
    until(lambda: len(calls(NEW_PORT)) > seen)
    time.sleep(0.3)
    got = calls(NEW_PORT)[seen:]
    check(got == [['Switch.SetMany', {'ids': [1, 3], 'on': False}]], 'one request, [1, 3]: %r' % got)
    check(outputs(NEW_PORT) == [1, 0, 1, 0], 'the other two left alone: %r' % outputs(NEW_PORT))

    print('toggled together: anything on means all off, else all on')
    seen = len(calls(NEW_PORT))
    d.box_command(P('PlugX4-TVLoznice-AppleTV'), 'box:toggle', 'test')
    check(outputs(NEW_PORT) == [0, 0, 0, 0], 'two on: all off - %r' % outputs(NEW_PORT))
    d.box_command(P('PlugX4-TVLoznice-AppleTV'), 'box:toggle:0.2', 'test')
    check(outputs(NEW_PORT) == [1, 0, 1, 0], 'none on: the picked on - %r' % outputs(NEW_PORT))
    check(all(c[0] == 'Switch.SetMany' for c in calls(NEW_PORT)[seen:]), 'never one by one')

    print('the old strip: one by one, in relay order, and not asked again')
    seen = len(calls(OLD_PORT))
    ok, msg = d.box_command(P('Strip-Old-3'), 'box:on', 'test')
    got = calls(OLD_PORT)[seen:]
    got = [c for c in got if c[0] == 'Switch.Set']
    check(ok and len(got) == 4 and [c[1]['id'] for c in got] == [0, 1, 2, 3],
          'four Switch.Set, 0..3: %r' % got)
    with urllib.request.urlopen('http://127.0.0.1:%d/calls' % OLD_PORT, timeout=5) as r:
        tried = [c for c in json.loads(r.read()) if c[0] == 'Switch.SetMany']
    check(len(tried) == 1, 'it was asked once: %r' % tried)
    check(outputs(OLD_PORT) == [1, 1, 1, 1], 'all on: %r' % outputs(OLD_PORT))
    d.box_command(P('Strip-Old-3'), 'box:off', 'test')
    with urllib.request.urlopen('http://127.0.0.1:%d/calls' % OLD_PORT, timeout=5) as r:
        tried = [c for c in json.loads(r.read()) if c[0] == 'Switch.SetMany']
    check(len(tried) == 1 and outputs(OLD_PORT) == [0, 0, 0, 0], 'and not asked again: %d' % len(tried))
    check(any('cannot switch several sockets in one request' in x for x in LOG), 'said once in the log')

    print('a socket that refuses; one monitor only is never one of them')
    events_before = len(d.store.events(limit=500))
    seen = len(calls(FAIL_PORT))
    ok, msg = d.box_command(P('Strip-Hot-A'), 'box:on', 'test')
    got = calls(FAIL_PORT)[seen:]
    check(got == [['Switch.SetMany', {'ids': [0, 1, 2], 'on': True}]], 'D (monitor only) is not in it: %r' % got)
    check(not ok and outputs(FAIL_PORT)[:3] == [1, 1, 0], 'C refused, A and B on: %r %r' % (outputs(FAIL_PORT), msg))
    evs = d.store.events(limit=500)[:len(d.store.events(limit=500)) - events_before]
    check(any('Overpower' in (e.get('detail') or '') for e in evs), 'its refusal is an event')

    print('taken over by hand, and minded')
    d.box_command(P('PlugX4-TVLoznice-AppleTV'), 'box:off', 'test')
    d.hold_target('PlugX4-TVLoznice-PS5', 'a test button')
    seen = len(calls(NEW_PORT))
    d._fire_target(('plug', P('PlugX4-TVLoznice-AppleTV')), 'box:on', 'rule "t"', honour_hold=True)
    until(lambda: len(calls(NEW_PORT)) > seen)
    time.sleep(0.3)
    got = calls(NEW_PORT)[seen:]
    check(got == [['Switch.SetMany', {'ids': [0, 2, 3], 'on': True}]], 'the held one left out: %r' % got)
    d.release_target('PlugX4-TVLoznice-PS5')

    print('by hand: the sockets it switched are taken over as they now stand')
    d._settle_member(('plug', P('PlugX4-TVLoznice-AppleTV')), 'box:on:0.1', 'a test button')
    check(bool(d.target_held('PlugX4-TVLoznice-AppleTV')) and not d.target_held('PlugX4-TVLoznice-PS5')
          and not d.target_held('PlugX4-TVLoznice-Switch'), 'on: held; off: given back; not picked: untouched')
    d.release_target('PlugX4-TVLoznice-AppleTV')

    print('plug_set_many off: one by one even here')
    zigmon.CONFIG['plug_set_many'] = 0
    seen = len(calls(NEW_PORT))
    d.box_command(P('PlugX4-TVLoznice-AppleTV'), 'box:off', 'test')
    got = calls(NEW_PORT)[seen:]
    check([c[0] for c in got] == ['Switch.Set'] * 4, 'four Switch.Set: %r' % got)
    zigmon.CONFIG['plug_set_many'] = 1

    print('a scene: box actions beside plain ones on the same box')
    d.save_scenes([{'id': 'sc1', 'name': 'TV-All-ON', 'enabled': True, 'actions': [
        {'target': 'PlugX4-TVLoznice-AppleTV', 'do': 'box:on:1.2.3'},
        {'target': 'PlugX4-TVLoznice-AppleTV', 'do': 'on'}]}])
    sc = d.scenes()[0]
    check([a['do'] for a in sc['actions']] == ['box:on:1.2.3', 'on'], 'saved as given: %r' % sc['actions'])
    seen = len(calls(NEW_PORT))
    d.run_scene(sc['id'], 'test')
    until(lambda: len(calls(NEW_PORT)) >= seen + 2)
    time.sleep(0.5)
    got = calls(NEW_PORT)[seen:]
    check(['Switch.SetMany', {'ids': [1, 2, 3], 'on': True}] in got and ['Switch.Set', {'id': 0, 'on': True}] in got
          and len(got) == 2, 'one SetMany and one Set, nothing switched off: %r' % got)
    check(until(lambda: outputs(NEW_PORT) == [1, 1, 1, 1], 3), 'all four on: %r' % outputs(NEW_PORT))
    try:
        d.save_scenes([{'id': 'sc2', 'name': 'Bad', 'actions': [{'target': 'PlugX4-TVLoznice-AppleTV', 'do': 'box:on:9'}]}])
        check(False, 'a relay that cannot be is refused')
    except ValueError:
        check(True, 'a relay that cannot be is refused')

    print('on something that is not a socket of a box')
    LOG.clear()
    d._fire_target(('zb', 'zigbee:Lamp', 'state'), 'box:on', 'test')
    check(any('is for a socket of a Shelly box' in x for x in LOG), 'nothing done, and said: %r' % LOG[-1:])
    seen = len(calls(ONE_PORT))
    ok, msg = d.box_command(P('Plug-Alone'), 'box:on', 'test')
    check(ok and [c[0] for c in calls(ONE_PORT)[seen:]] == ['Switch.Set'], 'a plug of its own: just itself')

    print('the dashboard knows the strips')
    snap = \
        {p.name: d.plug_snapshot(p) for p in d.plugs.values()}
    b = snap['PlugX4-TVLoznice-PS5'].get('box') or {}
    check([s['name'] for s in b.get('sockets', [])] == NAMES[NEW_PORT] and [s['relay'] for s in b['sockets']] == [0, 1, 2, 3]
          and b['sockets'][3]['role'] == 'light', 'its four sockets, by name and relay: %r' % b)
    check(b.get('one_call') is True and (snap['Strip-Old-1'].get('box') or {}).get('one_call') is False,
          'one request on 2.2, one by one on 1.7: %r / %r' % (b.get('one_call'), snap['Strip-Old-1'].get('box')))
    check(snap['Plug-Alone'].get('box') is None, 'a plug of its own has no strip')
    check([s['name'] for s in snap['Strip-Hot-A']['box']['sockets']] == NAMES[FAIL_PORT][:3], 'monitor only is not offered')

    # the page: the strip as a thing of its own and its drop-down are test/review5701_strip.py (5.70.1)
finally:
    for pr in PROCS:
        pr.terminate()

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
