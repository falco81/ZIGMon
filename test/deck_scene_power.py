#!/usr/bin/env python3
"""For ZIGMon for Stream Deck 1.3.5: a scene's power - the watts its sockets and lights draw
together, for a Scene key set to "Total power of its devices".

  * the catalogue keeps, beside a scene's state, the watts of every socket and Zigbee switch it
    switches (private, as _power): a socket's switch.apower, a Zigbee device's "power" once for
    the device (its second switch adds nothing), None for one that says nothing;
  * each deck is told only power_w - the sum over the devices IT may see, rounded to 0.1 W,
    None when none of those says - never the list, never a device it may not see;
  * the command's answer is shown the same way (the scene's state after a press).

    PYTHONPATH=. python3 test/deck_scene_power.py < /dev/null

No broker, gateway or web server is needed.
"""
import os
import sys
import types
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.argv = ['zigmon']
import zigmon                                            # noqa: E402

zigmon.load_config()
DB = '/tmp/zigmon-scene-power-check.db'
for ext in ('', '-wal', '-shm'):
    try:
        os.remove(DB + ext)
    except OSError:
        pass
zigmon.CONFIG.update({'db_file': DB, 'api_port': 19761, 'token_file': '/tmp/zigmon-scene-power-token',
                      'plugs': [], 'sensors': [], 'pin': '1234'})
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


d = zigmon.Daemon()
lamp = types.SimpleNamespace(name='Lampa', flat={'switch.apower': 4.3, 'switch.output': True}, device_id='shelly-1',
                             cfg={}, output=1)
quiet = types.SimpleNamespace(name='Zasuvka', flat={'switch.output': False}, device_id='shelly-2', cfg={}, output=0)
d.live['zb-1'] = {'payload': {'state_l1': 'ON', 'state_l2': 'OFF', 'power': 10.06}}
TARGETS = {'Lampa': [('plug', lamp)], 'Zasuvka': [('plug', quiet)], 'zb:zb-1:state_l1': [('zb', 'zb-1', 'state_l1')],
           'zb:zb-1:state_l2': [('zb', 'zb-1', 'state_l2')], 'notify': [('notify', '')]}
d._binding_targets = lambda spec: TARGETS.get(spec, [])
SC = {'id': 'tv', 'name': 'Loznice-TV', 'actions': [
    {'target': 'Lampa', 'do': 'on'}, {'target': 'Zasuvka', 'do': 'toggle'}, {'target': 'zb:zb-1:state_l1', 'do': 'on'},
    {'target': 'zb:zb-1:state_l2', 'do': 'off'}, {'target': 'notify', 'do': 'on'}, {'target': 'Lampa', 'do': 'off'}]}

print('the watts of what a scene switches')
got = d._deck_scene_power(SC)
check(got == [['Lampa', 4.3], ['Zasuvka', None], ['zb:zb-1:state_l1', 10.06], ['zb:zb-1:state_l2', None]],
      'each socket and switch once, a Zigbee device counted once: %r' % got)

print('the scene in the catalogue')
d.scenes = lambda: [SC]
items = [it for it in d._deck_house_items({}) if it['id'] == 'scene:tv']
check(len(items) == 1 and items[0]['state']['attrs'].get('_power') == got,
      'the scene keeps them privately: %r' % (items[0]['state']['attrs'] if items else None))
st = items[0]['state'] if items else {'attrs': {}}

print('what one deck is told')
every = d.deck_state_view('scene:tv', st, None)
check(every['attrs'].get('power_w') == 14.4 and '_power' not in every['attrs'], 'all of it: 14.4 W, no list: %r' % every['attrs'])
some = d.deck_state_view('scene:tv', st, {'scene:tv', 'Lampa', 'Zasuvka'})
check(some['attrs'].get('power_w') == 4.3, 'only what this deck may see: %r' % some['attrs'])
none = d.deck_state_view('scene:tv', st, {'scene:tv', 'Zasuvka'})
check(none['attrs'].get('power_w') is None and '_power' not in none['attrs'], 'none of them says: None: %r' % none['attrs'])
check('_power' in st['attrs'], 'the kept state is left as it was')
lamp.flat = {'switch.output': False}
d.live['zb-1']['payload'].pop('power')
again = [it for it in d._deck_house_items({}) if it['id'] == 'scene:tv'][0]['state']
check(d.deck_state_view('scene:tv', again, None)['attrs'].get('power_w') is None, 'nothing reports power: None')
plain = d.deck_state_view('Lampa', {'on': True, 'attrs': {'power': 3}}, None)
check(plain['attrs'] == {'power': 3}, 'any other state as before: %r' % plain)

print()
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
