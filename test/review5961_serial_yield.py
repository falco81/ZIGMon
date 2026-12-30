#!/usr/bin/env python3
"""(5.96.1) The flasher's console reader yields to the browser: a port whose reads answer at once, again and again (a
Pico coming back after its flash: empty reads), chained reads without end and the browser froze ("not responding").
flOpenConsole is taken out of web/index.php and run in Node against such a port: a timer set meanwhile must still fire.
And a console waiter looks at the recent console only.

    python3 test/review5961_serial_yield.py

Fails before 5.96.1 (the timer never fires: the reads never let go).
"""
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
src = (HERE / 'web' / 'index.php').read_text()
m = re.search(r'\nfunction flOpenConsole\(\) \{.*?\n\}\n', src, re.S)
w = re.search(r'\nfunction flWaitFor\(re, ms, from\) \{.*?\n\}\n', src, re.S)
bad = []
if not m or not w:
    print('FAILED: flOpenConsole / flWaitFor not found')
    sys.exit(1)
js = r"""
var FL_PICO_VID = 0x2e8a, logs = 0;
function flDelay(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }
function flPortInfo() { return {usbVendorId: 0x2e8a}; }
function flLog() { logs++; }
function flWaitPort() { return Promise.resolve(null); }
var reads = 0;
var port = {readable: null, writable: {}, open: function () { this.readable = {getReader: function () {
  return {read: function () { reads++; return Promise.resolve({done: false, value: new Uint8Array(0)}); }, cancel: function () {}};
}}; return Promise.resolve(); }, setSignals: function () { return Promise.resolve(); }};
var FL = {port: port, con: '', waiters: []};
""" + m.group(0) + w.group(0) + r"""
var fired = false;
flOpenConsole().then(function () {
  setTimeout(function () { fired = true; }, 30);
  setTimeout(function () {
    console.log(JSON.stringify({fired: fired, reads: reads}));
    // a waiter over a big console: only the recent part looked at
    FL.con = 'x'.repeat(190000) + 'zgw> ';
    var t0 = Date.now();
    flWaitFor(/zgw> /, 1000, 0).then(function () { console.log(JSON.stringify({waiter: Date.now() - t0})); process.exit(0); },
                                     function () { console.log(JSON.stringify({waiter: -1})); process.exit(0); });
  }, 300);
});
"""
try:
    got = subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=15)
    outl = got.stdout.strip().splitlines()
except subprocess.TimeoutExpired:
    outl = []
import json
res = [json.loads(x) for x in outl if x.startswith('{')]
first = res[0] if res else {}
if not first.get('fired'):
    bad.append('a timer set while the port answers at once never fired: the reads froze the page (%r)' % (outl[-3:],))
    print('  FAILED: ' + bad[-1])
elif not first.get('reads', 0) or first['reads'] > 200:
    bad.append('the reads went on at full speed: %r' % first)
    print('  FAILED: ' + bad[-1])
if len(res) < 2 or res[1].get('waiter', -1) < 0:
    bad.append('the waiter did not find the prompt at the end of a big console: %r' % (res,))
    print('  FAILED: ' + bad[-1])
print('review5961 the console reader yields: ' + ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
