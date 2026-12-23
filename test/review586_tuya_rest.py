"""(5.86.0, gateway firmware 1.10.5) A Tuya lock that locks itself (no lock datapoint, as the JZ cabinet locks) and says
no state: Check and Refresh that reach it with the keys accepted show it locked, not "unknown" until the next Open.
The lock's job runs on the gateway's Bluetooth only; its rule is read here.

    python3 test/review586_tuya_rest.py < /dev/null
"""
import sys
from pathlib import Path

src = (Path(__file__).resolve().parent.parent / 'esp32' / 'ZigmonGateway' / 'mod_tuyalock.cpp').read_text(encoding='utf-8')
bad = []
want = 'else if (ok && (act == A_CHECK || act == A_REFRESH) && !lc.map.lockDp) l->value = V_LOCKED;'
if want not in src:
    bad.append('Check/Refresh on a self-locking lock: locked')
    print('  FAILED: Check/Refresh on a self-locking lock: locked')
else:
    i = src.index(want)
    before = src[src.rfind('auto publish', 0, i):i]
    if 'if (state >= 0) l->value = state ? V_LOCKED : V_UNLOCKED;' not in before:
        bad.append('a state the lock reports comes first')
        print('  FAILED: a state the lock reports comes first')
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
