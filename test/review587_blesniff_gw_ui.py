#!/usr/bin/env python3
"""(gateway firmware 1.11.0) The Bluetooth sniffer's page on the gateway's own web UI (module blesniff) - against
esp32/tests/webmock.py (esp32/tests/webmock_blesniff.py), the page as the firmware serves it (web_assets.h unpacked, with
its CSP). The page half is test/review587_blesniff_gw_ui.js (ZIGMon's own side: test/review587_blesniff_ui.py):

  * the nav entry "Bluetooth sniffer" (the bluetooth icon) right after the Wi-Fi sniffer's, its dot green when on and
    quiet, red with a recent critical alert;
  * Devices: the table sorted by signal (strongest first, the other way round on a click), the filter, the separated
    AirTag marked red, a row's sheet with everything heard and its Trust switch posting x/trust; (23.8) the "Yours" and
    "Trusted" tags (a device ZIGMon has, with ZIGMon's name; a sensor set up here), All / Yours / Others; (23.7) a reading
    in the Kind column; the sheet's sections (Readings as tiles, Beacon, Identity, Signal, Raw advertisements) for a BTHome
    thermometer, a Ruuvi, an Eddystone TLM, an iBeacon, one ZIGMon has, and an encrypted one without a key (nothing decoded);
  * Trackers: the trackers only, the separated AirTag "following" with its bar full, the trusted one without an alert;
  * Activity: the two 60-minute charts, the kinds as bars (trackers amber), the scan duty, the EFR32 feeding the scanner;
  * Security: the counters, the alerts newest first, Clear (posts x/clear_alerts);
  * Export: the pcap with the admin password (a one-time link) and the device table as CSV made in the browser;
  * Settings: the schema form in groups, saved (posts /m/blesniff/settings); (23.8) "Your devices from ZIGMon" by kind,
    heard now, Refresh now (posts x/known_refresh), and "not received yet" without a list;
  * off and not running: the chip, the banner, Settings still there; a board without PSRAM: no capture;
  * a phone (390 px): every tab without a horizontal page scroll; no page error anywhere.
Screenshots (deviceScaleFactor 2) go to SHOTS=dir (default: a temporary directory).

    python3 test/review587_blesniff_gw_ui.py < /dev/null

Ports 21880-21884 (webmock). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-blesniff-gw-ui-'))
STATES = {'blesniff': 21880, 'blesniff-off': 21881, 'blesniff-wait': 21882, 'blesniff-nopsram': 21883, 'blesniff-empty': 21884}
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review587_blesniff_gw_ui.js')], capture_output=True, text=True,
                             timeout=800, cwd=str(W), stdin=subprocess.DEVNULL,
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
    shutil.rmtree(str(W), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
