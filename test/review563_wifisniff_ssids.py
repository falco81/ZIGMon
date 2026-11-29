#!/usr/bin/env python3
"""(5.62, firmware 1.3.0) The Wi-Fi sniffer's "Your networks (SSIDs)" took four names; the user has six
("watch_ssids: up to 4 names of up to 32 bytes"). Now 16, and a gateway's stored settings (the ver 1 record with
four) are read once and kept, never reset to the defaults."""
import re
import sys
from pathlib import Path

SK = Path(__file__).resolve().parent.parent / 'esp32' / 'ZigmonGateway'
bad = []


def check(ok, what):
    print(('  ok      ' if ok else '  FAILED: ') + what)
    if not ok:
        bad.append(what)


db = (SK / 'core_wifisniffdb.h').read_text()
m = re.search(r'MAX_WATCH\s*=\s*(\d+)', db)
check(m and int(m.group(1)) >= 16, 'MAX_WATCH is at least 16: %s' % (m and m.group(1)))
src = (SK / 'mod_wifisniff.cpp').read_text()
check('struct SetV1' in src and re.search(r'char watch\[V1_WATCH\]\[33\];', src) is not None and 'V1_WATCH = 4' in src,
      'the old record (four SSIDs) is described as it was stored')
check('have == sizeof(SetV1)' in src and 'fromV1(o)' in src and 'o.ver == 1' in src, 'an old record is read and converted')
check(re.search(r's\.ver = 2;', src) is not None and 's.ver == 2' in src, 'the new record is ver 2')
fv = re.search(r'Set fromV1\(const SetV1& o\) \{(.*?)\n\}', src, re.S)
body = fv.group(1) if fv else ''
for f in ('hop', 'fixed', 'region', 'dwellMs', 'channels', 'dataHeaders', 'alertsZigmon', 'eapolAlerts', 'shareMacs',
          'showProbes', 'pcap', 'presence', 'deauthTh', 'beaconTh', 'probeTh', 'holdS', 'watch', 'trust', 'nTrust', 'watchCh'):
    check(re.search(r'\b%s\b' % f, body) is not None, 'fromV1 keeps %s' % f)
check('"Your networks (SSIDs)", 560, "Comma-separated, up to 16.' in src, 'the field takes 16 names (560 characters)')
check('up to 16 names of up to 32 bytes' in src and 'up to 4 names' not in src, 'the error says 16')
print('all good' if not bad else '%d FAILED' % len(bad))
sys.exit(1 if bad else 0)
