"""(5.77.2, gateway firmware 1.5.6) The Zigbee monitor's "Not known" list, the networks around, the sniffer's settings: a device ZIGMon knows (paired by its IEEE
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
# (1.5.6) the networks around: a survey of the other channels, a network picked filters the devices; the sniffer's
# settings as one choice (the page itself: test/esp32_radiosub_ui.js, test/review5632_wifisniff_unifi_ui.js; the
# monitor's logic: esp32/tests/test_zbmon.cpp testSurvey)
fw = (HERE / 'esp32' / 'ZigmonGateway' / 'mod_zbmon.cpp').read_text(encoding='utf-8')
check('void surveyTick(' in fw and '"survey"' in fw and 'mon().setMyChannel(channel());' in fw, 'the monitor surveys the other channels')
check('struct SetV1' in fw and 'len == sizeof(SetV1)' in fw, 'the settings of 1.5.5 and older are read, not lost')
check("'Networks around'" in js and "ctx.zb.net" in js and "zb-netchip" in js, 'Networks around: a network picked filters the devices')
check("'From ZIGMon (UniFi)'" in js and "'My own list'" in js and "'Fill in from UniFi'" not in js, 'the sniffer: one choice, not three buttons')
check("'now' + ' ago'" not in js and 'function rsAgoT(s)' in js and len(re.findall(r"rsAgo\([^)]*\) \+ ' ago'", js)) == 1, 'no "now ago"')
print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
