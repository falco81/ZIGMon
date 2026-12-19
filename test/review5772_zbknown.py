"""(5.77.2, gateway firmware 1.5.6) The Zigbee monitor's "Not known" list: a device ZIGMon knows (paired by its IEEE
address or its short address) is known, and was listed there beside "My network".

    python3 test/review5772_zbknown.py < /dev/null

No ports.
"""
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
js = (HERE / 'esp32' / 'ZigmonGateway' / 'web' / 'app.js').read_text(encoding='utf-8')
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)


m = re.search(r"if \(ctx\.zb\.filter === 'unknown'\) list = list\.filter\(\(d\) => ([^;]+?)\);", js)
check(m is not None, 'the Not known filter is there')
if m:
    # run the filter's condition on a few devices: ZIGMon's ones are not "not known"
    devs = '[{"n":"own","known":true},{"n":"zig","known":false,"zigmon":true},{"n":"stranger","known":false}]'
    src = 'const L=%s; console.log(JSON.stringify(L.filter((d) => %s).map((d) => d.n)));' % (devs, m.group(1))
    out = subprocess.run(['node', '-e', src], capture_output=True, text=True, timeout=60).stdout.strip()
    check(out == '["stranger"]', 'Not known lists only the stranger: %s' % out)
check("d.ieee && !d.known && !d.zigmon ? '.unknown'" in js, 'a card of ZIGMon\'s device is not marked unknown')
check('mine.filter((d) => d.ieee && !zbKnown(d)).length' in js, 'the Devices tile\'s "not known" count leaves ZIGMon\'s devices out')
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
