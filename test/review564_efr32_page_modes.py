#!/usr/bin/env python3
"""Gateway firmware 1.3.0, the EFR32 radio page per radio mode (an SLZB-06Mg26U report: in "Zigbee router (EmberZNet)" the
page said "Runs: nothing answers", "not ZIGMon's radio firmware", "Installed: 304 KB written; now: nothing answers" and warned
"It does not run ZIGMon radio" - in a mode chosen on purpose). Against esp32/tests/webmock.py (the web UI as the firmware
serves it: web_assets.h unpacked, with its CSP), on a desktop and a phone:

  * ZIGMon radio: its status, the link test and self-test, the spectrum; its settings (BLE, spectrum, beacon, TX power)
    grouped, the bridge's folded away under "Settings of other modes";
  * the Zigbee router, its console answering (test/mockefr32.py's MockRouter): the header says what runs and names the
    image ("EmberZNet router 8.0.3.0"), the router card its network (node ID, EUI64, PAN, channel, parent, stack), children
    and neighbours with LQI, counters; Identify, the console (one line, the answer shown), Leave (typed LEAVE), Join; the
    firmware card names the image, says the install as the mode's ("Installed the Zigbee router: 304 KB written"), no
    alarm, ZIGMon radio a switch away; no settings of the other modes shown; the spectrum and ZIGMon radio's cards hidden;
  * the router with its console silent: "assumed", said so without "nothing answers";
  * the Zigbee coordinator (a client, and an empty allow-list) and the Thread RCP: the bridge card (address, client with
    its port, last activity, the Zigbee2MQTT / ZHA or otbr-agent lines, Restart radio), the bridge settings of that mode.

Screenshots of every mode into $SHOTS (default: a temporary folder, removed). Fails on the UI before the mode-adaptive page.

    python3 test/review564_efr32_page_modes.py < /dev/null

Ports 21840-21845 (webmock). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-efrmodes-'))
SHOTS = Path(os.environ.get('SHOTS') or (W / 'shots'))
STATES = {'zigmon': (21840, 'efr32'), 'router': (21841, 'efr32-router'), 'router_assumed': (21842, 'efr32-router-assumed'),
          'ncp': (21843, 'efr32-ncp'), 'ncp_nobody': (21844, 'efr32-ncp-nobody'), 'rcp': (21845, 'efr32-rcp')}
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review564_efr32_page_modes.js')], capture_output=True, text=True,
                             timeout=900, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 90, 'the page checked too little: %r' % res.get('checked'))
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

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
