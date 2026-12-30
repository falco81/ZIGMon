#!/usr/bin/env python3
"""(esp32 PROTOCOL.md 26) The M5Stack Core2's Screen module page on the gateway's own web page, against
esp32/tests/webmock.py "core2": ZIGMon's screens it got, its pages (home, deck, zigmon, audio, gateway) as thumbnails in
the Pirate Audio HAT's style - shown or hidden, reordered - and the "ZIGMon screens" switch; every change saved;
(screen 1.4.0) the screen lock's card: on / locked, its switch posted, a forgotten PIN removed after a confirmation, the
PIN never shown; (audio 1.3.0) the Audio page's microSD card: files with the shared search box, play, rename, download,
delete, upload in 4 KB pieces, record to the card, recordings to ZIGMon / microSD / both, Format only after FORMAT is
typed; (screen 1.5.0) the IMU wake and Save power switches, the CPU's clock on the Battery card
(test/review595_core2_gwpage.js, a desktop and a phone).

    python3 test/review595_core2_gwpage.py < /dev/null
    SHOTS=/some/dir python3 test/review595_core2_gwpage.py < /dev/null     # keeps the screenshots

Fails before: the Screen module had no pages to choose and no ZIGMon screens (1.4.0: no screen lock card). Port 20595 (webmock "core2").
"""
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-c2page-'))
PORT = 20595
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


proc = None
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'core2'],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                            env=dict(os.environ, WEB_DIR=str(web)))
    end = time.time() + 15
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', PORT), 0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        got = subprocess.run(['node', str(HERE / 'test' / 'review595_core2_gwpage.js')], capture_output=True, text=True,
                             timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PORT, 'shots': shots})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, b_)
        check(res.get('checked', 0) >= 55, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
finally:
    if proc is not None:
        proc.terminate()
        try:
            proc.wait(5)
        except Exception:                                   # noqa: BLE001
            proc.kill()
print()
if bad:
    print('%d failed' % len(bad))
    sys.exit(1)
print('all good')
