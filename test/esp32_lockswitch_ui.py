#!/usr/bin/env python3
"""A lock's own on/off switch, and the Yeelock key file - the lock modules' pages against esp32/tests/webmock.py
"lockswitch" (the page as the firmware serves it: web_assets.h unpacked, with its CSP).

  * each Yeelock and Tuya lock card carries a switch, styled as the page's other switches (input.toggle);
  * a lock switched off: its card greyed, "Off", no Open/Unlock/Lock/Refresh, no Check - its switch, Edit and Delete;
    switching it on posts {id, enabled: true} to /x/enable and it is back as a lock; off posts enabled false;
  * Edit has the switch too ("On"), and an Add starts with it on;
  * the Yeelock Add sheet has the same tabs as the Tuya one (By hand, Scan, Yeelock account, Key file) and the same
    styled drop zone; zigmon-yeelock-keys.json is read in the browser - only name, sn and sign_key go on - the locks in
    it are listed to pick (one already added is not ticked), "Add selected" names the serial numbers;
  * a file that is not a Yeelock key file (a bad serial number, a bad key, not JSON) is refused and says which lock,
    never with its key; the pasted file is cleared from the page;
  * desktop and phone width: no page error, nothing wider than the window.

    python3 test/esp32_lockswitch_ui.py < /dev/null

Port 20764 (webmock "lockswitch"). Every name, serial number and key is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwlocksw-'))
PORT = 20764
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
    proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'lockswitch'],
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
        got = subprocess.run(['node', str(HERE / 'test' / 'esp32_lockswitch_ui.js')], capture_output=True, text=True,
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
