#!/usr/bin/env python3
"""For ZIGMon for Stream Deck 1.3.6: the dial over a room's or a scene's lights, the room pages and a
lock's unlock by two presses.

  * a room or a scene with lights takes "dim" (brightness in %, colour temperature in K) and
    "lights" (on / off / toggle); each light is done by ITS OWN capability - "dim" for brightness and
    colour temperature (through the light's own brightness item), "switch" for on and off - and a
    deck that may do none of them is refused (403), one that may do some does only those;
  * the room's and the scene's state tell a deck only of the lights it may see (dim_n, dim_on,
    dim_pct, dim_k) - never the list of ids;
  * a room's page (extended catalogue): one control per device, the best reading of a device that
    only reports, only what the deck may see - never in a state;
  * a lock says lock_state (locked / unlocked / jammed / unknown) and its battery; unlock and open
    need the capability "unlock" (off by default) besides "locks", and two presses: the first only
    arms it (409, again), the second within the window unlocks, the event says so; lock is one press.

    PYTHONPATH=. python3 test/deck_dial_rooms_lock.py < /dev/null

No broker, gateway or web server is needed. Every name here is made up.
"""
import os
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.argv = ['zigmon']
import zigmon                                            # noqa: E402

zigmon.load_config()
DB = '/tmp/zigmon-deck-dial-rooms-check.db'
for ext in ('', '-wal', '-shm'):
    try:
        os.remove(DB + ext)
    except OSError:
        pass
zigmon.CONFIG.update({'db_file': DB, 'api_port': 19763, 'token_file': '/tmp/zigmon-deck-dial-rooms-token',
                      'plugs': [], 'sensors': [], 'pin': '1234'})
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


def st(on=None, attrs=None, value=None):
    return {'on': on, 'value': value, 'value_text': None, 'attrs': dict(attrs or {}), 'online': True,
            'battery': None, 'at': None}


BRI = {'key': 'brightness', 'label': 'Brightness', 'type': 'number', 'unit': None, 'min': 0, 'max': 254, 'step': 1}
CT = {'key': 'color_temp', 'label': 'Colour temperature', 'type': 'number', 'unit': None, 'min': 153, 'max': 500, 'step': 1}


def light(did, name, on, bri, ct=None):
    attrs = [dict(BRI, via='zb:%s:brightness' % did)] + ([dict(CT, via='zb:%s:color_temp' % did)] if ct else [])
    vals = {'brightness': bri}
    if ct:
        vals['color_temp'] = ct
    return {'id': 'zb:%s:state' % did, 'name': name, 'room': 'Fake Room', 'kind': 'light', 'icon': 'light',
            'cap': 'switch', 'actions': ['toggle', 'on', 'off', 'set', 'step'], 'attrs': attrs,
            'state': st(on, vals), '_target': 'zb:%s:state' % did}


def dimmer(did, key, attr, value):
    return {'id': 'zb:%s:%s' % (did, key), 'name': 'x', 'room': 'Fake Room', 'kind': 'dimmer', 'icon': 'light',
            'cap': 'dim', 'actions': ['set', 'step'], 'attrs': [dict(attr)], 'state': st(None, {}, value),
            '_target': 'zb:%s:%s' % (did, key)}


def reading(did, key, value):
    return {'id': 'read:%s:%s' % (did, key), 'name': 'Fake %s' % key, 'room': 'Fake Room', 'kind': 'reading',
            'icon': 'gauge', 'cap': 'view', 'actions': [], 'attrs': [{'key': key, 'type': 'number'}],
            'state': st(None, {}, value), '_target': None}


A, B, PLAIN = light('0xaaa1', 'Fake ceiling', True, 127, 250), light('0xbbb2', 'Fake lamp', False, 254), None
PLAIN = {'id': 'Fake-plug-light', 'name': 'Fake plug light', 'room': 'Fake Room', 'kind': 'light', 'icon': 'light',
         'cap': 'switch', 'actions': ['toggle', 'on', 'off'], 'attrs': [], 'state': st(False), '_target': 'Fake-plug-light',
         '_dev': 'fake-shelly-1'}
SOCKET = {'id': 'Fake-socket', 'name': 'Fake socket', 'room': 'Fake Room', 'kind': 'socket', 'icon': 'plug',
          'cap': 'switch', 'actions': ['toggle', 'on', 'off'], 'attrs': [], 'state': st(True, {'power': 12.0}, 12.0),
          '_target': 'Fake-socket', '_dev': 'fake-shelly-2'}
ITEMS = [A, dimmer('0xaaa1', 'brightness', BRI, 127), dimmer('0xaaa1', 'color_temp', CT, 250),
         dict(dimmer('0xaaa1', 'color', {'key': 'hue', 'type': 'number', 'min': 0, 'max': 359}, 30), id='zb:0xaaa1:color'),
         reading('0xaaa1', 'linkquality', 80),
         B, dimmer('0xbbb2', 'brightness', BRI, 254), PLAIN, SOCKET, reading('fake-shelly-2', 'power', 12.0),
         reading('0xccc3', 'battery', 90), reading('0xccc3', 'humidity', 41), reading('0xccc3', 'temperature', 21.5),
         {'id': 'room:r1', 'name': 'Fake Room', 'room': 'Fake Room', 'kind': 'room', 'icon': 'room', 'cap': 'view',
          'actions': [], 'attrs': [], 'state': st(True, {'_members': ['zb:0xaaa1:state', 'zb:0xaaa1:brightness',
                                                                       'zb:0xaaa1:color_temp', 'zb:0xaaa1:color',
                                                                       'read:0xaaa1:linkquality', 'zb:0xbbb2:state',
                                                                       'zb:0xbbb2:brightness', 'Fake-plug-light',
                                                                       'Fake-socket', 'read:fake-shelly-2:power',
                                                                       'read:0xccc3:battery', 'read:0xccc3:humidity',
                                                                       'read:0xccc3:temperature']}),
          '_target': None, '_new': True, '_act_caps': {}},
         {'id': 'scene:s1', 'name': 'Fake evening', 'room': None, 'kind': 'scene', 'icon': 'scene', 'cap': 'scenes',
          'actions': ['run', 'toggle', 'on', 'off'], 'attrs': [],
          'state': st(None, {'_power': [['zb:0xaaa1:state', 3.5], ['Fake-socket', 12.0]]}), '_target': 'scene:s1'},
         {'id': 'scene:s2', 'name': 'Fake no lights', 'room': None, 'kind': 'scene', 'icon': 'scene', 'cap': 'scenes',
          'actions': ['run', 'toggle', 'on', 'off'], 'attrs': [], 'state': st(None, {'_power': [['Fake-socket', 12.0]]}),
          '_target': 'scene:s2'}]

d = zigmon.Daemon()
d._deck_setup()
print('rooms and scenes: their lights and their page')
d._deck_dim_groups(ITEMS)
by = {it['id']: it for it in ITEMS}
room, scene = by['room:r1'], by['scene:s1']
check(room.get('_group') == ['dim', 'lights'] and room['actions'] == [], 'a room with dimmable lights takes dim and lights: %r' % room.get('_group'))
check(scene.get('_group') == ['dim', 'lights'] and scene['actions'] == ['run', 'toggle', 'on', 'off'], 'a scene too: %r' % scene.get('_group'))
check(not by['scene:s2'].get('_group') and '_lights' not in by['scene:s2']['state']['attrs'],
      'a scene without lights is as it was')
caps0 = zigmon.Daemon.deck_default_caps()
check(d.deck_item_out(caps0, scene, True)['actions'] == ['run', 'toggle', 'on', 'off', 'dim', 'lights']
      and d.deck_item_out(caps0, scene, False)['actions'] == ['run', 'toggle', 'on', 'off'],
      'told in the extended catalogue only, after its own actions')
check(room['state']['attrs']['_lights'] == [['zb:0xaaa1:state', 50, 4000, True], ['zb:0xbbb2:state', 100, None, False],
                                             ['Fake-plug-light', None, None, False]],
      'the lights kept privately: %r' % room['state']['attrs'].get('_lights'))
check(room['state']['attrs']['_page'] == ['zb:0xaaa1:state', 'zb:0xbbb2:state', 'Fake-plug-light', 'Fake-socket',
                                           'read:0xccc3:temperature'],
      'the page: one control per device, the best reading of a sensor: %r' % room['state']['attrs'].get('_page'))

every = d.deck_state_view('room:r1', room['state'], None)
check(every['attrs']['dim_n'] == 3 and every['attrs']['dim_on'] == 1 and every['attrs']['dim_pct'] == 50
      and every['attrs']['dim_k'] == 4000, 'what a deck is told: %r' % every['attrs'])
check('_lights' not in every['attrs'] and '_page' not in every['attrs'] and '_lights' in room['state']['attrs'],
      'no ids in the state, the kept state untouched')
some = d.deck_state_view('room:r1', room['state'], {'room:r1', 'zb:0xbbb2:state'})
check(some['attrs']['dim_n'] == 1 and some['attrs']['dim_on'] == 0 and some['attrs']['dim_pct'] == 0
      and some['attrs']['dim_k'] is None, 'only the lights this deck may see: %r' % some['attrs'])
sv = d.deck_state_view('scene:s1', scene['state'], None)
check(sv['attrs']['power_w'] == 15.5 and sv['attrs']['dim_n'] == 1, 'a scene: its power and its light: %r' % sv['attrs'])
check(d.deck_page(room['state'], {'zb:0xaaa1:state', 'Fake-socket'}) == ['zb:0xaaa1:state', 'Fake-socket'],
      'the page as one deck may see it')
XL = {'id': 'C0FFEE00XL09', 'type': 7, 'name': 'Stream Deck +', 'cols': 4, 'rows': 2, 'approved': True}
caps = zigmon.Daemon.deck_default_caps()
out = d.deck_item_out(caps, room, True, {'room:r1', 'zb:0xbbb2:state'})
check(out.get('page') == ['zb:0xbbb2:state'] and 'page' not in d.deck_item_out(caps, room, False, None),
      'the page in the extended catalogue only, filtered: %r' % out.get('page'))

print('dimming a room through the deck')
fired = []
d.deck_items = lambda fresh=False: ITEMS
d._binding_targets = lambda spec: [('t', spec)]
d._fire_target = lambda one, do, origin, *a, **k: fired.append((one[1], do, origin))


def deck(c, body):
    d._deck_rates.clear()
    del fired[:]
    return d.deck_do({'id': 'b1' * 16, 'name': 'FAKE DESK', 'decks': [XL], 'caps': c}, dict(body, deck=XL['id']))


view = zigmon.Daemon.deck_default_caps()
code, ans = deck(view, {'id': 'room:r1', 'action': 'dim', 'value': 40})
check(code == 403 and ans.get('cap') == 'dim' and not fired, 'view only: refused, nothing done: %s %r' % (code, ans))
dim = zigmon.Daemon.deck_default_caps()
dim['dim'] = {'on': True, 'all': False, 'targets': ['zb:0xbbb2:brightness'], 'hold': False}
code, ans = deck(dim, {'id': 'room:r1', 'action': 'dim', 'value': 40})
check(code == 200 and fired == [('zb:0xbbb2:brightness', 'set:102', "Stream Deck 'FAKE DESK'")],
      'only the light whose brightness it may set, 40 %% of 0-254: %s %r %r' % (code, ans, fired))
check('(1 light)' in ans.get('said', ''), 'said: %r' % ans.get('said'))
dim['dim']['all'] = True
code, ans = deck(dim, {'id': 'room:r1', 'action': 'dim', 'attr': 'color_temp', 'value': 2700})
check(code == 200 and fired == [('zb:0xaaa1:color_temp', 'set:370', "Stream Deck 'FAKE DESK'")],
      "the colour temperature in K, as mired, on the light that has it: %s %r %r" % (code, ans, fired))
code, ans = deck(dim, {'id': 'room:r1', 'action': 'dim', 'value': 140})
check(code == 400 and not fired, 'a brightness out of range: %s' % code)
code, ans = deck(dim, {'id': 'room:r1', 'action': 'lights', 'value': 'toggle'})
check(code == 403 and ans.get('cap') == 'switch' and not fired, 'switching needs "switch": %s %r' % (code, ans))
sw = dict(dim, switch={'on': True, 'all': True, 'targets': [], 'hold': False})
code, ans = deck(sw, {'id': 'room:r1', 'action': 'lights', 'value': 'toggle'})
check(code == 200 and sorted(f[0] for f in fired) == ['Fake-plug-light', 'zb:0xaaa1:state', 'zb:0xbbb2:state']
      and all(f[1] == 'off' for f in fired), 'toggle with one on: all off: %r' % fired)
held = dict(dim)
held['dim'] = {'on': True, 'all': True, 'targets': [], 'hold': True}
code, ans = deck(held, {'id': 'room:r1', 'action': 'dim', 'value': 40})
check(code == 409 and ans.get('hold') and not fired, 'the hold of "dim" is obeyed: %s' % code)
code, ans = deck(dim, {'id': 'scene:s1', 'action': 'dim', 'value': 100})
check(code == 200 and fired == [('zb:0xaaa1:brightness', 'set:254', "Stream Deck 'FAKE DESK'")], 'a scene\'s light: %r' % fired)

print('a lock')
check(zigmon.Daemon.deck_lock_state('locked') == 'locked' and zigmon.Daemon.deck_lock_state('unlocked') == 'unlocked'
      and zigmon.Daemon.deck_lock_state('unknown') == 'unknown' and zigmon.Daemon.deck_lock_state(None) == 'unknown'
      and zigmon.Daemon.deck_lock_state('jammed') == 'jammed'
      and zigmon.Daemon.deck_lock_state('locked', {'problem': 'jammed'}) == 'jammed', 'its state in one word')
GW = 'fa4efa4efa4e'
ENT = {'id': 'yeelock.fake', 'module': 'yeelock', 'type': 'lock', 'name': 'Fake drawer',
       'actions': ['open', 'unlock', 'lock', 'refresh'], 'attrs': [{'key': 'battery', 'label': 'Battery', 'type': 'number'}],
       'confirm': ['open', 'unlock']}
d.esp_rows = lambda: [{'id': GW, 'enabled': True}]
d._esp_rt_of = lambda gid: {'online': True, 'states': {'yeelock.fake': {'available': True, 'value': 'locked',
                                                                         'attrs': {'battery': 64}}}}
d.esp_used = lambda r: [ENT]
d._esp_name_of = lambda r, e: e['name']
lock = d._deck_esp_items({})[0]
check(lock['state']['attrs'].get('lock_state') == 'locked' and lock['state']['attrs'].get('battery') == 64
      and lock['state']['battery'] == 64 and lock['state']['on'] is False, 'locked, its battery: %r' % lock['state'])
check(lock['_act_caps'] == {'open': 'unlock', 'unlock': 'unlock'}, 'unlock and open under "unlock": %r' % lock['_act_caps'])
check('unlock' in zigmon.Daemon.DECK_CAPS and caps['unlock'] == {'on': False, 'all': False, 'targets': [], 'hold': False},
      'the capability "unlock", off by default: %r' % caps.get('unlock'))
ITEMS.append(lock)
LID = lock['id']
locks = zigmon.Daemon.deck_default_caps()
locks['locks'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
code, ans = deck(locks, {'id': LID, 'action': 'unlock'})
check(code == 403 and ans.get('cap') == 'unlock' and ans.get('unlock_denied') and not fired,
      '"locks" alone does not unlock: %s %r' % (code, ans))
code, ans = deck(locks, {'id': LID, 'action': 'open'})
check(code == 403 and ans.get('cap') == 'unlock' and not fired, 'nor open: %s' % code)
code, ans = deck(locks, {'id': LID, 'action': 'lock'})
check(code == 200 and fired == [(LID, 'lock', "Stream Deck 'FAKE DESK'")], 'lock is one press: %s %r' % (code, fired))
out = d.deck_item_out(locks, lock, True)
check(out['act'] == {'open': {'cap': 'unlock', 'allowed': False, 'hold': False},
                     'unlock': {'cap': 'unlock', 'allowed': False, 'hold': False}}, 'the grants a deck is told: %r' % out['act'])
both = dict(locks, unlock={'on': True, 'all': False, 'targets': [LID], 'hold': False})
check(d._deck_clean_caps(both)['unlock']['targets'] == [LID], 'a lock may be granted unlock by name')
d.store.add_event = lambda *a, **k: events.append(a[1])
events = []
code, ans = deck(both, {'id': LID, 'action': 'unlock'})
check(code == 409 and ans.get('again') is True and not fired and not events, 'the first press only arms it: %s %r' % (code, ans))
code, ans = deck(both, {'id': LID, 'action': 'unlock'})
check(code == 200 and fired == [(LID, 'unlock', "Stream Deck 'FAKE DESK'")], 'the second unlocks: %s %r' % (code, fired))
check(any('unlocked Fake drawer' in e and 'FAKE DESK' in e for e in events), 'and the event says so: %r' % events)
code, ans = deck(both, {'id': LID, 'action': 'unlock'})
check(code == 409 and ans.get('again') and not fired, 'a third press arms again (one unlock per two presses)')
d._deck_arms = {k: v - 5 for k, v in d._deck_arms.items()}
code, ans = deck(both, {'id': LID, 'action': 'unlock'})
check(code == 409 and ans.get('again') and not fired, 'too late: armed again, nothing done')
other = dict(XL, id='C0FFEE00XL10')
code, ans = d.deck_do({'id': 'b1' * 16, 'name': 'FAKE DESK', 'decks': [XL, other], 'caps': both},
                      {'id': LID, 'action': 'unlock', 'deck': other['id']})
check(code == 409 and ans.get('again'), 'a press on another deck does not confirm this one\'s')
hold = dict(both, locks={'on': True, 'all': True, 'targets': [], 'hold': True})
deck(hold, {'id': LID, 'action': 'unlock'})
code, ans = deck(hold, {'id': LID, 'action': 'unlock'})
check(code == 409 and ans.get('hold') and not fired, 'with the hold on, the second press must be held')
code, ans = deck(hold, {'id': LID, 'action': 'unlock', 'held_ms': 1600})
check(code == 200 and fired, 'held: it unlocks (the arm was kept): %s %r' % (code, ans))
check(d.deck_item_out(hold, lock, True)['act']['unlock']['hold'] is True, 'and says it is held')
time.sleep(0.05)

print('(5.74) a Tuya lock (firmware 1.4.0, module tuyalock) is a lock like a Yeelock: the same Control key')
TENT = {'id': 'tuyalock.fake_box', 'module': 'tuyalock', 'type': 'lock', 'name': 'Fake box',
        'actions': ['open', 'unlock', 'refresh'], 'attrs': [{'key': 'battery', 'label': 'Battery', 'type': 'number'}],
        'confirm': ['open', 'unlock']}
saved = (d.esp_used, d._esp_rt_of)
d.esp_used = lambda r: [ENT, TENT]
d._esp_rt_of = lambda gid: {'online': True, 'states': {
    'yeelock.fake': {'available': True, 'value': 'locked', 'attrs': {'battery': 64}},
    'tuyalock.fake_box': {'available': True, 'value': 'locked', 'attrs': {'battery': 88}}}}
tl = [x for x in d._deck_esp_items({}) if x['name'] == 'Fake box']
check(len(tl) == 1 and tl[0]['kind'] == 'lock', 'it is listed as a lock: %r' % [(x.get('name'), x.get('kind')) for x in tl])
tl = tl[0]
check(tl['state']['attrs'].get('lock_state') == 'locked' and tl['state']['battery'] == 88, 'locked, its battery: %r' % tl['state'])
check(tl['_act_caps'] == {'open': 'unlock', 'unlock': 'unlock'}, 'open and unlock under "unlock", as a Yeelock: %r' % tl['_act_caps'])
ITEMS.append(tl)
fired[:] = []
d._deck_arms = {}
code, ans = deck(locks, {'id': tl['id'], 'action': 'unlock'})
check(code == 403 and ans.get('cap') == 'unlock' and not fired, '"locks" alone does not open it: %s %r' % (code, ans))
tboth = dict(locks, unlock={'on': True, 'all': True, 'targets': [], 'hold': False})
code, ans = deck(tboth, {'id': tl['id'], 'action': 'open'})
check(code == 409 and ans.get('again') and not fired, 'the first press only arms it: %s %r' % (code, ans))
code, ans = deck(tboth, {'id': tl['id'], 'action': 'open'})
check(code == 200 and fired == [(tl['id'], 'open', "Stream Deck 'FAKE DESK'")], 'the second opens it: %s %r' % (code, fired))
fired[:] = []
code, ans = deck(tboth, {'id': tl['id'], 'action': 'lock'})
check(code != 200 and not fired, 'a lock that locks itself has no "lock" to press: %s %r' % (code, ans))
ITEMS.remove(tl)
d.esp_used, d._esp_rt_of = saved
d._deck_arms = {}
fired[:] = []
time.sleep(0.05)

print('(5.65) one press unlocks, where an administrator chose it for this deck')
check(d._deck_clean_caps(both)['unlock']['once'] is False, 'off as it comes: %r' % d._deck_clean_caps(both)['unlock'])
try:
    d._deck_clean_caps(dict(both, unlock=dict(both['unlock'], once='yes')))
    check(False, 'a once that is not true or false is refused')
except ValueError:
    pass
once = dict(both, unlock=dict(d._deck_clean_caps(dict(both, unlock=dict(both['unlock'], once=True)))['unlock']))
check(once['unlock']['once'] is True, 'kept: %r' % once['unlock'])
check('one press' in zigmon.Daemon.deck_caps_words(once), 'said in the events: %r' % zigmon.Daemon.deck_caps_words(once))
fired[:] = []
d._deck_arms = {}
code, ans = deck(once, {'id': LID, 'action': 'unlock'})
check(code == 200 and fired == [(LID, 'unlock', "Stream Deck 'FAKE DESK'")], 'the first press unlocks: %s %r' % (code, ans))
check(d.deck_item_out(once, lock, True)['act']['unlock'].get('once') is True
      and d.deck_item_out(once, lock, True)['act']['open'].get('once') is True, 'the deck is told: %r' % d.deck_item_out(once, lock, True)['act'])
check('once' not in d.deck_item_out(both, lock, True)['act']['unlock'], 'not without it: %r' % d.deck_item_out(both, lock, True)['act'])
fired[:] = []
code, ans = deck(dict(once, locks={'on': True, 'all': True, 'targets': [], 'hold': True}), {'id': LID, 'action': 'unlock'})
check(code == 409 and ans.get('hold') and not fired, 'the hold, when on, is still asked: %s %r' % (code, ans))
code, ans = deck(dict(once, unlock=dict(once['unlock'], on=False)), {'id': LID, 'action': 'unlock'})
check(code == 403 and not fired, 'without "unlock" granted: nothing, once or not: %s' % code)
time.sleep(0.05)

print('an installation granted "locks" before "unlock" existed keeps unlocking')
old_caps = zigmon.Daemon.deck_default_caps()
old_caps.pop('unlock')
old_caps['locks'] = {'on': True, 'all': False, 'targets': [LID], 'hold': False}
new_caps = zigmon.Daemon.deck_default_caps()
new_caps['locks'] = {'on': True, 'all': True, 'targets': [], 'hold': False}
d._deck_put([{'id': 'a1' * 16, 'hash': 'x' * 64, 'name': 'FAKE OLD DESK', 'decks': [XL], 'caps': old_caps}])
d.store.set_meta('deck_unlock_migrated', '')
events[:] = []
d.__dict__['_deck_cond'] = None        # a start of ZIGMon after the upgrade: the deck's memory made again
d._deck_setup()
old = d.deck_installs()[0]
check(old['caps'].get('unlock') == {'on': True, 'all': False, 'targets': [LID], 'hold': False},
      'granted "unlock" for the same locks: %r' % old['caps'].get('unlock'))
check(any('Unlock locks' in e and 'FAKE OLD DESK' in e for e in events), 'and the events say so: %r' % events)
check(d.store.get_meta('deck_unlock_migrated') == '1', 'done once, kept')
fired[:] = []
d._deck_rates.clear()
d.deck_do(old, {'id': LID, 'action': 'unlock', 'deck': XL['id']})
code, ans = d.deck_do(old, {'id': LID, 'action': 'unlock', 'deck': XL['id']})
check(code == 200 and fired == [(LID, 'unlock', "Stream Deck 'FAKE OLD DESK'")], 'it still unlocks, by two presses: %s %r' % (code, ans))
# a key made (or granted Locks) after the upgrade starts without unlock, and the migration does not run again
d._deck_put(d.deck_installs() + [{'id': 'c3' * 16, 'hash': 'y' * 64, 'name': 'FAKE NEW DESK', 'decks': [XL], 'caps': new_caps}])
d.__dict__['_deck_cond'] = None
d._deck_setup()
new = [r for r in d.deck_installs() if r['id'] == 'c3' * 16][0]
check(not (new['caps'].get('unlock') or {}).get('on'), 'a new key gets no unlock: %r' % new['caps'].get('unlock'))
fired[:] = []
d._deck_rates.clear()
code, ans = d.deck_do(new, {'id': LID, 'action': 'unlock', 'deck': XL['id']})
check(code == 403 and ans.get('cap') == 'unlock' and not fired, 'its unlock is refused: %s %r' % (code, ans))

print()
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
