#!/usr/bin/env python3
"""Gateway firmware 1.1.1: BLE presence's Find nearby and BLE sensors' Find sensors say what each device
is (esp32/ZigmonGateway/ble_ident.h), against esp32/tests/webmock.py "ble" - the page as the firmware
serves it (web_assets.h unpacked, with its CSP).

  * each row: a title (the name, else what it was recognised as, else the maker), the MAC below, an icon
    per category, a chips line (what, maker, Appearance, services, TX power, the address explained);
    sorted by signal;
  * rotating (resolvable private) addresses: dimmed, "rotating address" said, Add asks first and says
    why (an iBeacon app or a key-finder tag instead);
  * the filter "Hide unnamed and rotating" hides them (and the unnamed), keeps beacons and added tags;
  * Add takes the identified name as the tag's default name; a sensor's suggested name is its own;
  * desktop and phone width: no page error, nothing wider than the window; screenshots of the dialogs.

    python3 test/review5601_esp32_blenames.py < /dev/null
    SHOTS=/some/dir python3 test/review5601_esp32_blenames.py < /dev/null     # keeps the screenshots

Port 20715 (webmock "ble"). Every name, address and UUID is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwble-'))
PORT = 20715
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
    proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'ble'],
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review5601_esp32_blenames_ui.js')], capture_output=True, text=True,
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
        check(res.get('checked', 0) >= 30, 'the page checked too little: %r' % res.get('checked'))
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
