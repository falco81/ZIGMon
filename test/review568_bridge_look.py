#!/usr/bin/env python3
"""Gateway firmware 1.3.6: what went over the Zigbee coordinator's / Thread RCP's TCP bridge, on the EFR32 radio page
(asked for: "the other radios show logs and information like the router"). Against esp32/tests/webmock.py (the web UI as
the firmware serves it: web_assets.h unpacked, with its CSP), on a desktop and a phone:

  * the coordinator, a client connected: "What went over the bridge" - the last hour per minute both ways (60 bars each
    way, the hour's totals and the busiest minute), the ASH frames by kind (data each way, ACK, NAK, resets, errors) with
    the link's health said ("The link is clean"), the bridge's log newest first (connected, took over, left with what it
    moved, refused with why, the radio restarted);
  * the Thread RCP, nobody connected: Spinel/HDLC frames only (no ACK/NAK tiles), the empty hour said, the log;
  * the bridge card says why there is no console in these modes;
  * no horizontal scrolling on the phone, no page error.
Fails before 1.3.6: there was no such card.

    python3 test/review568_bridge_look.py < /dev/null

Ports 22410-22411 (webmock). Every address is made up (documentation ranges).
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
W = Path(tempfile.mkdtemp(prefix='zigmon-blook-'))
SHOTS = Path(os.environ.get('SHOTS') or (W / 'shots'))
STATES = {'ncp': (22410, 'efr32-ncp'), 'rcp': (22411, 'efr32-rcp')}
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
        cfg = {'ports': {k: v[0] for k, v in STATES.items()}, 'shots': str(SHOTS)}
        got = subprocess.run(['node', str(HERE / 'test' / 'review568_bridge_look.js')], capture_output=True, text=True,
                             timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 30, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
        if os.environ.get('SHOTS'):
            print('  screenshots in ' + str(SHOTS))
finally:
    for p in procs:
        p.terminate()
    for p in procs:
        try:
            p.wait(5)
        except Exception:                                   # noqa: BLE001
            p.kill()
    shutil.rmtree(str(W), ignore_errors=True)

print('review568 the bridge\'s look: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
