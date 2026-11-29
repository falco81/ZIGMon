#!/usr/bin/env python3
"""Gateway firmware 1.3.0 on the SMLIGHT SLZB-06Mg26U ("use its hardware to the full"): the web UI as the firmware
serves it (web_assets.h unpacked, with its CSP), against esp32/tests/webmock.py in the states "slzb-max",
"slzb-max-off" and "app" (a generic board).

  * the Status LED page: on a board without an RGB LED, its own LEDs by name - LED1 (status) GPIO 46 active low,
    LED2 (link) GPIO 45 with its "link" mode - and none of the WS2812 settings; the generic board keeps its RGB card;
  * BLE sensors: Shelly BLU devices by their model names (Find sensors listens actively), their binary sensors, a
    button's last press, a key set (shown ••xx), one encrypted device added with its key; the radio at 100 % on
    Ethernet;
  * the board button and gateway health: their module pages;
  * the System page: the flash mode and clock as the bootloader set them up (DIO 80 MHz on the SLZB), the data
    partition (in use: the log, the events kept for ZIGMon; off: switched on only with "erase" typed), a download
    per partition, the full flash backup with and without NVS (the admin password asked again), the core dump SLZB OS
    left (another firmware's);
  * the Firmware page: SLZB OS in the other slot - the note that the next update overwrites it, its download, "Boot the
    other firmware" with a confirm, no rollback onto it;
  * the Network page: the "Ethernet only" hint after an hour on the cable;
  * the downloads' API: one-time links, names and sizes, the password for what holds secrets;
  * at a desktop's width and a phone's: no page error, nothing wider than the window; screenshots.

    python3 test/review562_esp32_slzbmax.py < /dev/null
    SHOTS=/some/dir python3 test/review562_esp32_slzbmax.py < /dev/null     # keeps the screenshots

Ports 20900-20902 (webmock). Every name, address and key here is made up.
"""
import json
import os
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
W = Path(tempfile.mkdtemp(prefix='zigmon-slzbmax-'))
STATES = {'slzb-max': 20900, 'slzb-max-off': 20901, 'app': 20902}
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


def call(port, path, body=None):
    req = urllib.request.Request('http://127.0.0.1:%d/api%s' % (port, path), data=None if body is None else json.dumps(body).encode(),
                                 headers={'Content-Type': 'application/json'}, method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def fetch(port, url):
    try:
        with urllib.request.urlopen('http://127.0.0.1:%d%s' % (port, url), timeout=60) as r:
            return r.status, r.headers.get('Content-Disposition') or '', r.read()
    except urllib.error.HTTPError as e:
        return e.code, '', e.read()


procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for state, port in STATES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), state],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web), BLE_LEARN_S='5')))
    for port in STATES.values():
        check(up(port), 'webmock on %d did not start' % port)
    P = STATES['slzb-max']

    print('the API the pages are drawn from')
    s = call(P, '/system')[1]
    st = s['storage']
    check([p['label'] for p in st['partitions']] == ['nvs', 'otadata', 'app0', 'app1', 'spiffs', 'coredump'], 'the SLZB partitions')
    check(sum(p['size'] for p in st['partitions']) + 0x9000 == st['flash']['size'] == 16 << 20, 'the SLZB table adds up')
    check(st['flash']['mode'] == 'DIO' and st['flash']['source'] == 'bootloader', 'the flash mode as the bootloader set it')
    check(st['data']['state'] == 'mounted' and st['data']['queue']['count'] == 37, 'the data partition in use')
    check(s['coredump']['present'] and s['coredump']['ours'] is False, 'the core dump of another firmware')
    f = call(P, '/fw')[1]
    check(f['other']['foreign'] and not f['other']['zigmon'] and f['other']['image'] == 4404016, 'SLZB OS in the other slot: %r' % f['other'])
    led = call(P, '/m/led')[1]
    check(led['schema']['rgb'] is False and [x['name'] for x in led['schema']['board_leds']] == ['LED1 (status)', 'LED2 (link)'],
          'the LED schema of the SLZB')
    check(not any(x['key'] in ('pin', 'brightness', 'color', 'test') for x in led['schema']['settings']), 'no RGB fields on the SLZB')
    check(call(STATES['app'], '/m/led')[1]['schema']['rgb'] is True, 'the generic board has its RGB LED')

    print('downloads: one-time links, names, sizes, the password')
    code, o = call(P, '/dl', {'what': 'image', 'label': 'app0'})
    check(code == 200 and o['name'] == 'ZigmonGateway-1.3.0-slzb-06mg26u-app0.bin' and o['size'] == 2310144, 'app0: %s %r' % (code, o))
    c2, disp, data = fetch(P, o['url'])
    check(c2 == 200 and len(data) == o['size'] and data[:1] == b'\xe9' and o['name'] in disp, 'app0 bytes: %s %d %s' % (c2, len(data), disp))
    check(fetch(P, o['url'])[0] == 404, 'a link works once')
    code, o = call(P, '/dl', {'what': 'image', 'label': 'app1'})
    check(code == 200 and o['name'] == 'other-firmware-app1.bin' and o['size'] == 4404016, 'app1, SLZB OS: %r' % o)
    for body in ({'what': 'flash', 'nvs': True}, {'what': 'part', 'label': 'nvs'}, {'what': 'coredump'}):
        code, o = call(P, '/dl', body)
        check(code == 403 and 'password' in o.get('error', ''), 'without the password: %r -> %s' % (body, code))
        code, o = call(P, '/dl', dict(body, password='not it'))
        check(code == 403, 'a wrong password: %r -> %s' % (body, code))
    code, o = call(P, '/dl', {'what': 'flash', 'nvs': False, 'password': PASSWORD})
    check(code == 200 and o['size'] == 16 << 20 and o['name'].endswith('-nonvs.bin') and o['name'].startswith('zigmon-gw-d4e5f6-flash-')
          and o['zero_nvs'] is True, 'the backup without NVS: %r' % o)
    code, o = call(P, '/dl', {'what': 'part', 'label': 'spiffs'})
    check(code == 200 and o['name'] == 'zigmon-gw-d4e5f6-spiffs.bin' and o['size'] == 0x340000, 'a partition without secrets: %r' % o)
    code, o = call(STATES['slzb-max-off'], '/dl', {'what': 'log'})
    check(code == 409, 'the log needs the data partition: %s' % code)
    check(call(P, '/dl', {'what': 'log'})[0] == 200, 'the persistent log')
    print('switching the data partition on: the typed confirm')
    check(call(STATES['slzb-max-off'], '/system/datafs', {'enabled': True})[0] == 400, 'no confirm: refused')
    check(call(STATES['slzb-max-off'], '/system/datafs', {'enabled': True, 'confirm': 'yes'})[0] == 400, 'another word: refused')
    check(call(STATES['slzb-max-off'], '/fw/boot-other', {})[0] == 400, 'boot the other firmware without confirm: refused')
    check(call(STATES['app'], '/fw/boot-other', {'confirm': True})[0] == 409, 'boot the other firmware when it is ours: refused')

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        shots = os.environ.get('SHOTS') or str(W / 'shots')
        cfg = {'ports': STATES, 'shots': shots, 'password': PASSWORD}
        got = subprocess.run(['node', str(HERE / 'test' / 'review562_esp32_slzbmax_ui.js')], capture_output=True, text=True,
                             timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        for line in res.get('said') or []:
            print('  ' + line)
        check(res.get('checked', 0) >= 80, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks; screenshots in %s' % (res.get('checked', 0), shots))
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
