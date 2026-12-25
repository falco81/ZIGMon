#!/usr/bin/env python3
"""(5.90) Flash a new ESP / Set up over USB for the classic ESP32 (ESP32-D0WDQ6 and later, the ESP32-WROOM-32 board
profile `esp32-wroom32`, 4 MB flash, no PSRAM) - the page against test/review581_flash_usb.js's fake USB port and fake
esptool.js, and ZIGMon's side of the board:

  * the daemon: the board's name "ESP32-WROOM-32 (classic, 4 MB)"; its factory image (the bootloader at 0x1000, the table at
    0x8000, an app at 0x10000) taken for the esp32, one with the bootloader at 0x0 refused;
  * the page: a classic ESP32 read (chip, 4 MB, no PSRAM) is offered ZIGMon's WROOM-32 build ("likely") beside SLZB-OS, its
    4 MB is enough (an ESP32-S3 with 4 MB is still refused: 16 MB); backed up whole (4 MB); flashed at 0x0 with the image
    as ZIGMon hands it (erased first), restarted; one with the gateway already on it in the 4 MB layout (a small updater in
    factory, the program in ota_0) is found and updated into ota_0 with its otadata, settings kept.

    TMPDIR=/tmp/claude-0/esptmp python3 test/review590_flash_wroom32.py < /dev/null      (SHOTS=/dir keeps the screenshots)

Fails before 5.90 (no WROOM-32 board, a 4 MB flash refused, the one-slot layout not read). Ports 25910 (API), 25911 (php).
"""
import base64
import hashlib
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-wroom32-'))
API_PORT, PHP_PORT = 25910, 25911
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

print('the daemon: the board, its factory image')
check(zigmon.esp_board_name('esp32-wroom32') == 'ESP32-WROOM-32 (classic, 4 MB)' and zigmon.esp_board('esp32-wroom32') == 'esp32-wroom32',
      'the board name: %r' % zigmon.esp_board_name('esp32-wroom32'))
table = bytearray(b'\xff' * 0xC00)
for i, (t, st, off, sz, lab) in enumerate([(1, 2, 0x9000, 0x5000, b'nvs'), (1, 0, 0xE000, 0x2000, b'otadata'),
                                           (0, 0x00, 0x10000, 0x100000, b'factory'), (0, 0x10, 0x110000, 0x2E0000, b'ota_0'),
                                           (1, 3, 0x3F0000, 0x10000, b'coredump')]):
    table[i * 32:i * 32 + 32] = b'\xaa\x50' + bytes([t, st]) + struct.pack('<II', off, sz) + lab.ljust(16, b'\0') + b'\0' * 4
head = bytearray(b'\xff' * 0x10000)
head[0x1000:0x1004] = b'\xe9\x03\x02\x20'                   # the classic ESP32's ROM looks for its bootloader at 0x1000
head[0x8000:0x8C00] = table
updater = mockesp.fw_image('1.12.0', chip='esp32', size=30000)
main = mockesp.fw_image('1.12.0', chip='esp32', size=40000)
factory = bytes(head) + updater + b'\xff' * (0x100000 - len(updater)) + main
check(zigmon.esp_factory_problem(factory, 'esp32') is None, 'the WROOM-32 factory image refused: %r' % zigmon.esp_factory_problem(factory, 'esp32'))
wrong = bytearray(factory)
wrong[0x1000:0x1004] = b'\xff' * 4
wrong[0:4] = b'\xe9\x03\x02\x20'
check(zigmon.esp_factory_problem(bytes(wrong), 'esp32') == 'no bootloader at 0x1000', 'a bootloader at 0x0 for a classic ESP32 taken')

for p_ in (API_PORT, PHP_PORT):
    for _ in range(45):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', p_))
            s.close()
            break
        except OSError:
            s.close()
            time.sleep(2)
LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never', 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
fp = hashlib.sha256(b'a made-up certificate').hexdigest()
sha = hashlib.sha256(factory).hexdigest()
cfg = {'fw': '1.12.0', 'fp': fp, 'fpPretty': ':'.join(fp[i:i + 2].upper() for i in range(0, 64, 2)),
       'builds': [{'chip': 'esp32s3', 'board': 'generic', 'board_name': 'ESP32 board (generic)', 'size': len(factory), 'sha256': sha},
                  {'chip': 'esp32', 'board': 'esp32-wroom32', 'board_name': 'ESP32-WROOM-32 (classic, 4 MB)', 'size': len(factory), 'sha256': sha}],
       'factoryB64': base64.b64encode(factory).decode(), 'factorySize': len(factory), 'factorySha': sha,
       'factoryMd5': hashlib.md5(factory).hexdigest(), 'table': list(table), 'slzbB64': '', 'slzbSize': 0, 'slzbSha': ''}
node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
web = W / 'web'
shutil.copytree(str(HERE / 'web'), str(web))
tx = (web / 'zigmon-api.php').read_text()
tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
(web / 'zigmon-api.php').write_text(tx)
(W / 'token').write_text(d.token)
php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web), stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4'))
try:
    time.sleep(0.6)
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        print('the page: a classic ESP32')
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        (W / 'cfg.json').write_text(json.dumps(dict(cfg, base='http://127.0.0.1:%d' % PHP_PORT, shots=shots,
                                                    fake=str(HERE / 'test' / 'review581_flash_usb.js'))))
        got = subprocess.run(['node', str(HERE / 'test' / 'review590_flash_wroom32.js')], capture_output=True, text=True, timeout=600,
                             cwd=str(W), stdin=subprocess.DEVNULL, env=dict(os.environ, NODE_PATH=node_path, H_CFG_FILE=str(W / 'cfg.json')))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        print('  %d page checks' % res.get('checked', 0))
finally:
    php.terminate()
shutil.rmtree(str(W), ignore_errors=True)
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
