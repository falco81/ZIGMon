#!/usr/bin/env python3
"""Gateway firmware 1.3.0, the Zigbee router's builds on the EFR32 page: the signed release pins the standard router
(6 end-device children) and ZIGMon's "64 children" build of it (esp32/dist/firmware.json radio_third_party, "variant").
Against esp32/tests/webmock.py (the web UI as the firmware serves it: web_assets.h unpacked), states efr32-router (the
standard build installed) and efr32-router-64 (the 64-children build), on a desktop and a phone: the image named with its
build ("EmberZNet router 8.0.3.0 (64 children)"), the firmware card's pin of the installed build with the other listed
apart (never offered as its update), Install again… offering the builds (the installed one marked and chosen), the
mode_set request naming the chosen variant (none for the standard build), no choice for a mode with one pin.
Fails on the UI before variants (one pin per mode, no choice).

    python3 test/review565_efr32_variants.py < /dev/null

Ports 21850-21853 (webmock). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-efrvar-'))
# a pair per screen: a switch changes the mock's state
STATES = {'desktop/router': (21850, 'efr32-router'), 'desktop/router64': (21851, 'efr32-router-64'),
          'phone/router': (21852, 'efr32-router'), 'phone/router64': (21853, 'efr32-router-64')}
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review565_efr32_variants.js')], capture_output=True, text=True,
                             timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 34, 'the page checked too little: %r' % res.get('checked'))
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
