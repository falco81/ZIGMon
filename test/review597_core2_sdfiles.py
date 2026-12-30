"""(esp32 sdcard 1.1.0) The microSD card on the gateway's System page (esp32/tests/webmock.py "core2"):

  * the card: mounted, how full it is (a used / free bar), its partitions from its MBR (a map and a list: FAT32 from
    sector 8192), the volume label, serial and cluster size;
  * the file manager: any folder (the root, /photos/2026, Up, the breadcrumbs), the shared filter (qsAttach, field
    syntax), sort by size, a new folder, an upload in 16 KB raw pieces (a 40 000-byte file: 3 pieces) into the folder
    shown, the download streamed (a one-time link with the file's bytes), rename and move to another folder, delete
    (a folder with everything in it only after asking);
  * Format: only after FORMAT is typed, then its progress - the phases (unmount, the FAT, the root folder, mount), a
    percentage and the time - and the empty card;
  * the Audio page's microSD card opens it at /rec (test/review595_core2_gwpage.js).

(test/review597_core2_sdfiles.js, a desktop and a phone)

    python3 test/review597_core2_sdfiles.py < /dev/null

Fails before sdcard 1.1.0 (no microSD card on the System page). Port 20598.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-c2sdfm-'))
PORT = 20598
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
        got = subprocess.run(['node', str(HERE / 'test' / 'review597_core2_sdfiles.js')], capture_output=True, text=True,
                             timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps({'base': 'http://127.0.0.1:%d' % PORT, 'shots': shots})))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, b_)
        check(res.get('checked', 0) >= 30, 'the page checked too little: %r' % res.get('checked'))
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
