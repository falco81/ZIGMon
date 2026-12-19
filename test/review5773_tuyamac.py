#!/usr/bin/env python3
"""5.77.3 / gateway firmware 1.5.7: a Tuya lock imported from the cloud is found by its Bluetooth address.

The gateway found a Tuya lock only by the uuid it decrypts from the lock's advertisement; a lock whose
advertisement does not give it away was "not found" however close. Now the cloud import reads each lock's
Bluetooth address (factory-infos), a key file's mac goes on (only a real one), the lock has a Bluetooth
address field, a job scans for an address of unknown type, and "not found" says how many Tuya devices it heard.
Static checks of the firmware sources; the behaviour is in esp32/tests/test_tuyalock.cpp (normMac) and
test/esp32_tuyalock_ui.py (the page)."""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GW = os.path.join(ROOT, 'esp32', 'ZigmonGateway')
fails = []


def check(cond, what):
    print(('ok    ' if cond else 'FAIL  ') + what)
    if not cond:
        fails.append(what)


def read(*p):
    with open(os.path.join(*p), encoding='utf-8') as f:
        return f.read()


cl = read(GW, 'tuyalock_cloud.cpp')
lh = read(GW, 'tuyalock_cloudlogic.h')
md = read(GW, 'mod_tuyalock.cpp')
js = read(GW, 'web', 'app.js')
cfg = read(GW, 'gw_config.h')

check('bool normMac(const char* in, char out[18]);' in lh and 'char mac[18];' in lh, 'CloudDevice carries a normalised Bluetooth address')
check('/v1.0/iot-03/devices/factory-infos?device_ids=' in cl and 'f["result"][0]["mac"] = true;' in cl,
      'the cloud import asks factory-infos for each lock\'s mac')
check(re.search(r'out\[i\]\.uuid\[0\] && out\[i\]\.mac\[0\]\) \|\| !out\[i\]\.lock', cl) is not None,
      'every lock without a mac is asked for, not only those without a uuid')
check('ADDR_UNTYPED' in md and 'if (lc.addrType == ADDR_UNTYPED) lc.addr[0] = 0;' in md,
      'a job scans for an address from the cloud before it connects')
check('strcasecmp(x.addr, f[i].addr) == 0' in md, 'a scan matches a lock by its address too')
check('l->addrType != lc.addrType' in md, 'the address type the scan saw is kept')
check('text(it, "mac", "Bluetooth address"' in md and 'if (c.mac[0]) d["mac"] = c.mac;' in md,
      'a Bluetooth address field, and the import fills it')
check('of them Tuya, not this one' in md and 'none of them Tuya' in md and 'void logFound()' in md,
      '"not found" says how many Tuya devices were heard, and the log lists them')
check("out[out.length - 1].mac = mac" in js and '[0-9a-f]{2}([:-]?[0-9a-f]{2}){5}' in js,
      'a key file\'s mac goes on, only when it is one')
check("(item.mac ? ' · ' + item.mac : '')" in js, 'the lock\'s card shows its Bluetooth address')
m = re.search(r'#define GW_FW_VERSION\s+"([0-9.]+)"', cfg)
check(m is not None and tuple(int(x) for x in m.group(1).split('.')) >= (1, 5, 7), 'gateway firmware 1.5.7 or later')

print('\n%d failed' % len(fails) if fails else '\nall good')
sys.exit(1 if fails else 0)
