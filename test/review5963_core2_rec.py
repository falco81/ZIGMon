#!/usr/bin/env python3
"""5.96.3: a Core2's strip in ZIGMon's Audio tab offers Rec in the speaker role (its built-in microphone records there);
other Bluetooth gateways only as headphones, an I2S one unless it is a speaker alone, nothing when off.

    python3 test/review5963_core2_rec.py

Fails before 5.96.3 (a Core2 as a speaker had no input).
"""
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
src = (HERE / 'web' / 'index.php').read_text()
fns = ''.join(m.group(0) for m in [re.search(r'\nfunction %s\(.*?\}\n' % n, src) for n in ('audIsBt', 'audInRole')])
js = fns + r"""
const g = (board, role, bt) => ({board, role, in: true, caps: {bt_classic: bt}});
console.log(JSON.stringify([audInRole(g('m5stack-core2', 'speaker', true)), audInRole(g('m5stack-core2', 'headphones', true)),
  audInRole(g('m5stack-core2', 'off', true)), audInRole(g('esp32-generic', 'speaker', true)), audInRole(g('esp32-generic', 'headphones', true)),
  audInRole(g('s3', 'speaker', false)), audInRole(g('s3', 'microphone', false))]));
"""
got = json.loads(subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=30).stdout.strip() or 'null')
want = [True, True, False, False, True, False, True]
ok = got == want
print(('ok    ' if ok else 'FAIL  ') + 'who records: %r (want %r)' % (got, want))
print('review5963 Core2 records as a speaker: ' + ('all good' if ok else '1 failed'))
sys.exit(0 if ok else 1)
