"""(5.82.2) A device Zigbee2MQTT deleted long ago came back on the Devices page as "never reported" after a restart.

The broker keeps an availability message for it. Right after a restart that message can arrive while the bridge's
device list is being taken in - after the list has dropped the "name:" records it does not know. A report waited for
the list (5.53); an availability did not: it was adopted at once and stayed. Now it waits too, and once the list is in,
a name the list does not have is refused.

    python3 test/review5822_availability_ghost.py < /dev/null

No ports. Every name and address here is made up.
"""
import shutil
import sys
import tempfile
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-avghost-'))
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
PIR = '0x00158d0000a00011'
BRIDGE = [{'ieee_address': PIR, 'friendly_name': 'PIR-Hall', 'type': 'EndDevice', 'network_address': 0x1A2B,
           'definition': {'model': 'M1', 'vendor': 'V1', 'exposes': []}}]
try:
    d = zigmon.Daemon()
    print('a restart: the list is being taken in, its ghosts already dropped')
    d.bridge.pop('devices_at', None)
    d._devices_idle = threading.Event()             # cleared: the list is in hand
    d.sync_devices(BRIDGE)
    d.handle_zigbee('Router-Long-Gone/availability', b'{"state":"online"}')
    d.handle_zigbee('PIR-Hall/availability', b'{"state":"online"}')
    check(d.store.device('name:Router-Long-Gone') is None, 'an availability while the list is in hand waits')
    print('the list is in')
    d.bridge['devices_at'] = 1
    d._devices_idle.set()
    d._replay_parked()
    check(d.store.device('name:Router-Long-Gone') is None,
          'a name the list does not have is refused, not a "never reported" device')
    check(not [r for r in d.store.devices() if str(r['id']).startswith('name:')], 'no "name:" record at all')
    check(any('Router-Long-Gone' in m and 'does not have that device' in m for m in logged), 'the kept topic is named in the log')
    check((d.live.get(PIR) or {}).get('availability') == 'online', 'a listed device\'s availability still lands')
    print('before any list: an availability is still taken (a device paired while the daemon was down)')
    d2_name = 'Plug-New'
    d.bridge.pop('devices_at', None)
    d.handle_zigbee(d2_name + '/availability', b'{"state":"online"}')
    check(d.store.device('name:' + d2_name) is not None, 'no list in hand: adopted as before')
finally:
    shutil.rmtree(W, ignore_errors=True)

print('review5822 availability ghost: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
