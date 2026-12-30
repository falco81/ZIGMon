"""(esp32 audio 1.4.0) The Core2's Audio page on the gateway's own web page (esp32/tests/webmock.py "core2"):

  * one choice on the page's head - Built-in speaker / Bluetooth speaker / Headphones (TV) / Off - saved as the
    firmware's "mode" (role, output and record_from together), the old role row gone;
  * Test sound enabled with the built-in speaker (it was dim: the page wanted a paired Bluetooth speaker);
  * Test the microphone and "Record 5 s and play it back" with the built-in microphone, its level shown live;
  * Bluetooth chosen while its memory went to the gateway at the start: "Bluetooth needs a restart" with a Restart
    button that waits for the gateway (awaitReboot) - and no cut "Last problem" saying the same;
  * the Bluetooth devices card without Bluetooth: an empty state, no failing Scan; with Bluetooth: the scan's bar
    follows the gateway (the inquiry, then "Reading names..."), answers after the inquiry still shown, the devices
    that are not audio hidden but counted.

(test/review597_core2_audio.js, a desktop and a phone)

    python3 test/review597_core2_audio.py < /dev/null

Fails before audio 1.4.0. Port 20597.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-c2audio-'))
PORT = 20597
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review597_core2_audio.js')], capture_output=True, text=True,
                             timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PORT, 'shots': shots})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, b_)
        check(res.get('checked', 0) >= 20, 'the page checked too little: %r' % res.get('checked'))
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
