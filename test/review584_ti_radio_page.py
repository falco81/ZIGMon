#!/usr/bin/env python3
"""Gateway firmware 1.9.0: the SLZB-06U's CC2652P on the EFR32's radio page (a report: "the upgrade and the whole radio UI
of this model look different - everything must be the same as on the other ESPs"). Against esp32/tests/webmock.py (the web
UI as the firmware serves it), its efr32radio calls answered as an SLZB-06U's gateway answers them (the page script's
routes): the module "CC2652P radio", status chip cc2652p, the mode JSON of mod_tiradio.cpp's efrModeJson, the Radio
firmware card's JSON of mod_efr32radio.cpp's tiFwJson. On a desktop and a phone:

  * the same cards as the EFR32's: Radio mode with its four tiles (ZIGMon radio, the Z-Stack coordinator and router, the
    Thread RCP), the coordinator's bridge, the Radio firmware card, Images from GitHub (ZIGMon radio's CC2652P image and the
    pinned Z-Stack images, every build), Upload a .hex - and no separate "Zigbee radio" page or note;
  * the chip's own words: CC2652P, the TI ROM bootloader, adapter zstack, ZHA's ZNP - never EFR32, Gecko, EmberZNet or .gbl;
  * (1.10.0) Images from ZIGMon as on the EFR32 (ZIGMon radio built in; the modes' images ZIGMon offers);
  * a switch with an upload: the sheet takes a .hex, uploads it (begin with its name, chunks) and switches with mode_set
    {mode: zigbee_router, source: upload};
  * the router without a console (Koenkk's plain build): its own card - what runs, its image and fingerprint, Restart
    router; ZIGMon's builds with the console have the EFR32's router cards (test/review585_ti_same_page.py).

Fails on the UI before 1.9.0 (its CC2652P only on a "Zigbee radio" page, a note on this one).

    python3 test/review584_ti_radio_page.py < /dev/null

Port 21860 (webmock). Every name and address is made up.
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
W = Path(tempfile.mkdtemp(prefix='zigmon-tipage-'))
SHOTS = Path(os.environ.get('SHOTS') or (W / 'shots'))
PORT = 21860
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


proc = None
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    proc = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(PORT), 'efr32-ncp'],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                            env=dict(os.environ, WEB_DIR=str(web)))
    check(up(PORT), 'webmock on %d did not start' % PORT)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        cfg = {'port': PORT, 'shots': str(SHOTS)}
        got = subprocess.run(['node', str(HERE / 'test' / 'review584_ti_radio_page.js')], capture_output=True, text=True,
                             timeout=900, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 40, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
        if os.environ.get('SHOTS'):
            print('  screenshots in ' + str(SHOTS))
finally:
    if proc:
        proc.terminate()
        try:
            proc.wait(5)
        except Exception:                                   # noqa: BLE001
            proc.kill()
    shutil.rmtree(str(W), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
