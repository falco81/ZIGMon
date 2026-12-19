#!/usr/bin/env python3
"""(5.77.5) Locks moved from one ESP32 gateway to another: one device each, not a second card left behind.

The Yeelock and Tuya locks moved from an old gateway to a new one: the old gateway, its lock modules switched off,
kept every lock as "module off, kept with its history" - a card per lock beside the same lock on the new gateway,
each waiting to be removed by hand. Now:
  * a thing one gateway keeps as gone that another gateway has in use (the same entity id and module) is folded into
    the new one - its history goes along, the old record goes - when a gateway describes itself or its use changes;
  * a thing kept while its module is switched off draws no card of its own on the dashboard (the gateway's window
    still lists it, with Remove, and it comes back when its module is on again).

    python3 test/review5775_esp_moved.py < /dev/null

Every name here is made up.
"""
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-espmoved-'))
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
    'db_file': str(W / 'z.db'), 'api_port': 20731, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
OLD, NEW = 'aa11bb22cc33', 'dd44ee55ff66'
lock = {'id': 'yeelock.front', 'type': 'lock', 'name': 'Front', 'module': 'yeelock', 'actions': ['open']}
d.store.set_meta('esp_gateways', json.dumps([
    {'id': OLD, 'name': 'GW-Old', 'enabled': True,
     'described': {'at': 1, 'modules': [{'id': 'yeelock', 'name': 'Yeelock locks', 'enabled': False, 'entities': []},
                                        {'id': 'blelr', 'name': 'Bluetooth long range', 'enabled': False, 'entities': []},
                                        {'id': 'ir', 'name': 'Infrared', 'enabled': True, 'entities': []}]},
     'gone': {'yeelock.front': {'name': 'Front', 'type': 'lock', 'module': 'yeelock', 'at': 1, 'module_off': True},
              'blelr.advertisers': {'name': 'Bluetooth 5 advertisers', 'type': 'sensor', 'module': 'blelr', 'at': 1,
                                    'module_off': True},
              'ir.tv': {'name': 'TV-Power', 'type': 'button', 'module': 'ir', 'at': 1, 'module_off': False}}},
    {'id': NEW, 'name': 'GW-New', 'enabled': True,
     'described': {'at': 2, 'modules': [{'id': 'yeelock', 'name': 'Yeelock locks', 'enabled': True, 'entities': [lock]}]}}]))
old_id, new_id = 'esp:%s:yeelock.front' % OLD, 'esp:%s:yeelock.front' % NEW
for did, name in ((old_id, 'Front'), (new_id, 'Front'), ('esp:%s:blelr.advertisers' % OLD, 'Bluetooth 5 advertisers'),
                  ('esp:%s:ir.tv' % OLD, 'TV-Power')):
    d.store.upsert_device({'id': did, 'name': name, 'source': 'esp', 'kind': None, 'exposes': {}})
d.store.add_event('device', 'opened last week', 'info', old_id)
d.store.add_event('device', 'opened today', 'info', new_id)
d.store.flush()

print('the dashboard: no card for what is switched off on purpose')
ents = {e['id']: e for e in d.esp_dashboard()['entities']}
check(old_id not in ents and 'esp:%s:blelr.advertisers' % OLD not in ents, 'module off: no card: %r' % sorted(ents))
check(('esp:%s:ir.tv' % OLD) in ents and ents['esp:%s:ir.tv' % OLD].get('gone'), 'gone by itself: still its card')
check(new_id in ents, 'the lock on the new gateway: its card')
g = next(x for x in d.esp_dashboard()['gateways'] if x['id'] == OLD)
check(g['kept_off'] == 2, 'the old gateway still counts what it keeps: %r' % g['kept_off'])

print('the desktop app\'s offline list: not what is switched off on purpose')
d._esp_mark_gone(d.esp_row(OLD))
rows = [(x['name'], x.get('via')) for x in d._ntf_topic_offline().get('devices') or []]
check(('Bluetooth 5 advertisers', 'GW-Old') not in rows and ('Front', 'GW-Old') not in rows, 'module off: not offline: %r' % rows)
check(('TV-Power', 'GW-Old') in rows, 'gone by itself: offline: %r' % rows)
o = d.notifier_overview()
off = [x.get('name') for x in (o.get('offline') or {}).get('list') or o.get('offline_list') or []] if isinstance(o, dict) else []
check('Bluetooth 5 advertisers' not in str(o), 'the tray does not count it either')

print('the moved lock: folded into the new gateway\'s, with its history')
n = d._esp_fold_moved()
d.store.flush()
check(n == 1, 'one folded: %r' % n)
row = d.esp_row(OLD)
check('yeelock.front' not in (row.get('gone') or {}), 'the old gateway no longer keeps it: %r' % row.get('gone'))
check('blelr.advertisers' in row['gone'] and 'ir.tv' in row['gone'], 'what moved nowhere is kept: %r' % row['gone'])
check(d.store.device(old_id) is None or d.store.device(old_id).get('removed'), 'the old record is gone')
evs = [r[0] for r in d.store.db.execute('SELECT detail FROM events WHERE device=?', (new_id,)).fetchall()]
check(any('opened last week' in m for m in evs) and any('opened today' in m for m in evs), 'its history moved: %r' % evs)
check(any('moved from ESP32 gateway GW-Old to GW-New' in m for m in evs), 'the move is said: %r' % evs)
check(d._esp_fold_moved() == 0, 'again: nothing to fold')

print('a lock the new gateway does not use is not folded')
rows = d.esp_rows()
rows[0]['gone']['yeelock.back'] = {'name': 'Back', 'type': 'lock', 'module': 'yeelock', 'at': 1, 'module_off': True}
rows[1]['use'] = {'yeelock.front': False}
d._esp_put(rows)
check(d._esp_fold_moved() == 0 and 'yeelock.back' in d.esp_row(OLD)['gone'], 'not used there: kept')

print('only a lock, under the same name: two gateways may each have an led.status')
rows = d.esp_rows()
led = {'id': 'led.status', 'type': 'light', 'name': 'Status LED', 'module': 'led'}
rows[1]['described']['modules'].append({'id': 'led', 'name': 'Status LED', 'enabled': True, 'entities': [led]})
rows[0]['gone']['led.status'] = {'name': 'Status LED', 'type': 'light', 'module': 'led', 'at': 1, 'module_off': True}
rows[0]['gone']['yeelock.side'] = {'name': 'Side', 'type': 'lock', 'module': 'yeelock', 'at': 1, 'module_off': True}
rows[1]['described']['modules'][0]['entities'].append({'id': 'yeelock.side', 'type': 'lock', 'name': 'Garage', 'module': 'yeelock'})
d._esp_put(rows)
for did in ('esp:%s:led.status' % OLD, 'esp:%s:led.status' % NEW, 'esp:%s:yeelock.side' % OLD, 'esp:%s:yeelock.side' % NEW):
    d.store.upsert_device({'id': did, 'name': did, 'source': 'esp', 'kind': None, 'exposes': {}})
check(d._esp_fold_moved() == 0 and 'led.status' in d.esp_row(OLD)['gone'] and 'yeelock.side' in d.esp_row(OLD)['gone'],
      'not a lock, or another name: kept apart: %r' % sorted(d.esp_row(OLD)['gone']))

src = (HERE / 'zigmon.py').read_text()
check(src.count('self._esp_fold_moved()') >= 2, 'folded when a gateway describes itself and when its use changes')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
