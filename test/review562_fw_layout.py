#!/usr/bin/env python3
"""Gateway firmware 1.3.0, the Firmware page's layout (seen on a board: the Download buttons of the "Running" and
"Other partition" cards at different heights and places - Running's bottom right under its rows, Other partition's
bottom left next to "Roll back to ..."):

  * both partition cards share one footer: Download at the left, at the same x in its card, the other actions
    (Roll back, Boot the other firmware) to its right; the footers at the bottom of equally high cards, so the two
    Download buttons sit at the same y side by side (a desktop); on a tablet and a phone (stacked: the same place in
    each card), with no horizontal scroll;
  * with another firmware in the other slot (SLZB OS), and on trial (no roll back: Download alone);
  * the Storage card's download icons (System page, the partition table) in one column, centred in their rows.

    python3 test/review562_fw_layout.py < /dev/null

Ports 21450-21452 (webmock). The web UI as the firmware serves it (web_assets.h unpacked).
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
W = Path(tempfile.mkdtemp(prefix='zigmon-fwlayout-'))
STATES = {'app': (21450, 'app'), 'slzb-max': (21451, 'slzb-max'), 'fw-pending': (21452, 'fw-pending')}
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def up(port):
    end = time.time() + 15
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', port), 0.2).close()
            return True
        except OSError:
            time.sleep(0.1)
    return False


procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for name, (port, mode) in STATES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web))))
    for port, _ in STATES.values():
        check(up(port), 'webmock on %d did not start' % port)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        cfg = {'ports': {k: v[0] for k, v in STATES.items()}}
        got = subprocess.run(['node', str(HERE / 'test' / 'review562_fw_layout.js')], capture_output=True, text=True,
                             timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for line in res.get('said') or []:
            print('  ' + line)
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 80, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
finally:
    for p in procs:
        p.terminate()
    for p in procs:
        try:
            p.wait(5)
        except Exception:                                   # noqa: BLE001
            p.kill()
    shutil.rmtree(str(W), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
