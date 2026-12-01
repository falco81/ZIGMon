#!/usr/bin/env python3
"""The gateway's own page (esp32/PROTOCOL.md 20): the fallback rules ZIGMon sent, read-only on the Local rules page,
apart from the user's own rules - against esp32/tests/webmock.py, the page as the firmware serves it (web_assets.h
unpacked, with its CSP).

  * "fallback-rules": the five from ZIGMon, each "When -> then" in the gateway's own names (a GPIO button's press, a
    door's state, a temperature; a GPIO relay, a lamp, a Shelly plug over the LAN with its switch), a wait and a
    cooldown as tags, "Standing by"; no edit, run or delete button among them; the user's own four rules untouched;
  * "fallback-running": ZIGMon offline - "Running: ZIGMon is offline" and what they did (a failure said);
  * "fallback-none": none from ZIGMon - the empty state says where to switch them on;
  * "generic-modules" (a firmware's answer without them): no section at all;
  * desktop and phone: no page error, nothing wider than the window, no text clipped; screenshots.

    python3 test/esp_fallback_gw_ui.py < /dev/null
    SHOTS=/some/dir python3 test/esp_fallback_gw_ui.py < /dev/null

Ports 21890-21893 (webmock). Every name and address is made up.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-espfb-gw-'))
STATES = {'fallback-rules': 21890, 'fallback-running': 21891, 'fallback-none': 21892, 'generic-modules': 21893}
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for mode, port in STATES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web))))
    for port in STATES.values():
        end = time.time() + 15
        while time.time() < end:
            try:
                socket.create_connection(('127.0.0.1', port), 0.2).close()
                break
            except OSError:
                time.sleep(0.1)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        got = subprocess.run(['node', str(HERE / 'test' / 'esp_fallback_gw_ui.js')], capture_output=True, text=True,
                             timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'ports': STATES, 'shots': shots})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) >= 30, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
finally:
    for proc in procs:
        proc.terminate()
        try:
            proc.wait(5)
        except Exception:                                   # noqa: BLE001
            proc.kill()
    shutil.rmtree(str(W), ignore_errors=True)

print('esp fallback, the gateway\'s page: %s' % ('FAILED: %d' % len(bad) if bad else 'all good'))
sys.exit(1 if bad else 0)
