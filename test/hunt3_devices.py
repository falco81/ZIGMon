"""Bug hunt round 3: the device layer - Zigbee2MQTT topics and records, the device list, energy and history.

  * a friendly name with a slash in it ("Kitchen/Lamp" - Zigbee2MQTT allows it) is that device: its reports were taken
    for device "Kitchen" with a sub-topic "Lamp" and thrown away, and its availability was never heard;
  * a name shared by a device that has left and the one that replaced it means the one still here: the rules, the
    charts and the room settings naming it went to the dead one;
  * a Zigbee2MQTT group's state (published under the group's name) is not a ghost device: it was warned about,
    listed with the ghosts and its topic wiped by "clear ghosts".

    PYTHONNOUSERSITE=1 python3 test/hunt3_devices.py < /dev/null

No ports. Every name and address here is made up.
"""
import json
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-hunt3-'))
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
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'token_file': str(W / 'token'), 'pin': '', 'sensors': [],
                      'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'), 'weather': False})
LAMP = '0x00158d0000b00001'
KITCHEN = '0x00158d0000b00002'
OLD = '0x00158d0000b0dead'
NEW = '0x00158d0000b0beef'


def dev(ieee, name, prop='state'):
    return {'ieee_address': ieee, 'friendly_name': name, 'type': 'Router',
            'definition': {'model': 'M', 'vendor': 'V', 'exposes': [{'type': 'binary', 'property': prop}]}}


try:
    d = zigmon.Daemon()
    d.notify = lambda *a, **k: None
    d.sync_devices([dev(LAMP, 'Kitchen/Lamp'), dev(KITCHEN, 'Kitchen')])
    d.bridge['devices_at'] = int(time.time())

    print('a friendly name with a slash in it')
    d.handle_zigbee('Kitchen/Lamp', json.dumps({'state': 'ON', 'linkquality': 90}).encode())
    got = (d.live.get(LAMP) or {}).get('payload') or {}
    check(got.get('state') == 'ON', 'the report of "Kitchen/Lamp" was not recorded: %r' % got)
    check(not (d.live.get(KITCHEN) or {}).get('payload'), 'it was not filed under "Kitchen"')
    d.handle_zigbee('Kitchen/Lamp/availability', json.dumps({'state': 'offline'}).encode())
    check((d.live.get(LAMP) or {}).get('availability') == 'offline', 'its availability was not heard')
    d.handle_zigbee('Kitchen/availability', json.dumps({'state': 'online'}).encode())
    check((d.live.get(KITCHEN) or {}).get('availability') == 'online', '"Kitchen" itself still heard')
    d.handle_zigbee('Kitchen', json.dumps({'state': 'OFF'}).encode())
    check(((d.live.get(KITCHEN) or {}).get('payload') or {}).get('state') == 'OFF', '"Kitchen" report heard')
    check(((d.live.get(LAMP) or {}).get('payload') or {}).get('state') == 'ON', 'the lamp left alone')
    check(not [x for x in d.store.devices(include_removed=True) if x['id'].startswith('name:')],
          'no placeholder made for any of it')

    print('a dead sensor replaced by a new one under the same name')
    d.sync_devices([dev(LAMP, 'Kitchen/Lamp'), dev(KITCHEN, 'Kitchen'), dev(OLD, 'PIR Hall', 'occupancy')])
    d.sync_devices([dev(LAMP, 'Kitchen/Lamp'), dev(KITCHEN, 'Kitchen')])      # it left
    d.sync_devices([dev(LAMP, 'Kitchen/Lamp'), dev(KITCHEN, 'Kitchen'), dev(NEW, 'PIR Hall', 'occupancy')])
    check(d.store.device(OLD).get('removed'), 'the old one is kept as removed')
    check(d.store.resolve('PIR Hall') == NEW, 'the name means the device still here: %r' % d.store.resolve('PIR Hall'))
    check(d.store.resolve('pir hall') == NEW, '...in any case')
    check(d.store.resolve(OLD) == OLD, 'the old one by its address still')

    print('a Zigbee2MQTT group')
    d.handle_zigbee('Living lights', json.dumps({'state': 'ON'}).encode())        # before the groups are known
    d.handle_zigbee('bridge/groups', json.dumps([{'id': 1, 'friendly_name': 'Living lights', 'members': []}]).encode())
    d.handle_zigbee('Living lights', json.dumps({'state': 'OFF'}).encode())
    d.handle_zigbee('Living lights/availability', json.dumps({'state': 'online'}).encode())
    check(not [t for t in d.ghost_topics() if 'Living lights' in t], 'a group listed as a ghost: %r' % d.ghost_topics())
    d.handle_zigbee('Gone sensor', json.dumps({'temperature': 20}).encode())
    check(d.ghost_topics() == ['zigbee2mqtt/Gone sensor'], 'a real ghost still is one: %r' % d.ghost_topics())
finally:
    shutil.rmtree(str(W), ignore_errors=True)

if bad:
    print('FAILED: %d' % len(bad))
    sys.exit(1)
print('all good')
