#!/usr/bin/env python3
"""(gateway 1.6.1) Tuya locks > Import > Key file takes a key listing pasted as text - a device's name on a line of
its own, its fields indented ("  local_key   <value>", "-" for none), as a script on a computer prints it, the
terminal's colours and the lines around it copied along - and reads it into the records a JSON file gives. JSON
still works as before; text with no device in it is refused.

    python3 test/review5781_keytext.py < /dev/null

Every id and key here is made up.
"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)


src = (HERE / 'esp32' / 'ZigmonGateway' / 'web' / 'app.js').read_text()
a = src.index('  function tuyaKeyText(t) {')
b = src.index('  function keyShort(k)')
listing = '''c:\\\\work>key_dump.py

=== Keys (plaintext) ===

\x1b[35mCabinet One\x1b[0m
  id               bf00fake0000aaaa
  local_key        Ab1{#fake*[X+o!z
  sec_key          Qz1'fakeK4=ZP}ta
  uuid             a0e5fake7157a65c
  category         jtmspro
  ble_unlock_check AAT//zcxOTQ1MTEyAWsm/cAAAA==

Shoe Box
  id               bf11fake1111bbbb
  local_key        WfzQ<fake5?=u(8q
  sec_key          -
  uuid             57e9fake16c9542a
  category         jtmspro
  ble_unlock_check -

Saved 2 device(s) to c:\\\\work\\\\zigmon-tuya-keys.json
The file and this output contain secret keys - do not share them.
'''
js = src[a:b] + '''
const fs = require('fs');
const out = {};
out.text = tuyaKeyFile(fs.readFileSync(process.argv[2], 'utf8'));
out.json = tuyaKeyFile(JSON.stringify([{name: 'J', id: 'bf22fake2222cccc', local_key: '0123456789abcdef', sec_key: 'fake-sec-key-16!'}]));
try { tuyaKeyFile('hello there\\nnothing here'); out.refused = false; } catch (e) { out.refused = /neither JSON nor a key listing/.test(e.message); }
console.log(JSON.stringify(out));
'''
with tempfile.TemporaryDirectory() as w:
    (Path(w) / 't.js').write_text(js)
    (Path(w) / 'l.txt').write_text(listing)
    got = subprocess.run(['node', str(Path(w) / 't.js'), str(Path(w) / 'l.txt')], capture_output=True, text=True, timeout=60)
try:
    r = json.loads(got.stdout.strip().splitlines()[-1])
except (ValueError, IndexError):
    r = {}
    check(False, 'the page code ran: %s' % (got.stdout + got.stderr)[-600:])
t = r.get('text') or []
check(len(t) == 2 and t[0]['name'] == 'Cabinet One' and t[1]['name'] == 'Shoe Box', 'two devices, by name: %r' % [x.get('name') for x in t])
check(t and t[0].get('id') == 'bf00fake0000aaaa' and t[0].get('local_key') == 'Ab1{#fake*[X+o!z'
      and t[0].get('sec_key') == "Qz1'fakeK4=ZP}ta" and t[0].get('ble_unlock_check') == 'AAT//zcxOTQ1MTEyAWsm/cAAAA=='
      and t[0].get('uuid') == 'a0e5fake7157a65c' and t[0].get('category') == 'jtmspro', 'every field, odd characters kept')
check(len(t) == 2 and 'sec_key' not in t[1] and 'ble_unlock_check' not in t[1], '"-" is none')
check((r.get('json') or [{}])[0].get('sec_key') == 'fake-sec-key-16!', 'JSON as before, sec_key with it')
check(r.get('refused') is True, 'text without a device: refused')

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
