#!/usr/bin/env python3
"""Gateway firmware 1.3.0, the web UI's live refresh (a bug seen on two boards: "I can't type into the REPLACE field,
it keeps refreshing and what I type disappears; I can't select and copy text either").

The pages poll the gateway and draw their cards again. Against esp32/tests/webmock.py with CHURN=1 (the live numbers
move on every answer, so every poll really draws something new), on every page - Overview, Wi-Fi, Network (Ethernet
too), ZIGMon, System (storage, board), Firmware, and every module page: Yeelock, Status LED (RGB and the SLZB's own
LEDs), BLE sensors, BLE presence, Infrared, 433 MHz, Light remotes, Board button, Gateway health, EFR32 radio,
(5.62) GPIO, I2C sensors, 1-Wire, local rules, the fallback Wi-Fi networks and the backup / recovery cards, and (1.3.0)
the Wi-Fi mode and every tab of the Wi-Fi sniffer (its tables patched in place while a filter is typed in):

  * text typed into every field (and not saved) stays through three refreshes after the focus left it;
  * a focused field keeps its focus, value and caret through three refreshes, and typing goes on;
  * a focused select is not replaced; open <details>, a scrolled list and the window's scroll do not move;
  * a text selection in a status card survives three refreshes (and the refreshes come back once it ends);
  * the card text is selectable; selecting text in an Overview card does not open the card;
  * the typed confirmations work: REPLACE on the EFR32 page (then Install) and in its .gbl sheet (Restore Zigbee),
    erase for the data partition, FACTORY RESET with the admin password, the password asked again; (5.62) a rule's
    editor and a GPIO pin's editor while the page polls behind them, the backup's passphrase, and "restore" with the
    passphrase that opens a backup's secrets in the restore sheet.

    python3 test/review562_esp32_ui_refresh.py < /dev/null

Ports 21260-21265, 21249 and 21355-21356 (webmock). The web UI as the firmware serves it (web_assets.h unpacked, with its CSP).
"""
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-uirefresh-'))
STATES = {'app': (21260, 'app'), 'efr': (21261, 'efr32-zigbee'), 'efr2': (21262, 'efr32-zigbee'),
          'slzb': (21263, 'slzb-max'), 'slzboff': (21264, 'slzb-max-off'), 'gen': (21265, 'generic-modules'),
          # (1.3.0) ZIGMon radio running: the Radio firmware card's offers and GitHub, the Diagnostics card
          'efrok': (21249, 'efr32'),
          'sniff': (21355, 'sniffer-alerts'), 'wifioff': (21356, 'wifi-off')}   # (1.3.0) the Wi-Fi mode, the Wi-Fi sniffer
PASSWORD = 'gateway pass 1'      # webmock's admin password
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


def post(port, path, body):
    req = urllib.request.Request('http://127.0.0.1:%d/api%s' % (port, path), data=json.dumps(body).encode(),
                                 headers={'Content-Type': 'application/json'}, method='POST')
    with urllib.request.urlopen(req, timeout=20) as r:
        return json.loads(r.read() or b'{}')


def gbl():
    """A small .gbl as SMLIGHT's Zigbee firmware would be: header, application tag (Zigbee), END with its CRC."""
    b = struct.pack('<II', 0x03A617EB, 8) + struct.pack('<II', 0x03000000, 0)
    b += struct.pack('<II', 0xF40A0AF4, 28) + struct.pack('<III', 1, 0x07040300, 0) + b'Zigbee NCP'.ljust(16, b'\0')
    b += struct.pack('<II', 0xFD0303FD, 64) + bytes(64)                        # some programme data
    b += struct.pack('<II', 0xFC0404FC, 4)
    return b + struct.pack('<I', zlib.crc32(b) & 0xFFFFFFFF)


procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for name, (port, mode) in STATES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web), BLE_LEARN_S='5', CHURN='1')))
    for port, _ in STATES.values():
        check(up(port), 'webmock on %d did not start' % port)
    # every module on, so every module page draws its live cards
    for mid in ('blesense', 'blepresence', 'button', 'health', 'ir', 'rf433', 'lightremote'):
        check(post(STATES['app'][0], '/m/%s/enabled' % mid, {'enabled': True}).get('enabled') is True, 'switching %s on' % mid)
    (W / 'zigbee.gbl').write_bytes(gbl())
    # (5.62) a configuration backup with its secrets, for the restore sheet
    (W / 'gateway-backup.json').write_text(json.dumps(post(STATES['gen'][0], '/backup/export', {'secrets': True, 'passphrase': 'correct horse'})))

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        cfg = {'ports': {k: v[0] for k, v in STATES.items()}, 'password': PASSWORD, 'gbl': str(W / 'zigbee.gbl'),
               'backup': str(W / 'gateway-backup.json')}
        got = subprocess.run(['node', str(HERE / 'test' / 'review562_esp32_ui_refresh.js')], capture_output=True, text=True,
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
        check(res.get('checked', 0) >= 200, 'the page checked too little: %r' % res.get('checked'))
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
