#!/usr/bin/env python3
"""(5.78.1) The Sensors page: no OFFLINE card for a gateway's thing kept while its module is switched off there, and a
lock moved to another gateway folded without a "Detect again".

5.78.0 hid them from the gateway dashboard and the desktop app, but the Sensors page draws every device of the store
(status()['devices']): the old gateway's locks and "Bluetooth 5 advertisers" still stood there as OFFLINE cards, and
a moved lock was folded only when a gateway described itself again or its use changed. Now status() leaves them out,
and folds moved locks by itself (at most once a minute).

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
W = Path(tempfile.mkdtemp(prefix='zigmon-espcards-'))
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


print('the Sensors page: no card for what is switched off on purpose')
st = d.status()
ids = {x['id'] for x in st['devices']}
check('esp:%s:blelr.advertisers' % OLD not in ids, 'Bluetooth 5 advertisers (module off): no card')
check(old_id not in ids, 'the moved lock: no second card: %r' % sorted(i for i in ids if i.startswith('esp:')))
check(new_id in ids, 'the lock on the new gateway: its card')
check(('esp:%s:ir.tv' % OLD) in ids, 'taken away by itself (not module off): still its card, offline until removed')

print('the moved lock: folded by status() itself, no Detect again needed')
row = d.esp_row(OLD)
check('yeelock.front' not in (row.get('gone') or {}), 'folded: %r' % sorted(row.get('gone') or {}))
check('blelr.advertisers' in row['gone'], 'what moved nowhere is still kept (Remove in the gateway window)')
evs = [r[0] for r in d.store.db.execute('SELECT detail FROM events WHERE device=?', (new_id,)).fetchall()]
check(any('opened last week' in m for m in evs), 'its history moved: %r' % evs)
d.status()
check(sum(1 for r in d.store.db.execute("SELECT detail FROM events WHERE detail LIKE '%moved from ESP32 gateway%'")) == 1,
      'folding again is no new event')

print('switched on again: its card comes back')
rows = d.esp_rows()
rows[0]['gone']['blelr.advertisers']['module_off'] = False
d._esp_put(rows)
check('esp:%s:blelr.advertisers' % OLD in {x['id'] for x in d.status()['devices']}, 'not module off: its card')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
