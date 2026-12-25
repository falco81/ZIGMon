#!/usr/bin/env python3
"""The one search box (qsAttach, as ZIGMon's) on the gateway's own pages, against esp32/tests/webmock.py - the page
as the firmware serves it (web_assets.h unpacked, with its CSP):

  * the Wi-Fi sniffer's access points, clients and channels, the Bluetooth sniffer's devices, the "Add from heard
    devices" picker and the AC unit's brand filter: each box has the funnel and the x; the funnel and Ctrl+Space
    open the suggestions (the list's columns, the same footer as ZIGMon's), Esc closes them (and not the sheet);
  * after "field:" the values the column holds, with their counts, most first; Enter / Tab take one and the rows
    are those; a OR b, -word, -field:value and field:a OR field:b change the rows; a plain word finds what it did;
  * the suggestions stay through the page's 2 s redraw; a phone's 420 px: they fit, nothing is wider than it.

    python3 test/esp32_qsearch_ui.py < /dev/null
    SHOTS=/some/dir python3 test/esp32_qsearch_ui.py < /dev/null     # keeps the screenshots

Ports 21931-21933 (webmock). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwqs-'))
STATES = {'sniffer': 21931, 'blesniff': 21932, 'irrf': 21933}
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
        got = subprocess.run(['node', str(HERE / 'test' / 'esp32_qsearch_ui.js')], capture_output=True, text=True,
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
        check(res.get('checked', 0) >= 90, 'the page checked too little: %r' % res.get('checked'))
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
