#!/usr/bin/env python3
"""(gateway, PROTOCOL.md 5.3) Each lock, BLE sensor and tag says what it is, whatever it is called: the ENTITY's "uid".

The real gateway program (esp32/linux, the same firmware built for Linux) with its web API:
  * a Tuya lock: "uid": "uuid:<its uuid>"; renamed on its page (edit): the same entity id, the same uid; deleted and added
    again under another name: a new entity id (made from the name) - and still the same uid, which is what ZIGMon knows
    it by again;
  * a Yeelock: "sn:<serial number>"; a BLE sensor: "mac:<address>"; a tag: its identity (as "tag");
  * two locks: two uids.

    TMPDIR=/tmp/zp python3 test/review5953_gw_uid.py < /dev/null

Port 20547. Every name, address and key is made up.
"""
import http.cookiejar
import json
import os
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-gwuid-'))
GW = 20547
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)
    return ok


def until(fn, secs=10.0, step=0.2):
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


r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
feed = W / 'bluetoothctl'
feed.write_text('')
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_BLE_FAKE=str(feed), ZGW_GATT_FAKE=str(W / 'gatt.sock'))
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(ln.decode(errors='replace')) for ln in proc.stdout], daemon=True).start()
ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx),
                                 urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
CSRF = ['x']


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path),
                               data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]},
                               method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=20) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def ents(mod):
    code, m = web('/m/' + mod)
    return {e['id']: e for e in (m.get('entities') or [])} if code == 200 else {}


try:
    if not check(until(lambda: web('/setup', {'password': 'admin pass 12'})[0] in (200, 409), 30), 'the gateway answers'):
        raise SystemExit
    code, s = web('/login', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf', 'x')

    print('a Tuya lock')
    code, _ = web('/m/tuyalock/enabled', {'enabled': True})
    code2, r = web('/m/tuyalock/items', {'name': 'TV right', 'uuid': 'tuyafakeuuid0001', 'local_key': 'abcdefghijklmnop',
                                         'device_id': 'bf0000000000000001'})
    check(code == 200 and code2 == 200, 'on, a lock added: %s %s %r' % (code, code2, r))
    e = ents('tuyalock')
    check(e.get('tuyalock.tv_right', {}).get('uid') == 'uuid:tuyafakeuuid0001', 'its uid: %r' % e)
    code, r = web('/m/tuyalock/items/tv_right', {'name': 'Cabinet right', 'uuid': 'tuyafakeuuid0001'})
    e = ents('tuyalock')
    check(code == 200 and list(e) == ['tuyalock.tv_right'] and e['tuyalock.tv_right']['name'] == 'Cabinet right'
          and e['tuyalock.tv_right']['uid'] == 'uuid:tuyafakeuuid0001', 'renamed on its page: the same id and uid: %r' % e)
    code, _ = web('/m/tuyalock/items/tv_right/delete', {})
    code2, r = web('/m/tuyalock/items', {'name': 'Pantry door', 'uuid': 'tuyafakeuuid0001', 'local_key': 'abcdefghijklmnop',
                                         'device_id': 'bf0000000000000001'})
    e = ents('tuyalock')
    check(code == 200 and code2 == 200 and list(e) == ['tuyalock.pantry_door']
          and e['tuyalock.pantry_door']['uid'] == 'uuid:tuyafakeuuid0001',
          'deleted and added again: a new id, the same uid: %r' % e)
    web('/m/tuyalock/items', {'name': 'Desk', 'uuid': 'tuyafakeuuid0002', 'local_key': 'abcdefghijklmnop',
                              'device_id': 'bf0000000000000002'})
    e = ents('tuyalock')
    check(e.get('tuyalock.desk', {}).get('uid') == 'uuid:tuyafakeuuid0002', 'another lock, another uid')

    print('a Yeelock')
    code, _ = web('/m/yeelock/enabled', {'enabled': True})
    code2, r = web('/m/yeelock/items', {'name': 'Front drawer', 'sn': 'FAKE0001', 'key': '00112233445566778899aabbccddeeff'})
    e = until(lambda: ents('yeelock'), 10)
    check(code == 200 and code2 == 200 and (e or {}).get('yeelock.front_drawer', {}).get('uid') == 'sn:FAKE0001',
          'its uid: %s %s %r %r' % (code, code2, r, e))

    print('a BLE sensor, and its uid')
    code, _ = web('/m/blesense/enabled', {'enabled': True})
    code2, r = web('/m/blesense/items', {'name': 'Kitchen', 'mac': 'a4:c1:38:00:00:01', 'format': 'bthome'})
    e = ents('blesense')
    check(code == 200 and code2 == 200 and e.get('blesense.kitchen', {}).get('uid') == 'mac:A4:C1:38:00:00:01',
          'its uid: %s %s %r' % (code, code2, e))

    # a BTHome button press: the sensor gets a button of its own - its uid the sensor's and its place under it
    base = '0000fcd2-0000-1000-8000-00805f9b34fb'
    mac = 'A4:C1:38:00:00:01'

    def say():
        with open(feed, 'a') as f:
            for ln in ['[CHG] Device %s RSSI: 0xffffffb0 (-80)' % mac, '[CHG] Device %s ServiceData.Key: %s' % (mac, base),
                       '[CHG] Device %s ServiceData.Value:' % mac, '  40 00 01 3a 01                                   @..']:
                f.write(ln + '\n')
        return 'blesense.kitchen_button' in ents('blesense')
    e = until(lambda: say() and ents('blesense'), 30, 1.0) or {}
    b = e.get('blesense.kitchen_button') or {}
    check(b.get('uid') == 'mac:A4:C1:38:00:00:01#button', 'its button\'s uid: %r' % (b or sorted(e)))

    print('a BLE tag')
    code, _ = web('/m/blepresence/enabled', {'enabled': True})
    code2, r = web('/m/blepresence/items', {'name': 'Keys', 'kind': 'mac', 'mac': 'c8:00:00:00:00:02'})
    e = ents('blepresence')
    t = e.get('blepresence.keys') or {}
    check(code == 200 and code2 == 200 and t.get('uid') and t.get('uid') == t.get('tag'), 'its uid is its tag: %r' % t)
finally:
    proc.terminate()
    try:
        proc.wait(10)
    except subprocess.TimeoutExpired:
        proc.kill()

if bad:
    print(''.join(OUT[-40:]))
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
