#!/usr/bin/env python3
"""BLE presence (phones, PROTOCOL.md 11.13): the gateway's "Add a phone" guide, against esp32/tests/webmock.py - the
page as the firmware serves it (web_assets.h unpacked, with its CSP).

  * "ble-phones-off": the Bluetooth remote is off - step 1 says to switch it on (a link to its page), steps 2 and 3
    wait; "Enter a key by hand" opens the tag form with only the key field;
  * "ble-phones-pairing": the remote on, pairing open with its countdown; a phone pairs, appears in step 3 with
    "Use for presence"; adding it (forget as a remote: on) makes a phone tag and the card says "Phone · key ••xx";
  * "ble-phones": a phone already a tag ("added: ..."), a Pixel to add, a TV without a key (no button); the tag card
    of a phone; Find nearby: the resolved iPhone says "added", a phone on a rotating address offers "Add a phone";
  * desktop and phone width: no page error, nothing wider than the window, no button clipped; screenshots of each.

    python3 test/esp32_ble_phones_ui.py < /dev/null
    SHOTS=/some/dir python3 test/esp32_ble_phones_ui.py < /dev/null     # keeps the screenshots

Ports 21761-21763. Every name, address and key here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwphones-'))
MODES = {'ble-phones-off': 21761, 'ble-phones-pairing': 21762, 'ble-phones': 21763}
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for mode, port in MODES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web), BLE_LEARN_S='2')))
    for port in MODES.values():
        end = time.time() + 15
        while time.time() < end:
            try:
                socket.create_connection(('127.0.0.1', port), 0.2).close()
                break
            except OSError:
                time.sleep(0.1)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'bases': {m: 'http://127.0.0.1:%d' % p for m, p in MODES.items()}, 'shots': shots}
        got = subprocess.run(['node', str(HERE / 'test' / 'esp32_ble_phones_ui.js')], capture_output=True, text=True,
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
    for proc in procs:
        proc.terminate()
        try:
            proc.wait(5)
        except Exception:                                   # noqa: BLE001
            proc.kill()
    shutil.rmtree(str(W / 'web'), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
