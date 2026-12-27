#!/usr/bin/env python3
"""(Pi) The advertisement-only BLE modules on the Raspberry Pi: blesense, blepresence and blesniff over BlueZ
(esp32/linux/src/blescan_bluez.cpp). The real program with bluetoothctl's discovery lines faked (ZGW_BLE_FAKE): a BTHome
sensor's service data becomes its reading, the sniffer lists the devices heard, the scan follows the listeners."""
import http.cookiejar
import json
import os
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fake_gatt  # noqa: E402

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-ble-'))
GW = 20537
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0, step=0.1):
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


print('the sources')
src = (HERE / 'esp32' / 'linux' / 'src' / 'blescan_bluez.cpp').read_text()
check('transport le' in src and 'duplicate-data on' in src and 'scan bredr' not in src and "scan on" in src,
      'LE discovery only (never a classic inquiry: it starves the Zero\'s Wi-Fi)')
ino = (HERE / 'esp32' / 'ZigmonGateway' / 'ZigmonGateway.ino').read_text()
check(ino.count('#if GW_WITH_BLESCAN') == 2, 'the three modules registered with the scanner, not NimBLE')

r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True,
                   env=dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test')))
if not check(r.returncode == 0, 'build: ' + (r.stdout + r.stderr)[-1500:]):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
feed = W / 'bluetoothctl'
feed.write_text('')
# a Yeelock: its command and notify characteristics (the UUIDs the module looks for), the battery service
YEE_SVC = fake_gatt.u128('58af3dca-6fc0-4fa3-9464-74662f043a00')
YEE_CMD = fake_gatt.u128('58af3dca-6fc0-4fa3-9464-74662f043a3b')
YEE_NTF = fake_gatt.u128('58af3dca-6fc0-4fa3-9464-74662f043a3a')


def yee_answer(h, data, dev):
    if h != dev.handle_of(YEE_CMD) + 0:
        return
    if data[:1] != b'\x01':   # the time packet (0x08): no answer; the action (0x01): unlocking, unlocked
        ntf = dev.handle_of(YEE_NTF)
        time.sleep(0.1)
        dev.notify(ntf, b'\x02' + bytes(19))
        time.sleep(0.1)
        dev.notify(ntf, b'\x03' + bytes(19))


YEE = fake_gatt.FakeDevice(str(W / 'gatt.sock'), [
    (fake_gatt.u16(0x1800), [(fake_gatt.u16(0x2A00), 0x02, b'EL_FAKE1', False)]),
    (YEE_SVC, [(YEE_CMD, 0x0C, b'', False), (YEE_NTF, 0x10, b'', True)]),
    (fake_gatt.u16(0x180F), [(fake_gatt.u16(0x2A19), 0x12, bytes([88]), True)]),
], on_write=yee_answer)
# a Tuya lock: the classic service 0x1910 (write 0x2B11, notify 0x2B10); it never answers - the transport is what is
# tested here, the protocol is the portable tuyalock_proto (esp32/tests/test_tuyalock.cpp)
TUYA = fake_gatt.FakeDevice(str(W / 'gatt-tuya.sock'), [
    (fake_gatt.u16(0x1910), [(fake_gatt.u16(0x2B11), 0x0C, b'', False), (fake_gatt.u16(0x2B10), 0x10, b'', True)]),
])
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_BLE_FAKE=str(feed), ZGW_GATT_FAKE=str(W / 'gatt.sock'))
proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
OUT = []
threading.Thread(target=lambda: [OUT.append(l.decode(errors='replace')) for l in proc.stdout], daemon=True).start()
ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
op = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx), urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
CSRF = ['x']


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path), data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]}, method='GET' if body is None else 'POST')
    try:
        with op.open(q, timeout=20) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def say(*lines):
    with open(feed, 'a') as f:
        for ln in lines:
            f.write(ln + '\n')


SENSOR = 'A4:C1:38:00:00:01'   # (examples: no real address)
TAG = 'C8:00:00:00:00:02'
BASE = '0000fcd2-0000-1000-8000-00805f9b34fb'


def bthome(mac, temp_hex, hum_hex, rssi):
    # bluetoothctl as BlueZ 5.6x prints it, prompt and colours included
    return ['\x1b[0;93m[CHG]\x1b[0m Device %s RSSI: 0xffffffb0 (%d)' % (mac, rssi),
            '[bluetooth]# [CHG] Device %s ServiceData.Key: %s' % (mac, BASE),
            '[CHG] Device %s ServiceData.Value:' % mac,
            '  40 02 %s 03 %s                         @..'.replace('%s', '{}', 2).format(temp_hex, hum_hex)]


try:
    if not check(until(lambda: web('/setup', {'password': 'admin pass 12'})[0] in (200, 409), 30), 'the gateway answers'):
        raise SystemExit
    code, s = web('/login', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf', 'x')

    print('the modules')
    code, ms = web('/modules')
    ids = {m.get('id') for m in (ms.get('modules') or [])}
    check({'blesense', 'blepresence', 'blesniff'} <= ids, 'listed on the Pi: %r' % sorted(ids))
    for m in ('blesense', 'blesniff'):
        code, _ = web('/m/%s/enabled' % m, {'enabled': True})
        check(code == 200, '%s on: %s' % (m, code))
    code, _ = web('/m/blesense/settings', {'devices': [{'name': 'Kitchen', 'mac': SENSOR, 'format': 'auto'}]})
    check(code == 200, 'a sensor added: %s' % code)
    check(until(lambda: 'BLE scan on (BlueZ' in ''.join(OUT), 10), 'the scan started for the listeners')

    print('a BTHome sensor')
    time.sleep(0.5)
    say('[NEW] Device %s %s' % (SENSOR, SENSOR.replace(':', '-')), *bthome(SENSOR, 'c4 09', 'bf 13', -80))

    def reading():
        st = web('/state')[1].get('entities') or {}
        for k, v in st.items():
            if isinstance(v, dict) and isinstance(v.get('attrs'), dict) and v['attrs'].get('temperature') is not None:
                return dict(v['attrs'], available=v.get('available'))
        return None
    v = until(reading, 10)
    check(v and v.get('available') and abs(v['temperature'] - 25.0) < 0.06 and abs(v.get('humidity', 0) - 50.55) < 0.06 and v.get('rssi') == -80, 'its reading: %r' % v)
    say(*bthome(SENSOR, 'ca 09', 'bf 13', -70))
    v2 = until(lambda: (lambda r: r if r and abs(r['temperature'] - 25.06) < 0.06 and r.get('rssi') == -70 else None)(reading()), 10)
    check(v2, 'the next reading: %r' % reading())

    print('the sniffer')
    say('[NEW] Device %s Tag' % TAG, '[CHG] Device %s RSSI: -60' % TAG, '[CHG] Device %s ManufacturerData.Key: 0x004c (76)' % TAG,
        '[CHG] Device %s ManufacturerData.Value:' % TAG, '  12 19 10 00 00 00 00 00 00 00 00 00 00 00 00 00  ................',
        '  00 00 00 00 00 00 00 00 00 00 00                 ...........')

    def listed():
        code, d = web('/m/blesniff/x/devices')
        items = d.get('items') or []
        macs = {i.get('mac', '').upper() for i in items}
        return items if SENSOR in macs and TAG in macs else None
    items = until(listed, 15)
    check(items, 'both heard: %r' % web('/m/blesniff/x/devices')[1])

    print('presence')
    code, _ = web('/m/blepresence/enabled', {'enabled': True})
    code2, _ = web('/m/blepresence/settings', {'tags': [{'name': 'Keys', 'kind': 'mac', 'mac': TAG}]})
    check(code == 200 and code2 == 200, 'presence on, a tag by its address: %s %s' % (code, code2))

    def here():
        say('[CHG] Device %s RSSI: -58' % TAG)
        st = web('/state')[1].get('entities') or {}
        for k, v in st.items():
            if k.startswith('blepresence.') and isinstance(v, dict) and v.get('value') is True:
                return v
        return None
    check(until(here, 15, 0.5), 'the tag is home: %r' % web('/state')[1].get('entities'))

    print('a Yeelock over GATT')
    LOCK = 'E1:00:00:00:00:03'
    code, ms = web('/modules')
    check('yeelock' in {m.get('id') for m in (ms.get('modules') or [])}, 'yeelock listed on the Pi')
    code, _ = web('/m/yeelock/enabled', {'enabled': True})
    check(code == 200, 'yeelock on: %s' % code)
    code, r = web('/m/yeelock/items', {'name': 'Drawer', 'id': 'drawer', 'sn': 'FAKE1', 'key': '00112233445566778899aabbccddeeff'})
    check(code == 200, 'a lock added: %s %r' % (code, r))
    stop = [False]

    def advertise():   # the lock's advertisement while the gateway looks for it
        while not stop[0]:
            say('[NEW] Device %s EL_FAKE1' % LOCK, '[CHG] Device %s RSSI: -55' % LOCK)
            time.sleep(0.5)
    threading.Thread(target=advertise, daemon=True).start()
    code, r = web('/command', {'entity': 'yeelock.drawer', 'action': 'unlock'})
    check(code == 202, 'unlock taken: %s %r' % (code, r))
    job = r.get('job')

    def finished():
        for j in web('/state')[1].get('jobs') or []:
            if j.get('id') == job and j.get('status') == 'done':
                return j
        return None
    j = until(finished, 40, 0.5)
    stop[0] = True
    cmd = YEE.handle_of(YEE_CMD)
    wrote = [w for w in YEE.writes if w[0] == cmd]
    check(YEE.connects and YEE.connects[0].upper() == LOCK, 'connected to the lock it heard: %r' % YEE.connects)
    check(len(wrote) >= 2 and wrote[-2][1][:1] == b'\x08' and wrote[-1][1][:1] == b'\x01' and all(len(w[1]) == 20 for w in wrote),
          'the time and the action written: %r' % wrote)
    check(any(v == b'\x01\x00' for v in YEE.cccd.values()), 'notifications switched on: %r' % YEE.cccd)
    check(j and j.get('ok') is True and 'UNLOCK_CMP' in json.dumps(j), 'the job: %r %r' % (j, web('/state')[1].get('jobs')))
    st = web('/state')[1].get('entities', {}).get('yeelock.drawer') or {}
    check(st.get('value') == 'unlocked' and (st.get('attrs') or {}).get('battery') == 88, 'the lock: %r' % st)

    print('a Tuya lock over GATT')
    TL = 'DC:00:00:00:00:04'
    os.replace(str(W / 'gatt.sock'), str(W / 'gatt-yee.sock'))   # the next connection: the Tuya lock
    os.replace(str(W / 'gatt-tuya.sock'), str(W / 'gatt.sock'))
    code, _ = web('/m/tuyalock/enabled', {'enabled': True})
    code2, r = web('/m/tuyalock/items', {'name': 'Box', 'id': 'box', 'uuid': 'tuyaffffffffffff', 'mac': TL.lower(),
                                         'local_key': 'abcdefghijklmnop', 'device_id': 'bf0000000000000000'})
    check(code == 200 and code2 == 200, 'tuyalock on, a lock added: %s %s %r' % (code, code2, r))
    stop[0] = False

    def advertise_tuya():
        while not stop[0]:
            say('[NEW] Device %s %s' % (TL, TL.replace(':', '-')), '[CHG] Device %s RSSI: -60' % TL)
            time.sleep(0.5)
    threading.Thread(target=advertise_tuya, daemon=True).start()
    code, r = web('/command', {'entity': 'tuyalock.box', 'action': 'unlock'})
    tw = TUYA.handle_of(fake_gatt.u16(0x2B11))
    got = until(lambda: [w for w in TUYA.writes if w[0] == tw], 40, 0.5)
    stop[0] = True
    check(TUYA.connects and TUYA.connects[-1].upper() == TL, 'connected to the Tuya lock: %r' % TUYA.connects)
    check(any(v == b'\x01\x00' for v in TUYA.cccd.values()), 'its notifications on: %r' % TUYA.cccd)
    check(got and all(len(w[1]) <= 20 for w in got), 'its first frame written: %r' % got)

    print('a device answering discovery backwards does not keep the job task (1.15.0)')
    BACK = fake_gatt.FakeDevice(str(W / 'gatt-back.sock'), [
        (fake_gatt.u16(0x1910), [(fake_gatt.u16(0x2B11), 0x0C, b'', False), (fake_gatt.u16(0x2B10), 0x10, b'', True)]),
    ], backwards=True)
    os.replace(str(W / 'gatt.sock'), str(W / 'gatt-tuya2.sock'))
    os.replace(str(W / 'gatt-back.sock'), str(W / 'gatt.sock'))
    stop[0] = False
    threading.Thread(target=advertise_tuya, daemon=True).start()
    code, r = web('/command', {'entity': 'tuyalock.box', 'action': 'unlock'})
    bjob = r.get('job')
    bj = until(lambda: next((j for j in web('/state')[1].get('jobs') or [] if j.get('id') == bjob and j.get('status') == 'done'), None),
               60, 0.5)
    stop[0] = True
    check(code == 202 and bj is not None, 'the job against a backwards device ended: %s %r' % (code, bj))
    BACK.close()

    print('the Bluetooth proxy (ESPHome API)')
    PROXY = 20653
    code, _ = web('/m/bleproxy/enabled', {'enabled': True})
    code2, r = web('/m/bleproxy/settings', {'port': PROXY})
    check(code == 200 and code2 == 200, 'bleproxy on, port %d: %s %s %r' % (PROXY, code, code2, r))
    import socket

    def vint(n):
        o = b''
        while True:
            b = n & 0x7F
            n >>= 7
            o += bytes([b | (0x80 if n else 0)])
            if not n:
                return o

    def frame(t, body=b''):
        return b'\x00' + vint(len(body)) + vint(t) + body

    def rd_vint(buf, i):
        n = sh = 0
        while True:
            b = buf[i]
            i += 1
            n |= (b & 0x7F) << sh
            sh += 7
            if not b & 0x80:
                return n, i
    sk = until(lambda: socket.create_connection(('127.0.0.1', PROXY), 2), 10, 0.3)
    got = []
    if check(sk, 'the API port answers'):
        sk.settimeout(10)
        sk.sendall(frame(1, b'\x0a\x04test') + frame(3) + frame(9) + frame(66, b'\x08\x01'))
        buf = b''
        end = time.time() + 15
        sent = 0
        while time.time() < end and not any(t == 93 for t, _ in got):
            if time.time() > sent + 0.5:
                say(*bthome(SENSOR, 'c4 09', 'bf 13', -66))
                sent = time.time()
            try:
                sk.settimeout(0.5)
                chunk = sk.recv(4096)
            except socket.timeout:
                continue
            if not chunk:
                break
            buf += chunk
            while len(buf) > 3 and buf[0] == 0:
                try:
                    ln, i = rd_vint(buf, 1)
                    t, i = rd_vint(buf, i)
                except IndexError:
                    break
                if len(buf) < i + ln:
                    break
                got.append((t, buf[i:i + ln]))
                buf = buf[i + ln:]
        sk.close()
    types = [t for t, _ in got]
    check(2 in types and 4 in types and 10 in types, 'hello, connect, device info answered: %r' % types)
    raw = b''.join(b for t, b in got if t == 93)
    check(raw and bytes.fromhex('a4c138000001') and b'\xd2\xfc\x40\x02\xc4\x09' in raw,
          'the sensor\'s advertisement forwarded raw: %r' % raw[:80])

    print('the scan follows the listeners')
    for m in ('blesense', 'blesniff', 'blepresence', 'yeelock', 'tuyalock', 'bleproxy'):
        web('/m/%s/enabled' % m, {'enabled': False})
    check(until(lambda: 'BLE scan off (no listener)' in ''.join(OUT), 10), 'off with no listener')
finally:
    YEE.close()
    TUYA.close()
    proc.terminate()
    try:
        proc.wait(5)
    except subprocess.TimeoutExpired:
        proc.kill()
if bad:
    print(''.join(OUT)[-3000:])
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review593_pizero_ble: all good')
