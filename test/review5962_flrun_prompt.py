#!/usr/bin/env python3
"""(5.96.2) A console command in the flasher waits for the prompt after its own echo: the previous command's prompt
arriving late (a Pico's console) ended the next command before its answer - "Wi-Fi ... Error" while it connected.
flCmd / flWaitFor / flRun taken out of web/index.php and run in Node against a console that prints the stale prompt
first, then the echo, the answer and the new prompt.

    python3 test/review5962_flrun_prompt.py

Fails before 5.96.2 (the answer comes back empty).
"""
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
src = (HERE / 'web' / 'index.php').read_text()
parts = [re.search(r'\nfunction %s\(.*?\n\}\n' % n, src, re.S) for n in ('flCmd', 'flRun', 'flWaitFor')]
if not all(parts):
    print('FAILED: a function not found')
    sys.exit(1)
js = r"""
var FL = {con: '', waiters: []};
function flSend(text) {
  // the previous command's prompt comes first, late; then the echo, the answer and the new prompt, in pieces
  var feed = ['\r\nzgw> ', text.replace(/\n$/, '') + '\r\n', 'Wi-Fi "Home" (password set); saved, connecting\r\n', 'zgw> '];
  feed.forEach(function (p, i) { setTimeout(function () { FL.con += p; FL.waiters.slice().forEach(function (w) { w.check(); }); }, 20 * (i + 1)); });
  return Promise.resolve();
}
""" + ''.join(p.group(0) for p in parts) + r"""
flRun('wifi set "Home" "secret pass"').then(function (t) { console.log(JSON.stringify({t: t})); process.exit(0); },
  function (e) { console.log(JSON.stringify({err: String(e && e.message)})); process.exit(0); });
"""
got = subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=30)
res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
ok = 'saved, connecting' in (res.get('t') or '')
print(('ok    ' if ok else 'FAIL  ') + 'the answer of its own command, not cut at the stale prompt: %r' % res)
print('review5962 flRun waits for its own prompt: ' + ('all good' if ok else '1 failed'))
sys.exit(0 if ok else 1)
