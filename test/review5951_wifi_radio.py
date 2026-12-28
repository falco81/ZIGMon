"""(5.95.1) The Wi-Fi radio on the gateway's own Wi-Fi page: its TX power and power save, the Network page's settings
here too - the power chosen from the gateway's steps, the change tried (POST /net with every other setting as it is),
against esp32/tests/webmock.py "app" (test/review5951_wifi_radio.js, a desktop and a phone).

    python3 test/review5951_wifi_radio.py < /dev/null

Fails before: the Wi-Fi page had no Radio card (the TX power only on the Network page). Port 20596.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-wifiradio-'))
PORT = 20596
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
    proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'app'],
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review5951_wifi_radio.js')], capture_output=True, text=True,
                             timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PORT, 'shots': shots})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, b_)
        check(res.get('checked', 0) >= 8, 'the page checked too little: %r' % res.get('checked'))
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
