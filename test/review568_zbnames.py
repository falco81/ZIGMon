"""(5.68, esp32 PROTOCOL.md 21) The house's Zigbee names to a gateway whose radio routes Zigbee, for its router's map.

  * every Zigbee device by its IEEE address and its name (the alias first), sorted, at most 256; other devices never;
  * sent only to a gateway whose hello says zigbee_names and radio_modes; again when the list changes, after the gateway
    restarts and every hour - never more often than every 30 s; a 404/405 remembered;
  * the firmware's own parts: tests/test_main.cpp (normEui), the page's map (a screenshot test of the web UI).

    python3 test/review568_zbnames.py < /dev/null

No ports. Every name here is made up.
"""
import json
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-zbnames-'))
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
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
try:
    d = zigmon.Daemon()
    for ident, name, alias, kind in (('0x00158d0001a2b3c4', 'PIR-Chodba', None, 'EndDevice'),
                                     ('0x00124b00abcdef01', 'Kitchen plug', 'Kuchyň zásuvka', 'Router'),
                                     ('0x0000000000000000', 'Coordinator', None, 'Coordinator')):
        d.store.upsert_device({'id': ident, 'name': name, 'source': 'zigbee', 'kind': kind})
        if alias:
            d.store.set_alias(ident, alias) if hasattr(d.store, 'set_alias') else d.store.upsert_device(
                {'id': ident, 'name': name, 'alias': alias, 'source': 'zigbee', 'kind': kind})
    d.store.upsert_device({'id': 'plug:Boiler', 'name': 'Boiler', 'source': 'plug'})
    d.store.upsert_device({'id': 'not-an-ieee', 'name': 'Odd', 'source': 'zigbee'})

    print('the names: every Zigbee device by its IEEE address, sorted; nothing else')
    p = d.esp_zbnames_payload()
    names = [x['name'] for x in p]
    check(len(p) == 3 and 'Boiler' not in names and 'Odd' not in names, 'the list: %r' % p)
    check(names == sorted(names, key=str.lower), 'sorted: %r' % names)
    k = next((x for x in p if x['ieee'] == '0x00124b00abcdef01'), {})
    check(k.get('name') == 'Kuchyň zásuvka' and k.get('type') == 'router', 'the alias first, its type: %r' % k)

    print('sent to a gateway that takes it; again only when it changed, after a restart or an hour')
    calls = []
    d._esp_call = lambda r, method, path, body=None, **kw: (calls.append((path, body)) or (200, {'ok': True, 'kept': 3}))
    row = {'id': 'a1b2c3d4e5f6', 'name': 'Stick', 'boot': 'b1', 'hello': {'zigbee_names': 1, 'radio_modes': True}}
    rt = d._esp_rt_of(row['id'])
    t0 = time.time()
    check(d._esp_zbnames_push(row, rt, t0) and calls[-1][0] == '/zigbee-names' and len(calls[-1][1]['devices']) == 3, 'sent: %r' % calls)
    check(not d._esp_zbnames_push(row, rt, t0 + 40), 'unchanged: not again')
    d.store.upsert_device({'id': '0x00158d0009999999', 'name': 'Window', 'source': 'zigbee', 'kind': 'EndDevice'})
    check(not d._esp_zbnames_push(row, rt, t0 + 10), 'not more often than every 30 s')
    check(d._esp_zbnames_push(row, rt, t0 + 80) and len(calls[-1][1]['devices']) == 4, 'changed: sent again')
    row['boot'] = 'b2'
    check(d._esp_zbnames_push(row, rt, t0 + 120), 'after a restart: sent again')
    check(d._esp_zbnames_push(row, rt, t0 + 120 + 3700), 'after an hour: sent again')
    n = len(calls)
    for hello in ({'radio_modes': True}, {'zigbee_names': 1}):
        r2 = dict(row, id='a1b2c3d4e5f7', hello=hello)
        check(not d._esp_zbnames_push(r2, d._esp_rt_of(r2['id']), t0) and len(calls) == n, 'not to %r' % hello)

    def nope(r, method, path, body=None, **kw):
        raise zigmon.EspError('http', 'not found', 404)
    d._esp_call = nope
    r3 = dict(row, id='a1b2c3d4e5f8')
    rt3 = d._esp_rt_of(r3['id'])
    d._esp_zbnames_push(r3, rt3, t0)
    check(rt3.get('zbnames_api') is False, 'a 404 remembered')
    check(d._esp_hello_clean({'zigbee_names': 1}).get('zigbee_names') == 1, 'hello keeps zigbee_names')
finally:
    shutil.rmtree(W, ignore_errors=True)

print()
print('review568_zbnames: %s' % ('all passed' if not bad else '%d failed' % len(bad)))
os._exit(1 if bad else 0)
