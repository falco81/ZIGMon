#!/usr/bin/env python3
"""Gateway firmware 1.1.1: the System page's Storage card (the flash and its partitions), against
esp32/tests/webmock.py - the page as the firmware serves it (web_assets.h unpacked, with its CSP).

  * the card: the flash's size, mode and speed; a map of the whole chip (the bootloader, every
    partition, nothing left over on the 16 MB scheme) and its legend;
  * the app slots: which one runs, which one an update goes to, the version and the image's size
    against the slot, the state (Valid, On trial while a new firmware is on trial); one factory
    partition said to be no good for network updates;
  * NVS: entries used of total with a bar (warned when nearly full), free and usable, namespaces;
  * the other partitions: otadata and coredump with their sizes, the FAT (or SPIFFS) partition
    "not used" - the firmware mounts none;
  * the partition table: label, type/subtype, offset and size of each, in order;
  * at a desktop's width and a phone's: no page error, nothing wider than the window (the table
    neither); screenshots of the card.

    python3 test/review5601_esp32_storage.py < /dev/null
    SHOTS=/some/dir python3 test/review5601_esp32_storage.py < /dev/null     # keeps the screenshots

Ports 20710-20713 (webmock in the states app, fw-pending, fw-nota, lowmem). Every name is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-gwstorage-'))
STATES = {'app': 20710, 'fw-pending': 20711, 'fw-nota': 20712, 'lowmem': 20713}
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
    for state, port in STATES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), state],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web))))
    for port in STATES.values():
        check(up(port), 'webmock on %d did not start' % port)
    # the API itself: what the card is drawn from
    import urllib.request
    s = json.load(urllib.request.urlopen('http://127.0.0.1:%d/api/system' % STATES['app']))['storage']
    labels = [p['label'] for p in s['partitions']]
    check(labels == ['nvs', 'otadata', 'app0', 'app1', 'ffat', 'coredump'], 'the partitions: %r' % labels)
    check(sum(p['size'] for p in s['partitions']) + 0x9000 == s['flash']['size'] == 16 << 20, 'the 16 MB scheme adds up')
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'ports': STATES, 'shots': shots}
        got = subprocess.run(['node', str(HERE / 'test' / 'review5601_esp32_storage_ui.js')], capture_output=True, text=True,
                             timeout=300, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) >= 40, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
finally:
    for p in procs:
        p.terminate()
    for p in procs:
        try:
            p.wait(5)
        except Exception:                                   # noqa: BLE001
            p.kill()
    shutil.rmtree(str(W / 'web'), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
