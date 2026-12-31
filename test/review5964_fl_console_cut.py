#!/usr/bin/env python3
"""The flasher's console is cut to its last 100 kB once it passes 200 kB: a command waiting at that moment kept its
"from" as a position in the uncut text, past the end of the cut one - it saw nothing more and failed with "no answer
from its console" though the gateway answered. Positions now count what was cut off (FL.conCut).
flCmd / flRun / flWaitFor taken out of web/index.php and run in Node; the console is fed as the page's reader
feeds it (the same 200 kB / 100 kB cut, taken from the page too).

    python3 test/review5964_fl_console_cut.py

Fails before the fix (no answer from its console).
"""
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
src = (HERE / 'web' / 'index.php').read_text()
parts = [re.search(r'\nfunction %s\(.*?\n\}\n' % n, src, re.S) for n in ('flCmd', 'flRun', 'flWaitFor')]
cut = re.search(r'\n\s*(if \(mine\.con\.length > 200000\)[^\n]*)\n', src)
if not all(parts) or not cut:
    print('FAIL  a function of the flasher console not found (flCmd, flRun, flWaitFor or the cut)')
    sys.exit(1)
js = r"""
var FL = {con: new Array(199001).join('x'), waiters: []};
function feedOne(p) {
  var mine = FL;
  mine.con += p;
  """ + cut.group(1) + r"""
  mine.waiters.slice().forEach(function (w) { w.check(); });
}
function flSend(text) {
  // its echo, a burst of log lines that takes the console past 200 kB (cut there), then the answer and the prompt
  var feed = [text.replace(/\n$/, '') + '\r\n', new Array(5001).join('l') + '\r\n', 'STATUS fine\r\n', 'zgw> '];
  feed.forEach(function (p, i) { setTimeout(function () { feedOne(p); }, 20 * (i + 1)); });
  return Promise.resolve();
}
""" + ''.join(p.group(0) for p in parts) + r"""
flRun('status', 1500).then(function (t) { console.log(JSON.stringify({t: t.slice(-40), cut: FL.con.length < 200000})); process.exit(0); },
  function (e) { console.log(JSON.stringify({err: String(e && e.message), cut: FL.con.length < 200000})); process.exit(0); });
"""
got = subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=30)
res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1] or '{}')
bad = []
for ok, what in ((res.get('cut') is True, 'the console was cut while the command waited: %r' % res),
                 ('STATUS fine' in (res.get('t') or ''), 'the command still sees its answer after the cut: %r' % res)):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)
if got.stderr.strip():
    print(got.stderr.strip()[-600:])
print('review5964 flasher console cut: ' + ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
