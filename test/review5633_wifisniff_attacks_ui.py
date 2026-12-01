#!/usr/bin/env python3
"""(esp32/PROTOCOL.md 18.6, additive) The Wi-Fi sniffer's attacks on the user's network and possible jamming on the gateway's
own page - against esp32/tests/webmock.py, the page as the firmware serves it (web_assets.h unpacked, with its CSP).

  * the Security tab, both off ("sniffer"): the "Attacks and jamming" card says both are off, with the way to Settings;
    the new alert kinds are not among the counters;
  * jammed ("sniffer-jam"): the red banner, "Possible jamming on 2.4 GHz" with how long and the evidence, every channel
    red in the strip; the counters of the new kinds (red); the three new alerts in the list with their words;
  * normal but three channels raised ("sniffer-watch"): "Something on 3 channels", not said - a microwave oven; the strip;
  * learning ("sniffer-learn"): "Learning what is normal", "Waiting" for ZIGMon's description;
  * Settings: the new switches and thresholds;
  * desktop and phone: no page error, nothing wider than the window; screenshots (SHOTS=dir keeps them).

    python3 test/review5633_wifisniff_attacks_ui.py < /dev/null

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
W = Path(tempfile.mkdtemp(prefix='zigmon-wsattack-ui-'))
STATES = {'sniffer': 21870, 'sniffer-jam': 21871, 'sniffer-watch': 21872, 'sniffer-learn': 21873}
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review5633_wifisniff_attacks_ui.js')], capture_output=True, text=True,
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
        check(res.get('checked', 0) >= 30, 'the page checked too little: %r' % res.get('checked'))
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
