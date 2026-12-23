#!/usr/bin/env python3
"""Gateway firmware 1.10.4: the System page shows the second radio (a report: "can this page show the radio module's RAM and
the like too, on every variant that has it"): its chip, what runs on it and, from ZIGMon radio 1.1.5, its memory (the program
in the flash, the RAM it keeps, the stack's deepest use). An image that reports nothing (a Z-Stack router): the chip's sizes
and a line saying why. Port 21882 (webmock). Every value is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-radiomem-'))
SHOTS = Path(os.environ.get('SHOTS') or (W / 'shots'))
SCEN = [("efr32", 21882)]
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
        cfg = {'port': 21882, 'shots': str(SHOTS)}
        got = subprocess.run(['node', str(HERE / 'test' / 'review5852_radio_mem.js')], capture_output=True, text=True,
                             timeout=900, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for s_ in res.get('said') or []:
            print('  ' + s_)
        check(res.get('checked', 0) >= 20, 'the page checked too little: %r' % res.get('checked'))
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
