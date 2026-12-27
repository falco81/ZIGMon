#!/usr/bin/env python3
"""A fake `bluetoothctl` for test/review593_pizero_audio.py and test/review5931_pi_bt_devices.py: devices nearby (a
speaker, a phone, a headset that sends no name, an LE device with a changing address), their state (paired, trusted,
connected) kept in $FAKE_BT_STATE, every call appended to $FAKE_BT_LOG. Made-up names and addresses.

$FAKE_BT_SCAN_S: "scan on" lasts this long (RSSI is in "info" only while it runs, as BlueZ drops it after a discovery);
a file $FAKE_BT_STATE.slowlist holding seconds: every "devices" list takes that long (a busy chip); .slowinfo the same
for every "info"."""
import json
import os
import sys
import time

STATE = os.environ['FAKE_BT_STATE']
LOG = os.environ.get('FAKE_BT_LOG')
DEVS = {'AA:BB:CC:11:22:33': {'name': 'Kitchen Speaker', 'class': '0x00240414', 'icon': 'audio-card', 'rssi': -58},
        '11:22:33:44:55:66': {'name': 'Somebody Phone', 'class': '0x005a020c', 'icon': 'phone', 'rssi': -58},
        # a classic headset whose name never came (BlueZ heard its class): RSSI only while the discovery runs
        'CC:DD:EE:00:00:01': {'name': '', 'class': '0x00240404', 'icon': 'audio-headset', 'rssi': -71, 'scan_rssi': True},
        # an LE device with a random address (a phone's changing one): no name, no class
        '5A:6B:7C:8D:9E:AF': {'name': '', 'random': True, 'rssi': -80, 'scan_rssi': True}}
args = sys.argv[1:]
if LOG:
    with open(LOG, 'a') as f:
        f.write(json.dumps(args) + '\n')
try:
    st = json.load(open(STATE))
except (OSError, ValueError):
    st = {'paired': [], 'connected': [], 'seen': False}
st.setdefault('trusted', [])
st.setdefault('scanning', False)
while args and args[0] in ('--timeout', '--agent'):
    args = args[2:]
cmd = args[0] if args else ''
if os.environ.get('FAKE_BT_SLOW') and cmd in ('devices', 'paired-devices', 'info', 'show'):   # a slow BlueZ
    time.sleep(float(os.environ['FAKE_BT_SLOW']))
if cmd == 'devices' and os.path.exists(STATE + '.slowlist'):
    time.sleep(float(open(STATE + '.slowlist').read().strip() or 0))
if cmd == 'info' and os.path.exists(STATE + '.slowinfo'):
    time.sleep(float(open(STATE + '.slowinfo').read().strip() or 0))
mac = args[1].upper() if len(args) > 1 else ''


def save():
    json.dump(st, open(STATE, 'w'))


if cmd == 'show':
    print('Controller B8:27:EB:00:00:01 (public)\n\tName: zigmon-pi\n\tPowered: yes')
elif cmd == 'power':
    print('Changing power on succeeded')
elif cmd == 'scan':
    if len(args) > 1 and args[1] == 'off':
        st['scanning'] = False
        save()
        print('Discovery stopped')
    else:
        st['seen'] = True
        st['scanning'] = True
        save()
        for m, d in DEVS.items():
            print('[NEW] Device %s %s' % (m, d['name'] or m.replace(':', '-')))
        time.sleep(float(os.environ.get('FAKE_BT_SCAN_S') or 0))
        st = json.load(open(STATE))
        st['scanning'] = False
        save()
elif cmd == 'devices':
    which = args[1] if len(args) > 1 else ''
    for m, d in DEVS.items():
        if which == 'Paired' and m not in st['paired']:
            continue
        if which == 'Trusted' and m not in st['trusted']:
            continue
        if not which and not st['seen'] and m not in st['paired']:
            continue
        print('Device %s %s' % (m, d['name'] or m.replace(':', '-')))
elif cmd == 'info':
    if mac not in DEVS:
        print('Device %s not available' % mac)
        sys.exit(1)
    d = DEVS[mac]
    lines = ['Device %s (%s)' % (mac, 'random' if d.get('random') else 'public')]
    if d['name']:
        lines.append('\tName: %s' % d['name'])
    lines.append('\tAlias: %s' % (d['name'] or mac.replace(':', '-')))
    if d.get('class'):
        lines.append('\tClass: %s' % d['class'])
    if d.get('icon'):
        lines.append('\tIcon: %s' % d['icon'])
    lines.append('\tPaired: %s' % ('yes' if mac in st['paired'] else 'no'))
    lines.append('\tTrusted: %s' % ('yes' if mac in st['trusted'] else 'no'))
    lines.append('\tConnected: %s' % ('yes' if mac in st['connected'] else 'no'))
    if not d.get('scan_rssi') or st['scanning']:
        lines.append('\tRSSI: 0x%08x (%d)' % (d['rssi'] & 0xffffffff, d['rssi']) if d.get('scan_rssi') else '\tRSSI: %d' % d['rssi'])
    if mac in st['connected'] and d.get('icon') == 'audio-card':
        lines.append('\tBattery Percentage: 0x50 (80)')
    print('\n'.join(lines))
elif cmd == 'pair':
    if mac in DEVS:
        st['paired'] = sorted(set(st['paired'] + [mac]))
        save()
        print('Attempting to pair with %s\nPairing successful' % mac)
    else:
        print('Failed to pair')
        sys.exit(1)
elif cmd == 'trust':
    st['trusted'] = sorted(set(st['trusted'] + [mac]))
    save()
    print('Changing %s trust succeeded' % mac)
elif cmd == 'connect':
    if mac in st['paired'] and not st.get('off', {}).get(mac):
        st['connected'] = sorted(set(st['connected'] + [mac]))
        save()
        print('Connection successful')
    else:
        print('Failed to connect: org.bluez.Error.Failed br-connection-page-timeout')
        sys.exit(1)
elif cmd == 'disconnect':
    st['connected'] = [m for m in st['connected'] if m != mac]
    save()
    print('Successful disconnected')
elif cmd == 'remove':
    st['paired'] = [m for m in st['paired'] if m != mac]
    st['connected'] = [m for m in st['connected'] if m != mac]
    st['trusted'] = [m for m in st['trusted'] if m != mac]
    save()
    print('Device has been removed')
else:
    sys.exit(2)
