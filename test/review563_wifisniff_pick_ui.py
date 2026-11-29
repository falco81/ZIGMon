#!/usr/bin/env python3
"""Firmware 1.3.0 (additive): the Wi-Fi sniffer's "Presence by Wi-Fi: tracked devices" picker, and the settings
forms' switches, against esp32/tests/webmock.py - the page as the firmware serves it (web_assets.h unpacked, with
its CSP).

  * "Add from heard devices": the stations the sniffer heard (address, vendor, network, probes, signal, channel,
    frames, last seen); the filter; the sort (stable addresses first by default, last seen, signal); randomised
    addresses (the second hex digit 2, 6, A or E) marked "random - changes, can't be tracked" and added only after
    "Add anyway"; the device already tracked marked (and hidden on request); picking fills a row (name = the vendor,
    the MAC, 10 minutes), Save settings stores it, a reload shows it;
  * the switches of the sniffer's settings ("Send station MACs to ZIGMon", "Presence by Wi-Fi", ...): saved, still on
    after a reload; a save the gateway refuses (NVS full) shows its error, never "Saved";
  * every module page's generic settings form, in every mock state: each switch flipped is in the body Save sends
    (they were all left out: fieldEl gave a switch no data-key);
  * desktop and phone width: no page error, nothing wider than the window; screenshots.

    python3 test/review563_wifisniff_pick_ui.py < /dev/null
    SHOTS=/some/dir python3 test/review563_wifisniff_pick_ui.py < /dev/null     # keeps the screenshots

Ports 21771-21778 (webmock). Every name and address is made up (documentation addresses, RFC 7042).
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
W = Path(tempfile.mkdtemp(prefix='zigmon-wspick-'))
STATES = {'sniffer': 21771, 'app': 21772, 'ble': 21773, 'irrf': 21774, 'generic-modules': 21775, 'slzb-max': 21776,
          'lightremote': 21777, 'sniffer-alerts': 21778}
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
    for mode, port in STATES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web))))
    for port in STATES.values():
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
        cfg = {'ports': STATES, 'shots': shots}
        got = subprocess.run(['node', str(HERE / 'test' / 'review563_wifisniff_pick_ui.js')], capture_output=True, text=True,
                             timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) >= 60, 'the page checked too little: %r' % res.get('checked'))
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
