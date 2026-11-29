#!/usr/bin/env python3
"""Gateway firmware 1.3.0, the web UI: one module switch, the same everywhere (a user's report with screenshots: most
module pages have the big switch bar at the top, but Infrared and 433 MHz had a blue "is off" banner and a small
toggle inside their settings card).

Against esp32/tests/webmock.py, on the generic board ("app") and the SLZB-06Mg26U ("slzb-max"), on a desktop and a
phone, for every module page (Yeelock, Status LED, BLE sensors, BLE presence, Board button, Gateway health, Infrared,
433 MHz, Light remotes, EFR32 radio (the SLZB), GPIO, I2C sensors, 1-Wire, Local rules, the Wi-Fi sniffer, the Bluetooth remote, and any
module the gateway lists; a page missing from the list fails):

  * exactly one switch bar, the page's first card, with the same parts (icon, "<Module> is on/off", one line, the
    toggle at its end, inside the window on a phone); no other master toggle, no "is off" banner;
  * (the Wi-Fi sniffer: its status card has no toggle of its own and no "The sniffer is off" banner; a toggle titled
    "<Module>: on/off" outside the bar counts as a second switch too)
  * its toggle calls the module's own endpoint: /m/<id>/enabled (the Wi-Fi sniffer too), or /m/<id>/settings with "enabled" (and the pins
    as typed) for the modules that keep their switch with their settings (ir, rf433, lightremote, gpio, i2c, onewire,
    localrules); the mock has the new state, the bar says so, and switching back works;
  * Infrared and 433 MHz off without pins: the toggle is disabled and the bar says why (set the pins below first;
    on the SLZB, that it has no free GPIO header); typing the pins brings the toggle back.

    python3 test/review563_module_switch_ui.py < /dev/null

Ports 21810-21811 (webmock; ZIGMON_TEST_PORT=<n> moves them to n, n+1). The web UI as the firmware serves it (web_assets.h unpacked, with its CSP).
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
W = Path(tempfile.mkdtemp(prefix='zigmon-modswitch-'))
_P = int(os.environ.get('ZIGMON_TEST_PORT') or 21810)   # the first of two ports
STATES = {'generic': (_P, 'app'), 'slzb': (_P + 1, 'slzb-max')}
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review563_module_switch_ui.js')], capture_output=True, text=True,
                             timeout=900, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for line in res.get('said') or []:
            print('  ' + line)
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 300, 'the page checked too little: %r' % res.get('checked'))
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
