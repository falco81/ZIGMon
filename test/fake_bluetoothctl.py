#!/usr/bin/env python3
"""A fake `bluetoothctl` for test/review593_pizero_audio.py: two devices nearby (a speaker and a phone), their state
(paired, connected) kept in $FAKE_BT_STATE, every call appended to $FAKE_BT_LOG. Made-up names and addresses."""
import json
import os
import sys

STATE = os.environ['FAKE_BT_STATE']
LOG = os.environ.get('FAKE_BT_LOG')
DEVS = {'AA:BB:CC:11:22:33': {'name': 'Kitchen Speaker', 'class': '0x00240414'},
        '11:22:33:44:55:66': {'name': 'Somebody Phone', 'class': '0x005a020c'}}
args = sys.argv[1:]
if LOG:
    with open(LOG, 'a') as f:
        f.write(json.dumps(args) + '\n')
try:
    st = json.load(open(STATE))
except (OSError, ValueError):
    st = {'paired': [], 'connected': [], 'seen': False}
while args and args[0] in ('--timeout', '--agent'):
    args = args[2:]
cmd = args[0] if args else ''
if os.environ.get('FAKE_BT_SLOW') and cmd in ('devices', 'paired-devices', 'info', 'show'):   # a slow BlueZ
    import time
    time.sleep(float(os.environ['FAKE_BT_SLOW']))
mac = args[1].upper() if len(args) > 1 else ''


def save():
    json.dump(st, open(STATE, 'w'))


if cmd == 'show':
    print('Controller B8:27:EB:00:00:01 (public)\n\tName: zigmon-pi\n\tPowered: yes')
elif cmd == 'power':
    print('Changing power on succeeded')
elif cmd == 'scan':
    st['seen'] = True
    save()
    for m, d in DEVS.items():
        print('[NEW] Device %s %s' % (m, d['name']))
elif cmd == 'devices':
    for m, d in DEVS.items():
        if (len(args) > 1 and args[1] == 'Paired' and m not in st['paired']) or (len(args) == 1 and not st['seen'] and m not in st['paired']):
            continue
        print('Device %s %s' % (m, d['name']))
elif cmd == 'info':
    if mac not in DEVS:
        print('Device %s not available' % mac)
        sys.exit(1)
    d = DEVS[mac]
    print('Device %s (public)\n\tName: %s\n\tAlias: %s\n\tClass: %s\n\tPaired: %s\n\tTrusted: no\n\tConnected: %s\n\tRSSI: -58' % (
        mac, d['name'], d['name'], d['class'], 'yes' if mac in st['paired'] else 'no', 'yes' if mac in st['connected'] else 'no'))
elif cmd == 'pair':
    if mac in DEVS:
        st['paired'] = sorted(set(st['paired'] + [mac]))
        save()
        print('Attempting to pair with %s\nPairing successful' % mac)
    else:
        print('Failed to pair')
        sys.exit(1)
elif cmd == 'trust':
    print('Changing %s trust succeeded' % mac)
elif cmd == 'connect':
    if mac in st['paired']:
        st['connected'] = sorted(set(st['connected'] + [mac]))
        save()
        print('Connection successful')
    else:
        print('Failed to connect')
        sys.exit(1)
elif cmd == 'remove':
    st['paired'] = [m for m in st['paired'] if m != mac]
    st['connected'] = [m for m in st['connected'] if m != mac]
    save()
    print('Device has been removed')
else:
    sys.exit(2)
