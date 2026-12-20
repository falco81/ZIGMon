"""(5.77, firmware 1.5.4) The Zigbee monitor and ZIGMon: names by the short address, the coordinator's stray records,
and two firmware bugs found on a real gateway.

  * ZIGMon sends each Zigbee device's short address ("nwk", from Zigbee2MQTT's network_address) with its name, and the
    coordinator too (nwk 0): the monitor names a device before it hears its IEEE address (PROTOCOL.md 21);
  * what was recorded under the coordinator's name (a report before the bridge's list, after a restart) or under its
    IEEE address goes to the coordinator's record - or away - when the list comes: it stayed as a "gone" device in the
    leftovers after every upgrade;
  * the firmware: no `cond ? "literal" : buffer` into a JSON value where the buffer has the literal's size (ArduinoJson
    then keeps a pointer to a dead stack buffer: the monitor listed every device as "Device ???"), and the "network open
    for joining" entity is told again when the radio comes back (it stayed "offline" in ZIGMon).
  The firmware's own logic: esp32/tests (test_zbmon.cpp: the detail heard of a device; test_main.cpp: the pairing by
  short address, the submodules that cannot run together).

    python3 test/review577_zbmon.py < /dev/null

No ports. Every name and address here is made up.
"""
import os
import re
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-zbmon577-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


# ---- the firmware, read ----------------------------------------------------------------------------------------------
FW = HERE / 'esp32' / 'ZigmonGateway'
print('firmware: no ternary of a literal and a same-sized buffer into a JSON value')
lit_tern = re.compile(r'\]\s*=\s*[^;?]*\?\s*(?:"([^"\\]*)"\s*:\s*([A-Za-z_]\w*)|([A-Za-z_]\w*)\s*:\s*"([^"\\]*)")\s*;')
hits = []
for f in sorted(list(FW.glob('*.cpp')) + list(FW.glob('*.h'))):
    src = f.read_text(encoding='utf-8', errors='replace')
    for m in lit_tern.finditer(src):
        lit = m.group(1) if m.group(1) is not None else m.group(4)
        var = m.group(2) or m.group(3)
        for d in re.finditer(r'\bchar\s+(?:[A-Za-z_]\w*\[\d+\]\s*,\s*)*' + re.escape(var) + r'\[(\d+)\]', src):
            if int(d.group(1)) == len(lit.encode('utf-8')) + 1:
                hits.append('%s: %s' % (f.name, m.group(0).strip()))
check(not hits, 'a literal and a buffer of its size in a ternary (kept by pointer): %r' % hits)
zb = (FW / 'mod_zbmon.cpp').read_text(encoding='utf-8')
check('uint8_t permit = ' in zb and 'uint8_t permitSent_' in zb,
      'the "open for joining" entity: told again when whether it can be told changes, not only its value')

# ---- ZIGMon ----------------------------------------------------------------------------------------------------------
sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [], 'plugs': [],
                      'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
COORD = '0x00124b0000c00001'
BRIDGE = [
    {'ieee_address': COORD, 'friendly_name': 'Coordinator', 'type': 'Coordinator', 'network_address': 0},
    {'ieee_address': '0x00158d0000a00001', 'friendly_name': 'PIR-Hall', 'type': 'EndDevice', 'network_address': 0x1A2B,
     'definition': {'model': 'M1', 'vendor': 'V1', 'exposes': []}},
    {'ieee_address': '0x00158d0000a00002', 'friendly_name': 'Plug-Desk', 'type': 'Router', 'network_address': 0x3C4D,
     'definition': {'model': 'M2', 'vendor': 'V2', 'exposes': []}},
    {'ieee_address': '0x00158d0000a00003', 'friendly_name': 'Odd', 'type': 'EndDevice', 'network_address': 'x'},
]
try:
    d = zigmon.Daemon()

    # (5.78.1) the alert band's kinds that are off by default (a new Zigbee device, interference) switched on: what is
    # checked here is how the radio's alerts are raised and taken away, not which kinds the band shows
    d.set_alert_band({k[0]: True for k in d.ALERT_BAND})

    def leftovers():
        d.store.flush()
        return {x['device']: x['rows'] for x in d.store.stale_data()['devices']}

    print('the coordinator\'s strays: folded away when the bridge lists it (no coordinator record: dropped)')
    now = int(time.time())
    d.store.upsert_device({'id': 'name:Coordinator', 'name': 'Coordinator', 'source': 'zigbee', 'kind': None, 'exposes': {}})
    d.store.add_event('device', 'seen before the list', 'info', 'name:Coordinator')
    d.store.add_event('device', 'announced itself', 'info', COORD)
    d.store.add_event('device', 'announced itself', 'info', COORD)
    d.store.mark_removed('name:Coordinator')       # what 5.76 did with it
    lo = leftovers()
    check(lo.get('name:Coordinator') == 1 and lo.get(COORD) == 2, 'before: two leftovers: %r' % lo)
    d.sync_devices(BRIDGE)
    lo = leftovers()
    check('name:Coordinator' not in lo and COORD not in lo, 'after the list: no leftover of the coordinator: %r' % lo)
    check(d.store.device('name:Coordinator') is None, 'its placeholder record is gone')
    check(d.names.get('Coordinator') == 'gw:coordinator', 'its name points at the coordinator\'s record')

    print('... and with a coordinator record: moved onto it')
    d.store.upsert_device({'id': 'gw:coordinator', 'name': 'Coordinator', 'source': 'gateway'})
    d.store.add_event('device', 'announced itself', 'info', COORD)
    d.store.upsert_device({'id': 'name:Coordinator', 'name': 'Coordinator', 'source': 'zigbee', 'kind': None, 'exposes': {}})
    d.store.add_event('device', 'a report before the list', 'info', 'name:Coordinator')
    d.store.flush()
    before = len(d.store.db.execute("SELECT 1 FROM events WHERE device='gw:coordinator'").fetchall())
    d.sync_devices(BRIDGE)
    d.store.flush()
    after = len(d.store.db.execute("SELECT 1 FROM events WHERE device='gw:coordinator'").fetchall())
    lo = leftovers()
    check(after == before + 2 and 'name:Coordinator' not in lo and COORD not in lo, 'moved: %d -> %d, %r' % (before, after, lo))
    d.store.flush()
    n_ev = len(d.store.db.execute('SELECT 1 FROM events').fetchall())
    d.sync_devices(BRIDGE)                          # nothing stray: nothing done (the list comes on every reconnect)
    d.store.flush()
    check(len(d.store.db.execute('SELECT 1 FROM events').fetchall()) == n_ev, 'nothing stray: nothing touched')

    print('the names to the gateways: each device\'s short address, the coordinator too')
    p = {x['ieee']: x for x in d.esp_zbnames_payload()}
    check(p.get('0x00158d0000a00001', {}).get('nwk') == 0x1A2B and p.get('0x00158d0000a00002', {}).get('nwk') == 0x3C4D,
          'nwk: %r' % p)
    check('nwk' not in p.get('0x00158d0000a00003', {'nwk': 1}), 'no number from the bridge: no nwk: %r' % p.get('0x00158d0000a00003'))
    c = p.get(COORD, {})
    check(c.get('type') == 'coordinator' and c.get('nwk') == 0 and c.get('name') == 'Coordinator', 'the coordinator: %r' % c)
    check(all(set(x) <= {'ieee', 'name', 'type', 'nwk'} for x in p.values()), 'names, types and addresses only: %r' % p)
    names = [x['name'] for x in d.esp_zbnames_payload()]
    check(names == sorted(names, key=str.lower), 'still sorted: %r' % names)

    print('the EFR32 radio\'s jamming and interference: kinds of their own (not the Wi-Fi sniffers\' "jamming")')
    said = []
    d.notifier_alert = lambda a: said.append(a)
    row = {'id': 'a1b2c3d4e5f6', 'name': 'Stick'}
    d._esp_radio_alert(row, {'entity': 'rfguard.jamming', 'what': 'alarm', 'kind': 'jamming', 'on': True, 'state': {}})
    d._esp_radio_alert(row, {'entity': 'rfguard.interference', 'what': 'alarm', 'kind': 'interference', 'on': True, 'state': {}})
    kinds = sorted(a.get('kind') for a in d.active_alerts() if str(a.get('text', '')).startswith('Stick: '))
    check(kinds == ['rf_jamming', 'zigbee_interference'], 'their kinds: %r' % kinds)
    check(d.NOTIFIER_ALERT_TITLES.get('rf_jamming') and d.NOTIFIER_ALERT_TITLES.get('zigbee_interference'), 'titled for the desktop apps')
    d.store.set_meta('active_alerts', __import__('json').dumps(d.active_alerts() + [
        {'id': 'abcd0001', 'ts': 1, 'text': 'Stick: 2.4 GHz jamming (5.76)', 'kind': 'jamming'}]))
    d._esp_radio_alert(row, {'entity': 'rfguard.jamming', 'what': 'alarm', 'kind': 'jamming', 'on': False, 'state': {}})
    left = sorted(a.get('kind') for a in d.active_alerts() if str(a.get('text', '')).startswith('Stick: '))
    check(left == ['zigbee_interference'], 'the jamming over: its alert goes, one raised by 5.76 too: %r' % left)

    print('"a Zigbee device not seen before" of a device ZIGMon has: not raised, and the standing ones go')
    d.store.upsert_device({'id': '0xc02cedfffe2c7248', 'name': 'Temp-X', 'source': 'zigbee', 'kind': 'EndDevice'})
    d.store.set_meta('active_alerts', __import__('json').dumps([
        {'id': 'aa000001', 'ts': 1, 'kind': 'zigbee_new_device', 'text': 'Stick: A device not seen before: c0:2c:ed:ff:fe:2c:72:48 (0x9719) on PAN 0x9df3'},
        {'id': 'aa000002', 'ts': 2, 'kind': 'zigbee_new_device', 'text': 'Stick: A device not seen before: 00:11:22:33:44:55:66:77 (0x1111) on PAN 0x9df3'},
        {'id': 'aa000003', 'ts': 3, 'kind': 'evil_twin', 'text': 'Wi-Fi: c0:2c:ed:ff:fe:2c:72:48 somewhere'}]))
    d.sync_devices(BRIDGE + [{'ieee_address': '0xc02cedfffe2c7248', 'friendly_name': 'Temp-X', 'type': 'EndDevice',
                              'network_address': 0x9719, 'definition': {'model': 'M', 'vendor': 'V', 'exposes': []}}])
    ids = sorted(a['id'] for a in d.active_alerts())
    check(ids == ['aa000002', 'aa000003'], 'the known device\'s alert gone, a stranger\'s and another kind stay: %r' % ids)
    n = len(d.active_alerts())
    d._esp_radio_alert(row, {'entity': 'zbmon.alert', 'what': 'alert', 'kind': 'new_device',
                             'state': {'attrs': {'text': 'A device not seen before: c0:2c:ed:ff:fe:2c:72:48 (0x9719) on PAN 0x9df3'}}})
    check(len(d.active_alerts()) == n, 'raised again for a device ZIGMon has: no alert')
    d._esp_radio_alert(row, {'entity': 'zbmon.alert', 'what': 'alert', 'kind': 'new_device',
                             'state': {'attrs': {'text': 'A device not seen before: 00:aa:bb:cc:dd:ee:ff:01 (0x2222) on PAN 0x9df3'}}})
    check(len(d.active_alerts()) == n + 1, 'a stranger still raises one')
    c = (getattr(d, 'bridge', {}) or {}).get('coordinator_ieee')
    check(d._zb_ieee_known('x ' + ':'.join(c[2:][i:i + 2] for i in range(0, 16, 2)) + ' y'), 'the coordinator counts as known')
finally:
    shutil.rmtree(W, ignore_errors=True)

print()
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
