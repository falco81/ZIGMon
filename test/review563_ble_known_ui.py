#!/usr/bin/env python3
"""ZIGMon 5.63 / firmware 1.3.0 additive (PROTOCOL.md 11.11): the gateway's BLE lists say what ZIGMon already has by
another route, against esp32/tests/webmock.py "ble-known" - the page as the firmware serves it (web_assets.h unpacked,
with its CSP).

  * Find sensors: a Shelly BLU H&T ZB that ZIGMon has as a Zigbee device: "Already in ZIGMon as Temp-Obyvak (Zigbee) -
    its Bluetooth is still on", the hint to switch Bluetooth off, "Add anyway" (asks first, then the form); a sensor
    added on another gateway: "Already added on Attic gateway as Bedroom"; strangers and sensors added here as before;
  * Find nearby: a Zigbee button, a Shelly Wi-Fi plug (its Wi-Fi MAC + 2), a Shelly Pro (+ 3: "probably"), the ZIGMon
    gateway (no Add), strangers; the filter keeps ZIGMon's rows;
  * the sensor and tag cards: "Also in ZIGMon as ..." / "Also added on ...";
  * desktop and phone width: no page error, nothing wider than the window; screenshots of each.

    python3 test/review563_ble_known_ui.py < /dev/null
    SHOTS=/some/dir python3 test/review563_ble_known_ui.py < /dev/null     # keeps the screenshots

Port 21751 (webmock "ble-known"). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwknown-'))
PORT = 21751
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
    proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'ble-known'],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                            env=dict(os.environ, WEB_DIR=str(web), BLE_LEARN_S='2'))
    end = time.time() + 15
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', PORT), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'base': 'http://127.0.0.1:%d' % PORT, 'shots': shots}
        got = subprocess.run(['node', str(HERE / 'test' / 'review563_ble_known_ui.js')], capture_output=True, text=True,
                             timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) >= 40, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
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
