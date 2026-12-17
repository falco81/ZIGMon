#!/usr/bin/env python3
"""Gateway firmware 1.5.0: the EFR32 radio's submodules, against esp32/tests/webmock.py "efr32-subs" - the pages as the
firmware serves it (web_assets.h unpacked, with its CSP).

  * the menu: each submodule right under EFR32 radio, indented; on the phone, from EFR32 radio's page only;
  * EFR32 radio's page: a card per submodule with its switch; with EFR32 radio off a submodule cannot be switched on;
  * each page: drawn without a page error, its way back to EFR32 radio, its main controls (the Zigbee monitor's
    "It is mine" and the pcap, Green Power's pairing and Add by SrcID (the key cleared from the page), the range
    test's run and its gauges, the history's spans and CSV, the guard's state);
  * desktop and phone width: nothing wider than the window.

    python3 test/esp32_radiosub_ui.py < /dev/null
    SHOTS=/some/dir python3 test/esp32_radiosub_ui.py < /dev/null     # keeps the screenshots

Port 20743 (webmock "efr32-subs"). Every address, PAN, SrcID and key is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwsubs-'))
PORT = 20743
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
    proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'efr32-subs'],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                            env=dict(os.environ, WEB_DIR=str(web)))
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
        got = subprocess.run(['node', str(HERE / 'test' / 'esp32_radiosub_ui.js')], capture_output=True, text=True,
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
