#!/usr/bin/env python3
"""(Pi, 1.15.0) The second bug hunt's fixes that need no running gateway:

  * the root helper's folder swapped for a link to another folder: the helper neither reads a request there nor
    writes its answer or reboot-pending into it (the folder is opened O_DIRECTORY|O_NOFOLLOW, every name relative to it);
  * zigmon-gw-helper.service has no start limit (StartLimitIntervalSec=0 in [Unit]): six requests in a few seconds
    would otherwise stop the path unit for good;
  * zigmon-gw.txt with ssh = on and nothing else: SSH on, keys only, root off (the desktop app's dialog writes just that);
  * the desktop app's zigmon-gw.txt quoting (GwTxt.Quote, its test GwTxtQuotesWhatThePiWouldStrip): the very lines it
    writes, read by the Pi's parser, give back the values exactly.

    python3 test/review593_pizero_fixes2.py < /dev/null

Every name and password is made up.
"""
import configparser
import importlib.util
import json
import os
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
PI = HERE / 'esp32' / 'linux' / 'pi'
W = Path(tempfile.mkdtemp(prefix='zigmon-pifix2-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


H = load('zgwhelper', PI / 'zigmon-gw-helper.py')
F = load('zgwfirst', PI / 'zigmon-gw-firstboot.py')

print('the helper\'s folder swapped for a link')
data = W / 'data'
data.mkdir()
elsewhere = W / 'elsewhere'
elsewhere.mkdir()
(elsewhere / 'request.json').write_text(json.dumps({'id': 'z1', 'verb': 'version', 'args': {}}))
os.symlink(str(elsewhere), str(data / 'helper'))
H.DATA = str(data)
H.main()
check(sorted(p.name for p in elsewhere.iterdir()) == ['request.json'], 'the helper worked through the link: %r' % sorted(p.name for p in elsewhere.iterdir()))
H.mark_reboot(str(data))
check(not (elsewhere / 'reboot-pending').exists(), 'reboot-pending written through the link')
os.unlink(str(data / 'helper'))
(data / 'helper').mkdir()
(data / 'helper' / 'request.json').write_text(json.dumps({'id': 'z2', 'verb': 'version', 'args': {}}))
H.main()
res = json.loads((data / 'helper' / 'result.json').read_text()) if (data / 'helper' / 'result.json').exists() else {}
check(res.get('ok') and res.get('id') == 'z2' and not (data / 'helper' / 'request.json').exists(), 'a real folder still works: %r' % res)

print('the helper\'s unit has no start limit')
cp = configparser.ConfigParser(strict=False)
cp.optionxform = str
cp.read_string((PI / 'zigmon-gw-helper.service').read_text())
check(cp.has_section('Unit') and cp.get('Unit', 'StartLimitIntervalSec', fallback='') == '0', 'StartLimitIntervalSec=0 under [Unit]')

print('ssh = on alone')
ok, probs = F.check({'wifi_ssid': 'Home', 'wifi_password': 'a long secret', 'ssh': 'on'})
check(ok.get('ssh') is True and not any(p.startswith('ssh') for p in probs), 'ssh = on alone refused: %r %r' % (ok.get('ssh'), probs))

print('the desktop app\'s quoting read by the Pi')
# exactly what GwTxt.Quote makes of these (windows/ZigmonNotifier.Tests/SdCardGuardTests.cs GwTxtQuotesWhatThePiWouldStrip)
lines = {' lead space pw': '" lead space pw"', 'trail space pw ': '"trail space pw "', "'secret12'": '"\'secret12\'"',
         '"dq secret"': '""dq secret""', 'plain # hash': 'plain # hash'}
for value, written in lines.items():
    got, probs = F.parse('wifi_ssid = Home\r\nwifi_password = %s\r\n' % written)
    check(got.get('wifi_password') == value and not probs, '%r written as %r came back as %r %r' % (value, written, got.get('wifi_password'), probs))
cs = (HERE / 'windows' / 'ZigmonNotifier.Tests' / 'SdCardGuardTests.cs').read_text()
check('GwTxtQuotesWhatThePiWouldStrip' in cs and 'GwTxt.Quote("\'secret12\'")' in cs, 'the desktop app\'s test is the same')

if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_fixes2: all good')
