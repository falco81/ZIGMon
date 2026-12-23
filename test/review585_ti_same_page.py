#!/usr/bin/env python3
"""Gateway firmware 1.10.0: the SLZB-06U's CC2652P page is the SLZB-06Mg26U's EFR32 page (a report: "the UI and functions of
the CC2652P radio differ from the EFR32 radio - they must be EXACTLY the same, not only for the router but for every mode").
For each radio mode - ZIGMon radio, the coordinator, the router, the Thread RCP - webmock's EFR32 scenario is drawn twice: as
the EFR32 page, and answered as an SLZB-06U's gateway answers (test/review585_ti_same_page.js). Both pages must show the same
cards in the same order, with the same rows, section heads and buttons (only the chip's words differ), Images from ZIGMon
included; the "Around it" map in the router's and the coordinator's mode (the coordinator's from ZIGMon's network map), on
both chips, and never in the others.

Fails before 1.10.0 (the CC2652P router's one card, no Images from ZIGMon, no coordinator map).

    python3 test/review585_ti_same_page.py < /dev/null

Ports 21870-21873 (webmock). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-tisame-'))
SHOTS = Path(os.environ.get('SHOTS') or (W / 'shots'))
SCEN = [('efr32', 21870), ('efr32-ncp', 21871), ('efr32-rcp', 21872), ('efr32-router', 21873)]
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
    for scen, port in SCEN:
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), scen],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web))))
        check(up(port), 'webmock %s on %d did not start' % (scen, port))
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        cfg = {'scenarios': SCEN, 'shots': str(SHOTS)}
        got = subprocess.run(['node', str(HERE / 'test' / 'review585_ti_same_page.js')], capture_output=True, text=True,
                             timeout=900, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        if 'checked' not in res and not res.get('bad'):
            res = {'bad': ['the page script said nothing: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for s_ in res.get('said') or []:
            print('  ' + s_)
        check(res.get('checked', 0) >= 30, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
finally:
    for proc in procs:
        proc.terminate()
        try:
            proc.wait(5)
        except Exception:                                   # noqa: BLE001
            proc.kill()
    shutil.rmtree(str(W), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
