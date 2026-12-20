#!/usr/bin/env python3
"""Gateway firmware 1.6.4 (ZIGMon 5.78.4): every LED setting on one page, "LEDs" (the led module's page) - silent
mode, customisable, and the Ethernet jack's LEDs - against esp32/tests/webmock.py "slzb" (an SLZB-06Mg26U: LED1,
LED2 and the RJ45 LEDs) and "app" (a plain ESP32-S3: the RGB LED, no link or jack LEDs), as the firmware serves it.
Neither the System page nor its Board card has an LED switch any more.

  * the card: Off / Always / Scheduled, the times only with the last, a line that says what is lit now;
  * "Stays lit while silent": the status LEDs, the link LED, the Ethernet jack LEDs, identify and the tests;
  * Save posts the choice to /api/system/silent and the line follows it;
  * desktop and phone width: no page error, nothing wider than the window.

    python3 test/esp32_silent_ui.py < /dev/null
    SHOTS=/some/dir python3 test/esp32_silent_ui.py < /dev/null     # keeps the screenshots

Port 20763 (webmock "slzb", then "app").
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwsilent-'))
PORT = 20763
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


proc = None
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    for mode in ('slzb', 'app'):
        proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), mode],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                env=dict(os.environ, WEB_DIR=str(web)))
        end = time.time() + 15
        while time.time() < end:
            try:
                socket.create_connection(('127.0.0.1', PORT), 0.2).close()
                break
            except OSError:
                time.sleep(0.1)
        if not node_path or not (Path(node_path) / 'playwright').exists():
            check(False, 'no playwright here')
            break
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'base': 'http://127.0.0.1:%d' % PORT, 'shots': shots, 'mode': mode}
        got = subprocess.run(['node', str(HERE / 'test' / 'esp32_silent_ui.js')], capture_output=True, text=True,
                             timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, mode + ': ' + b_)
        check(res.get('checked', 0) >= 15, mode + ': the page checked too little: %r' % res.get('checked'))
        print('  %s: %d page checks' % (mode, res.get('checked', 0)))
        proc.terminate()
        proc.wait(5)
        proc = None
finally:
    if proc is not None:
        proc.terminate()
        try:
            proc.wait(5)
        except Exception:                                   # noqa: BLE001
            proc.kill()
    shutil.rmtree(str(W / 'web'), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
