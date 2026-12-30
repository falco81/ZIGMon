#!/usr/bin/env python3
"""A thing renamed on its ESP32 gateway is renamed in ZIGMon - not a second device beside one gone.

Deleting a lock (or a BLE sensor, a tag) on the gateway and adding it again under another name gives it a new entity id
(the id is made from the name). Detect then made a new device and kept the old one as gone: its history, deck keys,
rules, buttons and scenes stayed with the gone one. Now:
  * the gateway says what each thing is, whatever it is called ("uid", esp32/PROTOCOL.md 5.3): the same uid under a new
    id is a rename - the device keeps its id (so a deck key kept by the Stream Deck app, a rule, a scene, a button
    binding, a room, a person's tag keep working), takes the new name, its state and what was chosen for it follow, a
    command goes to the new entity id, and the event says "renamed ... on ESP32 gateway ...";
  * from a firmware without uid: the same module and type and the same address the thing reports (MAC, tag, ROM) -
    only when exactly one fits each way; nothing that tells, nothing done;
  * a BLE sensor's sub-entities (its button) go with it; a rename found from what was kept as gone (deleted in one
    Detect, added again in the next); renamed twice; a new thing that takes the old entity id gets a device of its own;
  * a rename that keeps the id: the new name shows (a name given in ZIGMon gives way to it), the event says so, and a
    script that wrote the old name writes the new one;
  * by hand (Detect's "It is now ..."): a gone thing re-attached to the one it became - the duplicate's history and
    every setting that named it go onto the kept device;
  * a lock moved to another gateway (5.77.5): its rules and buttons follow it as well as its history;
  * Detect's answer: renamed [{id, from, name, was}] and what is kept as gone, for the dialog.

    python3 test/review5953_esp_rename.py < /dev/null

Every name, address and key here is made up.
"""
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-esprename-'))
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': 20741, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
GW, GW2 = 'a0b1c2d3e4f5', 'f5e4d3c2b1a0'

DESCRIBE = {}
STATE = {}
CALLS = []


def fake_call(row, method, path, obj=None, timeout=None, raw=None, keep=None):
    CALLS.append((row['id'], method, path, obj))
    if path == '/describe':
        return 200, {'v': 1, 'modules': json.loads(json.dumps(DESCRIBE[row['id']]))}
    if path == '/state':
        return 200, {'v': 1, 'seq': 1, 'entities': json.loads(json.dumps(STATE.get(row['id']) or {}))}
    if path == '/command':
        return 202, {'ok': True, 'job': 'j1'}
    return 200, {'ok': True}


d._esp_call = fake_call
d._esp_init()


def lock(eid, name, uid=None, mac=None, module='tuyalock'):
    e = {'id': '%s.%s' % (module, eid), 'module': module, 'type': 'lock', 'name': name,
         'actions': ['open', 'unlock', 'lock', 'refresh'], 'confirm': ['open', 'unlock'],
         'attrs': [{'key': 'battery', 'label': 'Battery', 'type': 'number', 'unit': '%'}]}
    if uid:
        e['uid'] = uid
    if mac:
        e['mac'] = mac
    return e


def sensor(eid, name, mac, uid=None, button=False):
    out = [{'id': 'blesense.' + eid, 'module': 'blesense', 'type': 'sensor', 'name': name, 'mac': mac,
            'actions': [], 'attrs': [{'key': 'temperature', 'label': 'Temperature', 'type': 'number', 'unit': 'C'}]}]
    if uid:
        out[0]['uid'] = uid
    if button:
        b = {'id': 'blesense.%s_button' % eid, 'module': 'blesense', 'type': 'button', 'input': True,
             'name': name + ' button', 'parent': 'blesense.' + eid, 'presses': ['press', 'double_press'],
             'actions': [], 'attrs': []}
        if uid:
            b['uid'] = uid + '#button'
        out.append(b)
    return out


def mods(gw, tuya=(), blesense=(), yee=()):
    DESCRIBE[gw] = [{'id': 'tuyalock', 'name': 'Tuya locks', 'version': '1.0.0', 'enabled': True, 'entities': list(tuya)},
                    {'id': 'blesense', 'name': 'BLE sensors', 'version': '1.0.0', 'enabled': True,
                     'entities': [x for one in blesense for x in one]},
                    {'id': 'yeelock', 'name': 'Yeelock locks', 'version': '1.0.0', 'enabled': True, 'entities': list(yee)}]


def dev_rows(gw=GW):
    return sorted(r[0] for r in d.store.db.execute(
        "SELECT id FROM devices WHERE id LIKE ? AND removed=0", ('esp:%s:%%' % gw,)).fetchall())


d.store.set_meta('esp_gateways', json.dumps([
    {'id': GW, 'name': 'GW-Hall', 'enabled': True, 'address': '127.0.0.1:1', 'fingerprint': 'x', 'key': 'k'},
    {'id': GW2, 'name': 'GW-Attic', 'enabled': True, 'address': '127.0.0.1:2', 'fingerprint': 'x', 'key': 'k'}]))

print('a Tuya lock with its uid, used everywhere')
mods(GW, tuya=[lock('tv_right', 'TV right', uid='uuid:tuyafake0001', mac='DC:00:00:00:00:01'),
               lock('drawer', 'Drawer', uid='uuid:tuyafake0002')])
STATE[GW] = {'tuyalock.tv_right': {'available': True, 'value': 'locked', 'attrs': {'battery': 81}}}
r = d.esp_detect(GW)
OLD = 'esp:%s:tuyalock.tv_right' % GW
check(d.store.device(OLD) is not None, 'its device: %r' % dev_rows())
d.store.add_event('device', 'opened last week', 'info', OLD)
d.store.store_sample(OLD, 1700000000, {'battery': 80})
d.store.flush()
# what names it: a rule watching it, a button binding unlocking it, a scene step, a room, the Overview, a person, the
# desktop app's subscription - every one by its device id
d.store.set_meta('rules', json.dumps([{'id': 'r1', 'device': OLD, 'key': 'battery', 'op': '<', 'value': 20,
                                       'plug': 'Siren', 'do': 'on'}]))
d.store.set_meta('bindings', json.dumps([{'id': 'b1', 'device': '0x00158d0000000001', 'action': 'single',
                                          'plug': OLD, 'do': 'unlock'}]))
d.store.set_meta('scenes', json.dumps([{'id': 's1', 'name': 'Leave', 'actions': [{'target': OLD, 'do': 'lock'}]}]))
d.store.set_meta('room_of', json.dumps({OLD: 'Living room'}))
d.store.set_meta('overview_layout', json.dumps([{'card': OLD}, {'card': OLD + 'x'}]))

print('renamed on the gateway: deleted, added again as "Cabinet right" - a new entity id, the same uid')
mods(GW, tuya=[lock('cabinet_right', 'Cabinet right', uid='uuid:tuyafake0001', mac='DC:00:00:00:00:01'),
               lock('drawer', 'Drawer', uid='uuid:tuyafake0002')])
STATE[GW] = {'tuyalock.cabinet_right': {'available': True, 'value': 'unlocked', 'attrs': {'battery': 79}}}
r = d.esp_detect(GW, by='jana')
d.store.flush()
row = d.esp_row(GW)
check(r.get('renamed') and r['renamed'][0]['id'] == 'tuyalock.cabinet_right'
      and r['renamed'][0]['from'] == 'tuyalock.tv_right' and r['renamed'][0]['was'] == 'TV right',
      'Detect says it was renamed: %r' % r.get('renamed'))
check(r['new'] == [] and r['gone'] == [], 'not new, not gone: %r %r' % (r['new'], r['gone']))
check('tuyalock.tv_right' not in (row.get('gone') or {}), 'nothing kept as gone: %r' % row.get('gone'))
check(dev_rows() == sorted([OLD, 'esp:%s:tuyalock.drawer' % GW]), 'no second device: %r' % dev_rows())
check(d.esp_device_id(GW, 'tuyalock.cabinet_right') == OLD, 'its device keeps its id')
dev = d.store.device(OLD)
check(dev and dev['name'] == 'Cabinet right' and not dev.get('removed'), 'it takes the new name: %r' % (dev or {}).get('name'))
check(d.esp_split(OLD) == (GW, 'tuyalock.cabinet_right'), 'the device id means the new entity: %r' % (d.esp_split(OLD),))
got = d.esp_entity_of(OLD)
check(got and got[1]['id'] == 'tuyalock.cabinet_right' and got[2].get('value') == 'unlocked',
      'its entity and state: %r' % (got and got[2]))
evs = [x[0] for x in d.store.db.execute('SELECT detail FROM events WHERE device=?', (OLD,)).fetchall()]
check(any('opened last week' in m for m in evs), 'its history is its own still')
check(any('TV right renamed to Cabinet right on ESP32 gateway GW-Hall' in m and 'tuyalock.tv_right' in m for m in evs),
      'the rename is said: %r' % evs[-2:])
check(d.store.meta_json('rules')[0]['device'] == OLD and d.store.meta_json('bindings')[0]['plug'] == OLD,
      'the rule and the button binding still name it')
check(d.store.meta_json('scenes')[0]['actions'][0]['target'] == OLD, 'the scene too')
items = {it['id']: it for it in d.deck_items(fresh=True)}
check(OLD in items and items[OLD]['name'] == 'Cabinet right', 'the deck key (kept by the Stream Deck app) still finds it')
CALLS.clear()
try:
    d.esp_command(GW, 'tuyalock.cabinet_right', 'refresh', origin='test')
except Exception as e:                                       # noqa: BLE001
    print('  (command: %s)' % e)
sent = [c for c in CALLS if c[2] == '/command']
check(sent and sent[-1][3].get('entity') == 'tuyalock.cabinet_right', 'a command goes to the new entity id: %r' % sent)
check(d._binding_targets(OLD) == [('esp', GW, 'tuyalock.cabinet_right')], 'a button binding\'s target: %r' % d._binding_targets(OLD))
check(d._target_label(OLD) == 'Cabinet right', 'named by its new name: %r' % d._target_label(OLD))
fb = d.esp_fallback_build(d.esp_row(GW))
check(any('cabinet_right' in json.dumps(x) for x in fb.get('rules') or []) or not fb.get('rules'),
      'the gateway\'s fallback rules name the new entity id: %r' % (fb.get('rules'),))
check(not any('tv_right' in json.dumps(x) for x in fb.get('rules') or []), 'never the old one')

print('renamed again: the same device')
mods(GW, tuya=[lock('cupboard', 'Cupboard', uid='uuid:tuyafake0001'), lock('drawer', 'Drawer', uid='uuid:tuyafake0002')])
STATE[GW] = {}
r = d.esp_detect(GW)
check(d.esp_device_id(GW, 'tuyalock.cupboard') == OLD and dev_rows() == sorted([OLD, 'esp:%s:tuyalock.drawer' % GW]),
      'renamed twice: one device: %r' % dev_rows())
check(d.esp_row(GW).get('dev_eids') == {'tuyalock.cupboard': 'tuyalock.tv_right'}, 'one entry: %r' % d.esp_row(GW).get('dev_eids'))

print('a new lock under the old id gets a device of its own')
mods(GW, tuya=[lock('cupboard', 'Cupboard', uid='uuid:tuyafake0001'), lock('drawer', 'Drawer', uid='uuid:tuyafake0002'),
               lock('tv_right', 'TV right', uid='uuid:tuyafake0003')])
r = d.esp_detect(GW)
newcomer = d.esp_device_id(GW, 'tuyalock.tv_right')
check(newcomer != OLD and r['new'] == ['tuyalock.tv_right'], 'its own id: %s, new %r' % (newcomer, r['new']))
check(d.esp_split(newcomer) == (GW, 'tuyalock.tv_right') and d.esp_split(OLD) == (GW, 'tuyalock.cupboard'),
      'each id means its own entity')
check(d.store.device(newcomer) and d.store.device(newcomer)['name'] == 'TV right' and d.store.device(OLD)['name'] == 'Cupboard',
      'two devices, each its name')

print('different uid: not a rename (a lock taken away, another added)')
mods(GW, tuya=[lock('cupboard', 'Cupboard', uid='uuid:tuyafake0001'), lock('tv_right', 'TV right', uid='uuid:tuyafake0003'),
               lock('shelf', 'Shelf', uid='uuid:tuyafake0004')])
r = d.esp_detect(GW)
check(not any(x['id'] == 'tuyalock.shelf' for x in r['renamed']) and r['new'] == ['tuyalock.shelf']
      and r['gone'] == ['tuyalock.drawer'], 'new and gone as before: %r %r %r' % (r['renamed'], r['new'], r['gone']))
check(any(g['id'] == 'tuyalock.drawer' for g in r['kept_gone']), 'the gone one listed for the dialog: %r' % r['kept_gone'])
check((d.esp_row(GW)['gone']['tuyalock.drawer'] or {}).get('uid') == 'uuid:tuyafake0002', 'kept as gone with its uid')

print('deleted in one Detect, added again under a new name in the next: found from what was kept as gone')
DRAWER = 'esp:%s:tuyalock.drawer' % GW
d.store.add_event('device', 'drawer history', 'info', DRAWER)
mods(GW, tuya=[lock('cupboard', 'Cupboard', uid='uuid:tuyafake0001'), lock('tv_right', 'TV right', uid='uuid:tuyafake0003'),
               lock('shelf', 'Shelf', uid='uuid:tuyafake0004'), lock('desk', 'Desk drawer', uid='uuid:tuyafake0002')])
STATE[GW] = {'tuyalock.desk': {'available': True, 'value': 'locked', 'attrs': {'battery': 60}}}
r = d.esp_detect(GW)
check([x['from'] for x in r['renamed'] if x['id'] == 'tuyalock.desk'] == ['tuyalock.drawer'] and r['new'] == [],
      'renamed from the gone one: %r' % r['renamed'])
check(d.esp_device_id(GW, 'tuyalock.desk') == DRAWER and 'tuyalock.drawer' not in d.esp_row(GW)['gone'],
      'its device back, nothing gone')
check(d.store.device(DRAWER)['name'] == 'Desk drawer' and (d.live.get(DRAWER) or {}).get('availability') != 'offline',
      'named anew, not offline')

print('an older firmware (no uid): the same MAC, one each way')
mods(GW2, blesense=[sensor('kitchen', 'Kitchen', 'A4:C1:38:00:00:01', button=True),
                    sensor('bath', 'Bath', 'A4:C1:38:00:00:02')])
STATE[GW2] = {}
d.esp_detect(GW2)
K = 'esp:%s:blesense.kitchen' % GW2
KB = 'esp:%s:blesense.kitchen_button' % GW2
check(d.store.device(K) and d.store.device(KB), 'the sensor and its button: %r' % dev_rows(GW2))
mods(GW2, blesense=[sensor('pantry', 'Pantry', 'A4:C1:38:00:00:01', button=True),
                    sensor('bath', 'Bath', 'A4:C1:38:00:00:02')])
r = d.esp_detect(GW2)
check(sorted((x['from'], x['id']) for x in r['renamed']) ==
      [('blesense.kitchen', 'blesense.pantry'), ('blesense.kitchen_button', 'blesense.pantry_button')],
      'the sensor and its button renamed: %r' % r['renamed'])
check(dev_rows(GW2) == sorted([K, KB, 'esp:%s:blesense.bath' % GW2]), 'no second device: %r' % dev_rows(GW2))
check(d.store.device(KB)['name'] == 'Pantry button', 'the button named anew')

print('nothing that tells: nothing done (two locks without an address, one gone, one new)')
mods(GW2, yee=[lock('front', 'Front', module='yeelock')])
d.esp_detect(GW2)
mods(GW2, yee=[lock('back', 'Back', module='yeelock')])
r = d.esp_detect(GW2)
check(r['renamed'] == [] and r['new'] == ['yeelock.back'] and r['gone'] == ['yeelock.front'], 'new and gone: %r' % r)
check('esp:%s:yeelock.back' % GW2 in dev_rows(GW2), 'the new one a device of its own')

print('two that fit: nothing done')
olds = {'tuyalock.a': {'id': 'tuyalock.a', 'module': 'tuyalock', 'type': 'lock', 'mac': 'DC:00:00:00:00:09'}}
news = [{'id': 'tuyalock.b', 'module': 'tuyalock', 'type': 'lock', 'mac': 'DC:00:00:00:00:09'},
        {'id': 'tuyalock.c', 'module': 'tuyalock', 'type': 'lock', 'mac': 'DC:00:00:00:00:09'}]
check(d._esp_find_renames(olds, {}, news, {'tuyalock.b', 'tuyalock.c'}) == [], 'ambiguous: no rename')
check(d._esp_find_renames(olds, {}, news[:1], {'tuyalock.b'}) == [('tuyalock.a', 'tuyalock.b')], 'one: a rename')
check(d._esp_find_renames({'x.a': {'id': 'x.a', 'module': 'x', 'type': 'lock', 'uid': 'u1'}}, {},
                          [{'id': 'y.b', 'module': 'y', 'type': 'lock', 'uid': 'u1'}], {'y.b'}) == [],
      'another module: never')

print('a rename that keeps the id: the new name shows, a name given here gives way, a script follows')
CUP = OLD
d.store.set_alias(CUP, 'Kitchen cupboard')
d.follow_renames()
d.store.set_meta('scripts', json.dumps([{'id': 'sc1', 'name': 'check', 'body': 'notify "the cupboard is {Kitchen cupboard.locked}"\n'}]))
mods(GW, tuya=[lock('cupboard', 'Pantry door', uid='uuid:tuyafake0001'), lock('tv_right', 'TV right', uid='uuid:tuyafake0003'),
               lock('shelf', 'Shelf', uid='uuid:tuyafake0004'), lock('desk', 'Desk drawer', uid='uuid:tuyafake0002')])
r = d.esp_detect(GW)
dev = d.store.device(CUP)
check(dev['name'] == 'Pantry door' and not dev.get('alias'), 'the gateway\'s new name shows: %r / %r' % (dev['name'], dev.get('alias')))
cu = [x for x in r['renamed'] if x['id'] == 'tuyalock.cupboard']
check(cu and cu[0]['from'] is None and cu[0]['was'] == 'Cupboard' and cu[0]['name'] == 'Pantry door', 'said in Detect: %r' % r['renamed'])
evs = [x[0] for x in d.store.db.execute('SELECT detail FROM events WHERE device=? ORDER BY id', (CUP,)).fetchall()]
check(any('Kitchen cupboard renamed to Pantry door on ESP32 gateway GW-Hall' in m for m in evs), 'the event: %r' % evs[-1:])
body = d.store.meta_json('scripts')[0]['body'] if d.store.meta_json('scripts') else ''
check('{Pantry door.locked}' in body, 'the script names it anew: %r' % body)
d.esp_detect(GW)
evs2 = [x[0] for x in d.store.db.execute('SELECT detail FROM events WHERE device=? ORDER BY id', (CUP,)).fetchall()]
check(len([m for m in evs2 if 'renamed' in m]) == len([m for m in evs if 'renamed' in m]), 'said once')

print('by hand: a gone one re-attached to its duplicate (made before ZIGMon knew it again)')
FRONT, BACK = 'esp:%s:yeelock.front' % GW2, 'esp:%s:yeelock.back' % GW2
d.store.add_event('device', 'front history', 'info', FRONT)
d.store.add_event('device', 'back history', 'info', BACK)
d.store.set_meta('bindings', json.dumps([{'id': 'b2', 'device': '0x00158d0000000002', 'action': 'single', 'plug': BACK, 'do': 'unlock'},
                                         {'id': 'b3', 'device': '0x00158d0000000003', 'action': 'single', 'plug': FRONT, 'do': 'open'}]))
d.store.set_meta('notifier_keys', json.dumps([{'id': 'n1', 'devices': [BACK, 'esp:%s:yeelock.backdoor' % GW2]}]))
out = d.esp_admin_post({'action': 'reattach', 'id': GW2, 'entity': 'yeelock.front', 'to': 'yeelock.back'}, 'jana')
d.store.flush()
check(out.get('ok') and d.esp_device_id(GW2, 'yeelock.back') == FRONT, 'the kept device is the gone one\'s: %r' % out)
check(BACK not in dev_rows(GW2) and FRONT in dev_rows(GW2), 'the duplicate goes: %r' % dev_rows(GW2))
evs = [x[0] for x in d.store.db.execute('SELECT detail FROM events WHERE device=?', (FRONT,)).fetchall()]
check(any('front history' in m for m in evs) and any('back history' in m for m in evs), 'both histories on it')
b = {x['id']: x for x in d.store.meta_json('bindings')}
check(b['b2']['plug'] == FRONT and b['b3']['plug'] == FRONT, 'what named the duplicate names the kept one: %r' % b)
nk = json.loads(d.store.get_meta('notifier_keys'))
check(nk[0]['devices'] == [FRONT, 'esp:%s:yeelock.backdoor' % GW2], 'only the whole id: %r' % nk[0]['devices'])
check('yeelock.front' not in (d.esp_row(GW2).get('gone') or {}), 'not gone any more')
check(d.store.device(FRONT)['name'] == 'Back', 'its name the gateway\'s')
try:
    d.esp_reattach(GW2, 'yeelock.front', 'yeelock.back')
    check(False, 'again: refused')
except ValueError:
    check(True, 'again: refused (not gone)')
try:
    d.esp_reattach(GW2, 'blesense.nothing', 'blesense.bath')
    check(False, 'unknown: refused')
except ValueError:
    check(True, 'not kept as gone: refused')

print('(5.96.1) one that no longer exists: deleted for good, with its history (Detect\'s Delete)')
rows = d.esp_rows()
for x in rows:
    if x['id'] == GW2:
        x.setdefault('gone', {})['yeelock.oldshed'] = {'name': 'Old shed', 'type': 'lock', 'module': 'yeelock', 'at': 1}
d._esp_put(rows)
OLD = d.esp_device_id(GW2, 'yeelock.oldshed')
d.store.upsert_device({'id': OLD, 'name': 'Old shed', 'source': 'esp', 'kind': 'Lock', 'exposes': {}})
d.store.add_event('device', 'old shed history', 'info', OLD)
d.store.flush()
out = d.esp_admin_post({'action': 'forget_entity', 'id': GW2, 'entity': 'yeelock.oldshed', 'history': True}, 'jana')
d.store.flush()
check(out.get('ok') and 'yeelock.oldshed' not in (d.esp_row(GW2).get('gone') or {}), 'no longer kept as gone: %r' % out)
check(not d.store.device(OLD), 'its device deleted')
left = [x[0] for x in d.store.db.execute('SELECT detail FROM events WHERE device=?', (OLD,)).fetchall()]
check(not any('old shed history' in m for m in left), 'its history deleted: %r' % left)
try:
    d.esp_admin_post({'action': 'forget_entity', 'id': GW2, 'entity': 'yeelock.back', 'history': True}, 'jana')
    check(False, 'one the gateway still has: refused')
except ValueError:
    check(True, 'one the gateway still has: refused')

print('a lock moved to another gateway: its rules and buttons follow it too (5.77.5)')
rows = d.esp_rows()
for x in rows:
    if x['id'] == GW:
        x['gone']['tuyalock.box'] = {'name': 'Box', 'type': 'lock', 'module': 'tuyalock', 'at': 1, 'module_off': True}
d._esp_put(rows)
BOX_OLD, BOX_NEW = 'esp:%s:tuyalock.box' % GW, 'esp:%s:tuyalock.box' % GW2
d.store.upsert_device({'id': BOX_OLD, 'name': 'Box', 'source': 'esp', 'kind': 'Lock', 'exposes': {}})
d.store.set_meta('rules', json.dumps([{'id': 'r9', 'device': BOX_OLD, 'key': 'battery', 'op': '<', 'value': 20,
                                       'plug': BOX_OLD, 'do': 'lock'}]))
mods(GW2, blesense=[sensor('pantry', 'Pantry', 'A4:C1:38:00:00:01', button=True), sensor('bath', 'Bath', 'A4:C1:38:00:00:02')],
     yee=[lock('back', 'Back', module='yeelock')], tuya=[lock('box', 'Box')])
d.esp_detect(GW2)
rr = d.store.meta_json('rules')[0]
check(rr['device'] == BOX_NEW and rr['plug'] == BOX_NEW, 'the rule names the lock where it is now: %r' % rr)

print('renamed in ZIGMon (a dashboard name): everything stays attached, and a Detect that changes nothing keeps it')
d.rename_device(CUP, 'Larder')
rules_before = d.store.get_meta('rules')
r = d.esp_detect(GW)
dev = d.store.device(CUP)
check(dev['alias'] == 'Larder' and dev['name'] == 'Pantry door', 'its name here kept: %r / %r' % (dev.get('alias'), dev['name']))
check(d.store.get_meta('rules') == rules_before and d.esp_split(CUP) == (GW, 'tuyalock.cupboard'),
      'its id, rules and entity unchanged')

print('Detect says it for a week, though the gateway\'s own event had it described before the dialog was opened')
r = d.esp_detect(GW)
check(any(x['id'] == 'tuyalock.cupboard' and x['was'] == 'Cupboard' for x in r['renamed']), 'still said: %r' % r['renamed'])
rows = d.esp_rows()
for x in rows:
    if x['id'] == GW:
        for v in x['renamed_log'].values():
            v['at'] -= 8 * 86400
d._esp_put(rows)
r = d.esp_detect(GW)
check(r['renamed'] == [], 'not after a week: %r' % r['renamed'])

print('the Detect dialog')
import subprocess                                           # noqa: E402
page = (HERE / 'web' / 'index.php').read_text()
a = page.index('function espDetect(g, inWizard) {')
b = page.index('\nif ($(\'esp-add\'))', a)
js = page[a:b]
p = subprocess.run(['node', '--check', '-'], input=js, capture_output=True, text=True)
check(p.returncode == 0, 'its script parses: %s' % p.stderr[-400:])
check("'renamed from '" in js and 'r.renamed' in js, 'a renamed thing says "renamed from <old>", not new + gone')
check('r.kept_gone' in js and "action: 'reattach'" in js and 'It is now' in js, 'a gone one can be re-attached to what it is now')

print('the sources')
src = (HERE / 'zigmon.py').read_text()
check("'dev_eids')" in src and "'use', 'gone', 'receivers', 'auto_restore', 'dev_eids'" in src,
      'a gateway taking another\'s place keeps the renamed things\' ids too')
proto = (HERE / 'esp32' / 'PROTOCOL.md').read_text()
check('"uid"' in proto and '5.3' in proto, 'PROTOCOL.md documents the uid')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
