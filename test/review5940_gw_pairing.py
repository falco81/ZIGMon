"""(1.15.5) The gateway's own web page (web_assets.h as the firmware serves it), against esp32/tests/webmock.py:
  * ZIGMon page while pairing: the code is a highlighted button; a click copies it to the clipboard;
  * ZIGMon takes the code (the mock turns paired after PAIR_AFTER_S): the page shows "Paired" by itself, no reload;
  * a restart where the request on the old socket is never answered (the mock's /api/session hangs while it is
    away): the page reloads by itself once the gateway answers again (it used to wait on that request forever).
    python3 test/review5940_gw_pairing.py < /dev/null
Ports 21271-21272 (webmock). Every name and number here is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwpair-'))
PAIR_PORT, APP_PORT = 21271, 21272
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
    for port, mode, extra in ((PAIR_PORT, 'pairing', {'PAIR_AFTER_S': '14'}), (APP_PORT, 'app', {})):
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web), **extra)))
    for port in (PAIR_PORT, APP_PORT):
        check(up(port), 'webmock on %d did not start' % port)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    cfg = {'pair': PAIR_PORT, 'app': APP_PORT}
    got = subprocess.run(['node', str(HERE / 'test' / 'review5940_gw_pairing.js')], capture_output=True, text=True,
                         timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                         env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
    try:
        res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
    except ValueError:
        res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
    for b_ in res.get('bad') or []:
        check(False, 'page: ' + b_)
    check(res.get('checked', 0) >= 6, 'the page checked too little: %r' % res.get('checked'))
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
