#!/usr/bin/env python3
"""5.81: Flash a new ESP - from the browser over USB (Web Serial, Espressif's esptool-js), Settings -> Devices:

  * the page (Playwright, desktop and phone; a fake USB port and a fake esptool.js answering as an ESP in its ROM
    bootloader, then as the gateway's console): Connect (the port chooser asked for the USB-serial chips' vendors),
    the chip read (its name, flash size, MAC, the USB chip), the boards of that chip offered (the Waveshare kit likely
    over its CH343), a backup asked - none by default for a new ESP; taken, the whole flash read into a downloaded
    file - Flash: the factory image ZIGMon hands over written at 0x0, erased first, flash settings kept, the MD5 of the
    image handed for the verify (flMd5, as Python's), restarted, the port let go; Escape and the X do nothing while it
    writes; Set up on its console: status read, Wi-Fi scanned and set, the admin password typed twice - neither ever
    in the console shown nor sent to ZIGMon; ZIGMon: `pair` gives the code and the fingerprint over USB, the
    fingerprint ZIGMon sees must be the same (another one: not paired), then ZIGMon's own wizard (Detect) goes on;
    refused: a 4 MB flash, an ESP32-C3, a firmware whose SHA-256 is not the signed one (nothing written), no Web Serial;
  * web/esptool.js: esptool-js 0.7.1's bundle.js byte for byte (its npm SHA-512), a module with ESPLoader and
    Transport, its licence beside it, installed with the web files;
  * the source package for Arduino IDE: README.txt says what to install - the board package and every library at the
    version tools/build-firmware.sh builds with, the same with arduino-cli; each ARDUINO-IDE.txt names them.
Fails before: there was no Flash a new ESP, no esptool.js, no install guide in the zip.

    python3 test/review581_flash_usb.py < /dev/null          (SHOTS=/dir keeps the screenshots, NO_PAGE=1 leaves the page out)

Ports 21810 (the API), 21816 (php -S). Every name, key and password is made up.
"""
import base64
import hashlib
import struct
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE / 'tools'))
W = Path(tempfile.mkdtemp(prefix='zigmon-flashusb-'))
API_PORT, PHP_PORT = 21810, 21816
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.05):
    end = time.time() + secs
    while time.time() < end:
        try:
            got = fn()
        except Exception:                                   # noqa: BLE001
            got = None
        if got:
            return got
        time.sleep(step)
    return None


import esp32_fw_dist                                        # noqa: E402

print('web/esptool.js: esptool-js 0.7.1, unchanged')
js = (HERE / 'web' / 'esptool.js').read_bytes()
end = js.index(b'*/\n') + 3
check(b'esptool-js 0.7.1' in js[:end] and b'Apache License 2.0' in js[:end], 'its header')
check(hashlib.sha256(js[end:]).hexdigest() == 'd6a4b0b7c9b747a7370cfa976164a962f56332d5faa7c3b45cdb95a2a8b1d456', 'the bundle is not npm esptool-js@0.7.1 bundle.js (%s)'
      % hashlib.sha256(js[end:]).hexdigest())
got = subprocess.run(['node', '-e', "import(process.argv[1]).then(m => console.log(Object.keys(m).sort().join(',')))",
                      str(HERE / 'web' / 'esptool.js')], capture_output=True, text=True, timeout=60)
names = got.stdout.strip().split(',')
check('ESPLoader' in names and 'Transport' in names, 'esptool.js is not a module with ESPLoader and Transport: %r' % (got.stdout + got.stderr)[:300])
lic = (HERE / 'web' / 'esptool-js.LICENSE.txt').read_text()
check('Apache License' in lic and 'Version 2.0' in lic, 'the licence beside it')
inst = (HERE / 'install.sh').read_text()
check(inst.count('"$SOURCE_DIR/web/esptool.js" "$WEB_DIR/esptool.js"') == 2 and 'web/favicon.svg web/esptool.js' in inst,
      'install.sh does not install web/esptool.js (both the install and the upgrade)')

print('the source package: what to install')
pins = esp32_fw_dist.build_pins()
sh = (HERE / 'tools' / 'build-firmware.sh').read_text()
check(pins['core_version'] == re.search(r'^CORE_VERSION="([^"]+)"', sh, re.M).group(1) and len(pins['libs']) >= 6
      and ('NimBLE-Arduino', '2.6.0') in pins['libs'] and ('ArduinoJson', '7.4.3') in pins['libs'], 'build_pins: %r' % pins)
readme = esp32_fw_dist.readme_text().decode()
check('esp32 by Espressif Systems' in readme and pins['core_version'] in readme and pins['core_index'] in readme,
      'README.txt: the board package')
for n, v in pins['libs']:
    check(re.search(r'^\s+%s\s+%s\s' % (re.escape(n), re.escape(v)), readme, re.M) is not None, 'README.txt: %s %s' % (n, v))
check('arduino-cli lib install ' + ' '.join('"%s@%s"' % x for x in pins['libs']) in readme
      and 'arduino-cli core install %s@%s' % (pins['core'], pins['core_version']) in readme, 'README.txt: arduino-cli')
check('Flash a new ESP' in readme, 'README.txt: the first flash from ZIGMon')
for folder, chip, board, define, ide in esp32_fw_dist.VARIANTS:
    t = esp32_fw_dist.ide_text(folder, chip, board, define, ide).decode()
    if chip == 'rp2350':   # (Pico) the Raspberry Pi Pico 2 W: arduino-pico, ArduinoJson and the ZigmonPico library beside it
        pp = esp32_fw_dist.pico_pins()
        check(pp['core_version'] in t and pp['core_index'] in t and all('%s %s' % x in t for x in pp['libs']) and 'ZigmonPico' in t,
              '%s/ARDUINO-IDE.txt does not name what to install' % folder)
        continue
    check('esp32 by Espressif Systems %s' % pins['core_version'] in t and all('%s %s' % x in t for x in pins['libs']),
          '%s/ARDUINO-IDE.txt does not name what to install' % folder)
names = [n for n, _d in esp32_fw_dist.src_zip_entries(esp32_fw_dist.SKETCH)]
check(names[0] == 'README.txt', 'README.txt first in the zip')

if os.environ.get('NO_PAGE'):
    print('(the page left out: NO_PAGE)')
else:
    for p_ in (API_PORT, PHP_PORT):
        for _ in range(45):                                 # a run just before leaves it in TIME_WAIT for a minute
            s = socket.socket()
            try:
                s.bind(('127.0.0.1', p_))
                s.close()
                break
            except OSError:
                s.close()
                time.sleep(2)
        else:
            print('port %d stays busy' % p_)
            sys.exit(2)
    sys.argv = ['zigmon']
    sys.path.insert(0, str(HERE))
    import zigmon                                           # noqa: E402
    import mockesp                                          # noqa: E402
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
    app = mockesp.fw_image('1.7.1', chip='esp32c5', size=50000)
    head = bytearray(b'\xff' * 0x10000)
    head[0x2000:0x2004] = b'\xe9\x03\x02\x4f'
    # (5.82.1) the real partition table of the builds, so an update into the other slot finds the same one on the ESP
    table = bytearray(b'\xff' * 0xC00)
    for i, (t, st, off, sz, lab) in enumerate([(1, 2, 0x9000, 0x5000, b'nvs'), (1, 0, 0xE000, 0x2000, b'otadata'), (0, 0x10, 0x10000, 0x600000, b'app0'),
                                                (0, 0x11, 0x610000, 0x600000, b'app1'), (1, 0x81, 0xC10000, 0x3E0000, b'ffat'), (1, 3, 0xFF0000, 0x10000, b'coredump')]):
        table[i * 32:i * 32 + 32] = b'\xaa\x50' + bytes([t, st]) + struct.pack('<II', off, sz) + lab.ljust(16, b'\0') + b'\0' * 4
    head[0x8000:0x8C00] = table
    factory = bytes(head) + app
    check(zigmon.esp_factory_problem(factory, 'esp32c5') is None, 'the fake factory image')
    fp = hashlib.sha256(b'a made-up certificate').hexdigest()
    cfg = {'fw': '1.7.1', 'fp': fp, 'fpPretty': ':'.join(fp[i:i + 2].upper() for i in range(0, 64, 2)),
           'builds': [{'chip': 'esp32s3', 'board': 'generic', 'board_name': 'ESP32 board (generic)', 'size': len(factory), 'sha256': hashlib.sha256(factory).hexdigest()},
                      {'chip': 'esp32s3', 'board': 'slzb-06mg26u', 'board_name': 'SMLIGHT SLZB-06Mg26U', 'size': len(factory), 'sha256': hashlib.sha256(factory).hexdigest()},
                      {'chip': 'esp32c5', 'board': 'generic', 'board_name': 'ESP32 board (generic)', 'size': len(factory), 'sha256': hashlib.sha256(factory).hexdigest()},
                      {'chip': 'esp32c5', 'board': 'ws-c5-wifi6-kit', 'board_name': 'Waveshare ESP32-C5-WIFI6-KIT', 'size': len(factory), 'sha256': hashlib.sha256(factory).hexdigest()}],
           'factoryB64': base64.b64encode(factory).decode(), 'factorySize': len(factory), 'factorySha': hashlib.sha256(factory).hexdigest(),
           'factoryMd5': hashlib.md5(factory).hexdigest(), 'wifiPass': 'made-up wifi pw 77', 'adminPass': 'made-up admin pw 99',
           'table': list(table),
           'md5In': [[], list(b'abc'), list(range(256)) * 3, list(b'x' * 55), list(b'y' * 56), list(b'z' * 64)]}
    cfg['md5Out'] = [hashlib.md5(bytes(x)).hexdigest() for x in cfg['md5In']]
    # (5.83) SMLIGHT's SLZB-OS for a classic ESP32 SLZB-06 (its bootloader at 0x1000), as ZIGMon hands it over
    sl = bytearray(b'\xff' * 0x10000)
    sl[0x1000:0x1004] = b'\xe9\x03\x02\x4f'
    sl[0x8000:0x8C00] = table
    slzb = bytes(sl) + mockesp.fw_image('1.7.1', chip='esp32', size=40000, marker=False)
    check(zigmon.esp_factory_problem(slzb, 'esp32') is None, 'the fake SLZB-OS image')
    cfg.update(slzbB64=base64.b64encode(slzb).decode(), slzbSize=len(slzb), slzbSha=hashlib.sha256(slzb).hexdigest())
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
        until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
        if not node_path or not (Path(node_path) / 'playwright').exists():
            print('(the page left out: no playwright)')
        else:
            print('the page: Flash a new ESP, desktop and phone')
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            (W / 'cfg.json').write_text(json.dumps(dict(cfg, base='http://127.0.0.1:%d' % PHP_PORT, shots=shots)))
            got = subprocess.run(['node', str(HERE / 'test' / 'review581_flash_usb.js')], capture_output=True, text=True, timeout=900,
                                 cwd=str(W), stdin=subprocess.DEVNULL,
                                 env=dict(os.environ, NODE_PATH=node_path, H_CFG_FILE=str(W / 'cfg.json')))
            try:
                res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
            except ValueError:
                res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-1500:]]}
            for b_ in res.get('bad') or []:
                check(False, 'page: ' + b_)
            for s_ in res.get('said') or []:
                print('  ' + s_)
            check(res.get('checked', 0) >= 90, 'the page checked too little: %r' % res.get('checked'))
            print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
    finally:
        php.terminate()
shutil.rmtree(str(W), ignore_errors=True)
print('review581 Flash a new ESP over USB: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
