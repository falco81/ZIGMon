#!/usr/bin/env python3
"""Firmware 1.3.2 (additive, esp32/PROTOCOL.md 18.5): the Wi-Fi sniffer's page when ZIGMon has told the gateway the
user's own network from UniFi - against esp32/tests/webmock.py (state "sniffer-unifi"), the page as the firmware serves
it (web_assets.h unpacked, with its CSP).

  * the Security tab and Settings: "Your network from ZIGMon (UniFi): 2 SSIDs, 2 access points, updated 4 min ago."
    with how many of its access points are heard, the channels, the alerts cleared; the learn line says where the
    watched SSIDs come from;
  * the Access points tab: the user's access points tagged "Yours" (a green pill with an icon), "UniFi <AP name>" below
    (both radios of one AP, a second SSID), the twins not; the detail says so and offers no "Trust" button; (PROTOCOL.md
    23.8) a Shelly's soft AP and a client ZIGMon has tagged "Yours" with ZIGMon's name;
  * an evil-twin alert raised before the description for an access point that turned out to be the user's: cleared,
    with "Your access point <AP> (from ZIGMon, UniFi): cleared automatically"; the real twins still alert;
  * without the description ("sniffer-alerts"): (1.3.4) a grey line "not received" saying where it is switched on
    (ZIGMon: Settings → Devices → ESP32 gateways), nothing marked, nothing cleared; the trusted access points tagged
    "Trusted" (violet);
  * desktop, phone and light theme: no page error, nothing wider than the window; screenshots.

    python3 test/review5632_wifisniff_unifi_ui.py < /dev/null
    SHOTS=/some/dir python3 test/review5632_wifisniff_unifi_ui.py < /dev/null     # keeps the screenshots

Ports 21795-21796 (webmock). Every name and address is made up (02:00:5E:.. / 06:00:5E:.., "Home Wi-Fi").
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
W = Path(tempfile.mkdtemp(prefix='zigmon-wifiown-ui-'))
STATES = {'sniffer-unifi': 21795, 'sniffer-alerts': 21796}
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review5632_wifisniff_unifi_ui.js')], capture_output=True, text=True,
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
        check(res.get('checked', 0) >= 50, 'the page checked too little: %r' % res.get('checked'))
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
