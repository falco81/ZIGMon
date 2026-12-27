#!/usr/bin/env python3
"""(5.62, firmware 1.3.0) An SLZB-06Mg26U froze - no web, no network, no watchdog reboot - after "Check GitHub" on its
EFR32 radio page: the radio job's task deleted itself while its Guard held the gateway's one lock, and FreeRTOS never
gives a deleted task's mutex back, so every later Guard (the web server's, loop()'s) waited forever.
Checks: no task deletes itself holding a lock (esp32/tests/locklint.py, also run by esp32/tests/run.sh); the Guard
gives up after GW_LOCK_STUCK_MS, notes it and restarts (never waits for ever); the start after it says so, and
System's Gateway card shows the last reset's reason."""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SK = ROOT / 'esp32' / 'ZigmonGateway'
bad = []


def check(ok, what):
    print(('  ok      ' if ok else '  FAILED: ') + what)
    if not ok:
        bad.append(what)


lint = ROOT / 'esp32' / 'tests' / 'locklint.py'
check(lint.is_file(), 'esp32/tests/locklint.py is there')
if lint.is_file():
    r = subprocess.run([sys.executable, '-I', str(lint), '--selftest'], capture_output=True, text=True)
    check(r.returncode == 0, 'the lint finds its own cases: %s' % (r.stdout + r.stderr).strip())
    r = subprocess.run([sys.executable, '-I', str(lint), str(SK)], capture_output=True, text=True)
    check(r.returncode == 0, 'no task deletes itself holding a lock: %s' % r.stdout.strip())
    check('locklint.py' in (ROOT / 'esp32' / 'tests' / 'run.sh').read_text(), 'run.sh runs the lint')
sysc = (SK / 'core_sys.cpp').read_text()
g = re.search(r'Guard::Guard\(\)\s*\{(.*?)\n\}', sysc, re.S)
if g and 'takeOrRestart()' in g.group(1):
    # (5.93) the Guard takes the lock through takeOrRestart(), shared with the Pi's Unguard
    g = re.search(r'static void takeOrRestart\(\)\s*\{(.*?)\n\}', sysc, re.S)
check(g and 'portMAX_DELAY' not in g.group(1) and 'GW_LOCK_STUCK_MS' in g.group(1) and 'esp_restart' in g.group(1)
      and '"stuck"' in g.group(1), 'the Guard waits GW_LOCK_STUCK_MS, notes "stuck" and restarts')
m = re.search(r'#define GW_LOCK_STUCK_MS\s+(\d+)', (SK / 'gw_config.h').read_text())
check(m and 60000 <= int(m.group(1)) <= 300000, 'GW_LOCK_STUCK_MS is minutes, not moments: %s' % (m and m.group(1)))
hc = (SK / 'core_health.cpp').read_text()
check('getUChar("stuck"' in hc and 'remove("stuck")' in hc and 'froze' in hc, 'the next start reads the note, says it froze, clears it')
check('d["last_reset"] = health::lastReset()' in (SK / 'api_web.cpp').read_text(), '/api/system carries last_reset')
check("['Last reset', s.last_reset" in (SK / 'web' / 'app.js').read_text(), "System's Gateway card shows Last reset")
print('all good' if not bad else '%d FAILED' % len(bad))
sys.exit(1 if bad else 0)
