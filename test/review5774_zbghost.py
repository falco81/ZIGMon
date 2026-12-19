"""(5.77.4) A Zigbee "device" that is not there: after a server restart the Devices page showed a device named by an
IEEE address ("never reported") that Zigbee2MQTT does not have.

A message under a topic arrived before the bridge's device list (the broker replaying a retained one, or a topic under
an address) and was filed under a "name:" placeholder. When the list came, a placeholder whose name the list did not
know stayed - for good. Now, when the list comes:
  * a placeholder under the coordinator's address goes to the coordinator (or away);
  * a placeholder under a listed device's address goes to that device;
  * any other placeholder is dropped (logged);
and before the list, a topic under a known device's address is that device, not a new placeholder.

    python3 test/review5774_zbghost.py < /dev/null

No ports. Every name and address here is made up.
"""
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-zbghost-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

logged = []
zigmon.log = lambda m, *a, **k: logged.append(str(m))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
COORD = '0x00124b0000c00009'
PIR = '0x00158d0000a00011'
GHOST = '0x00158d0000a0dead'
BRIDGE = [
    {'ieee_address': COORD, 'friendly_name': 'Coordinator', 'type': 'Coordinator', 'network_address': 0},
    {'ieee_address': PIR, 'friendly_name': 'PIR-Hall', 'type': 'EndDevice', 'network_address': 0x1A2B,
     'definition': {'model': 'M1', 'vendor': 'V1', 'exposes': []}},
]
try:
    d = zigmon.Daemon()
    d.sync_devices(BRIDGE)
    check(d.store.device(PIR) is not None, 'the listed device is there')

    print('after a restart, before the list: messages under three names nobody has listed yet')
    d.bridge.pop('devices_at', None)
    ids = {n: d.adopt_unknown(n) for n in (GHOST, 'name-gone', COORD)}
    print('  ... and one under a listed device\'s address: that device')
    check(d.adopt_unknown(PIR) == PIR, 'a topic under a known address is that device: %r' % d.adopt_unknown(PIR))
    check(d.store.device('name:' + PIR) is None, 'no placeholder for it')
    for n in (GHOST, 'name-gone', COORD):
        check(ids[n] == 'name:' + n and d.store.device('name:' + n) is not None, 'a placeholder for %s' % n)
    d.store.add_event('device', 'seen before the list', 'info', 'name:' + GHOST)

    print('the list comes: no placeholder stays')
    d.bridge['devices_at'] = 1
    d.sync_devices(BRIDGE)
    d.store.flush()
    left = [x['id'] for x in d.store.devices(include_removed=True) if x['id'].startswith('name:')]
    check(not left, 'placeholders left: %r' % left)
    check(not d.store.db.execute("SELECT 1 FROM events WHERE device=?", ('name:' + GHOST,)).fetchall(),
          'the ghost\'s rows are gone too')
    shown = [x['id'] for x in d.store.devices()]
    check(GHOST not in shown and 'name:' + GHOST not in shown, 'not on the Devices page: %r' % shown)
    check(any('dropped "%s"' % GHOST in m for m in logged), 'the drop is logged')
    check(d.names.get(GHOST) is None and d.names.get('name-gone') is None, 'their names forgotten')

    print('a placeholder under a listed device\'s address goes to that device')
    d.store.upsert_device({'id': 'name:' + PIR, 'name': PIR, 'source': 'zigbee', 'kind': None, 'exposes': {}})
    d.store.add_event('device', 'a report under its address', 'info', 'name:' + PIR)
    d.store.flush()
    n_before = len(d.store.db.execute('SELECT 1 FROM events WHERE device=?', (PIR,)).fetchall())
    d.sync_devices(BRIDGE)
    d.store.flush()
    n_after = len(d.store.db.execute('SELECT 1 FROM events WHERE device=?', (PIR,)).fetchall())
    check(d.store.device('name:' + PIR) is None and n_after == n_before + 1, 'moved: %d -> %d' % (n_before, n_after))
    check(d.store.device(PIR) is not None, 'the device stays')

    print('the list again: nothing touched')
    d.store.flush()
    n_ev = len(d.store.db.execute('SELECT 1 FROM events').fetchall())
    d.sync_devices(BRIDGE)
    d.store.flush()
    check(len(d.store.db.execute('SELECT 1 FROM events').fetchall()) == n_ev, 'nothing stray: nothing touched')
finally:
    shutil.rmtree(W, ignore_errors=True)

print('all good' if not bad else '%d failed' % len(bad))
sys.exit(1 if bad else 0)
