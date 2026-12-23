"""(5.86.0, gateway firmware 1.10.5) Every CC2652P image the gateway knows by itself fits its table: a 13th built-in
router build wrote past tiradio's 12 entries (the compiler warned of it). The table holds the built-in images and the
4 an install keeps, and the firmware checks it at compile time.

    python3 test/review586_ti_known.py < /dev/null
"""
import re
import sys
from pathlib import Path

FW = Path(__file__).resolve().parent.parent / 'esp32' / 'ZigmonGateway'
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


mod = (FW / 'mod_tiradio.cpp').read_text(encoding='utf-8')
hdr = (FW / 'core_ti.h').read_text(encoding='utf-8')
table = mod[mod.index('const Builtin BUILTIN_KNOWN[] = {'):]
table = table[:table.index('};')]
n = len(re.findall(r'\{0x[0-9a-f]{8}u,', table))
m = re.search(r'KNOWN_MAX = (\d+);', hdr)
cap = int(m.group(1)) if m else 0
check(n + 4 <= cap, 'built-in images %d + 4 kept fit in KNOWN_MAX %d' % (n, cap))
check('sizeof BUILTIN_KNOWN / sizeof BUILTIN_KNOWN[0] + 4 <= tiradio::KNOWN_MAX' in mod, 'checked at compile time')
check('if (n >= tiradio::KNOWN_MAX) break;' in mod, 'the copy stops at the table\'s end')
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
