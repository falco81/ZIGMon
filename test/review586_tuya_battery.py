"""(5.86.0, gateway firmware 1.10.5) A Tuya lock's last battery reading is kept across a gateway restart (NVS "b<n>",
beside its record "l<n>") and only changed by a new reading: a lock that locks itself reports its battery only after it
opens, so after a restart it read "unknown" until the next Open. In a backup it is state, not a secret (the gateway's
host test test_generic.cpp checks backup::classify).

    python3 test/review586_tuya_battery.py < /dev/null
"""
import sys
from pathlib import Path

src = (Path(__file__).resolve().parent.parent / 'esp32' / 'ZigmonGateway' / 'mod_tuyalock.cpp').read_text(encoding='utf-8')
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


load = src[src.index('  void load() {'):src.index('  void save() {')]
save = src[src.index('  void save() {'):]
check("char bk[4] = {'b', (char)('0' + i), 0};" in load and 'l.battery = b;' in load, 'load reads the battery kept')
check("p.putChar(bk, (int8_t)l.battery)" in save and 'if (p.isKey(bk)) p.remove(bk);' in save, 'save writes it, and drops a gone lock\'s')
check('void saveBattery(const Lock& one)' in src and src.count('if (changed) saveBattery(*l);') == 2,
      'every new reading written when it changed (the first result and the late one)')
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
