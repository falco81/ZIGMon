#!/usr/bin/env python3
"""5.62 / firmware 1.3.0: the module pages of GPIO, I2C sensors, 1-Wire and local rules are drawn once; their poll
only patches the live cards (app.js liveSlot13 / live13Refresh). The gateway's web UI as built (web_assets.h unpacked,
with its CSP) against esp32/tests/webmock.py in the state "generic-modules":

  * text typed into a module's settings card survives the polls, and so does its input element (never drawn again);
  * text selected in a card stays selected through the polls - that card is not drawn again under the selection;
  * a card whose state changed IS drawn again (a relay switched, a meter's pulses, a rule disabled), the cards
    around it are not;
  * a rule's editor, open in its sheet, keeps what is typed while the page behind it would poll.

Before the fix every poll drew the whole page again: the selection was lost and the settings card replaced.
Ports 21040-21041 (webmock). Every name here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-live-'))
PORT = 21040
bad = []


def check(cond, what):
    if not cond:
        bad.append(what)
        print('  FAILED: ' + what)
    return cond


def up(port):
    for _ in range(60):
        try:
            socket.create_connection(('127.0.0.1', port), timeout=0.5).close()
            return True
        except OSError:
            time.sleep(0.25)
    return False


procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'generic-modules'],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                  env=dict(os.environ, WEB_DIR=str(web))))
    check(up(PORT), 'webmock on %d did not start' % PORT)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        print('the module pages while they poll')
        got = subprocess.run(['node', str(HERE / 'test' / 'review562_gateway_live_ui.js')], capture_output=True, text=True,
                             timeout=1500, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'port': PORT, 'shots': shots})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 30, 'the page checked too little: %r' % res.get('checked'))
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
