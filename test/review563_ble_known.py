#!/usr/bin/env python3
"""ZIGMon's side of esp32/PROTOCOL.md 11.11: each gateway is told what ZIGMon already has by another route, so its
BLE scan lists can say "already in ZIGMon as ..." - and what a gateway hears of those devices comes back.

  * the push (POST /zigmon/v1/known) from a fake house: a Shelly BLU ZB sensor ZIGMon has as a Zigbee device (its
    IEEE address 0xC02CEDFFFE...: FF:FE in the middle -> the MAC-48 it advertises from), not a Zigbee device whose
    IEEE address is not made from a MAC-48, not the coordinator; Shelly Wi-Fi devices (Gen2+, their Wi-Fi MAC from
    Shelly.GetDeviceInfo or the configured one), not a Gen1 one; the other gateways and their BLE sensors and tags;
    never the gateway itself or its own entities; one entry per address; nothing secret (no password, key,
    fingerprint, address);
  * after hello, again after the gateway restarts, again when the list changes - at most once in 30 s, never
    when nothing changed; hello's known_max caps it;
  * (gateway 1.11.0, PROTOCOL.md 23.8) the gateway's event known_wanted ("Refresh now" on its Bluetooth sniffer):
    the list sent again at once though nothing changed, at most every 20 s;
  * an older firmware (404): tolerated - asked once, the gateway stays online, nothing logged as a fault;
  * GET /known: what the gateway heard: the device gets "also heard over Bluetooth by <gateway>" (its
    status, /api/device, the Devices table's line), Settings lists it; unknown addresses and bad values ignored;
  * the notice "Bluetooth still on on N Zigbee devices": off by default; on, one event, not repeated;
  * EUI-64 <-> MAC-48 both ways.

    python3 test/review563_ble_known.py < /dev/null

Ports 21760 (the API), 21761-21763 (three fake gateways). Every name, address and key is made up.
"""
import hashlib
import hmac
import json
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path
from urllib.parse import urlsplit

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-bleknown-'))
API_PORT, A_PORT, B_PORT, C_PORT = 21760, 21761, 21762, 21763
bad = []
PLUG_PASS = 'plug-pass-7Qz!'


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def port_free(port):
    for _ in range(60):
        s = socket.socket()
        try:
            s.bind(('127.0.0.1', port))
            s.close()
            return True
        except OSError:
            s.close()
            time.sleep(2)
    return False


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


for p in (API_PORT, A_PORT, B_PORT, C_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402
import mockesp_fw130                                        # noqa: E402


class KnownMixin(object):
    """POST/GET /zigmon/v1/known as the firmware has them (core_known.cpp), and known_max in hello."""

    def known_init(self, most=512):
        self.known_posts = []        # every list received
        self.known_most = most
        self.known_seen = []         # what GET /known answers

    def answer(self, h, status, obj, nonce=None, sign=True):
        if isinstance(obj, dict) and 'mac_tail' in obj and status == 200:
            obj = dict(obj, known_max=self.known_most)
        return mockesp.FakeGateway.answer(self, h, status, obj, nonce, sign)

    def handle(self, h, method):
        url = urlsplit(h.path)
        if url.path != '/zigmon/v1/known':
            return super(KnownMixin, self).handle(h, method)
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        self.requests.append((method, h.path))
        ts, nonce, sig = (h.headers.get('X-Zigmon-Ts') or ''), (h.headers.get('X-Zigmon-Nonce') or ''), (h.headers.get('X-Zigmon-Sig') or '')
        with self.lock:
            if self.key is None:
                return self.answer(h, 401, {'ok': False, 'error': 'not paired'}, sign=False)
            want = hmac.new(self.key, ('%s\n%s\n%s\n%s\n%s' % (method, h.path, ts, nonce, mockesp.sha(raw))).encode(),
                            hashlib.sha256).hexdigest()
            if not hmac.compare_digest(want, sig):
                return self.answer(h, 401, {'ok': False, 'error': 'bad signature'}, sign=False)
        if method == 'POST':
            body = json.loads(raw or b'{}')
            devs = body.get('devices')
            if not isinstance(devs, list):
                return self.answer(h, 400, {'ok': False, 'error': 'devices: a list is expected'}, nonce)
            self.known_posts.append((time.time(), raw, devs))
            kept = min(len(devs), self.known_most)
            return self.answer(h, 200, {'ok': True, 'kept': kept, 'skipped': 0, 'dropped': len(devs) - kept, 'max': self.known_most}, nonce)
        last = self.known_posts[-1][2] if self.known_posts else []
        return self.answer(h, 200, {'v': 1, 'count': len(last), 'max': self.known_most, 'at': int(time.time()), 'age': 3,
                                    'seen': self.known_seen}, nonce)


class KnownGateway(KnownMixin, mockesp.FakeGateway):
    def __init__(self, port, most=512, **kw):
        kw.setdefault('fw', '1.3.0')
        mockesp.FakeGateway.__init__(self, port, **kw)
        self.known_init(most)


class Known130(KnownMixin, mockesp_fw130.Gateway130):
    def __init__(self, port, **kw):
        mockesp_fw130.Gateway130.__init__(self, port, **kw)
        self.known_init()
        for e in self.entities:              # (11.11) blesense describes its sensor's address
            if e['id'] == 'blesense.hall_motion':
                e['mac'] = '7C:C6:B6:61:2B:0E'
        # (gateway 1.11.2) a Tuya lock's entity carries its Bluetooth address
        self.entities.append({'id': 'tuyalock.cabinet', 'module': 'tuyalock', 'type': 'lock', 'name': 'Cabinet lock',
                              'mac': 'D0:23:53:11:22:33', 'actions': ['open', 'refresh'], 'attrs': [], 'confirm': ['open']})
        self.states['tuyalock.cabinet'] = {'available': True, 'value': 'locked', 'busy': False, 'last': None, 'attrs': {}}


LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'esp_fw_dir': str(W / 'espfw')})

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_KNOWN_EVERY_S = 1                  # the loop-driven pushes come quickly here; 30 s checked below

# ---- the fake house ------------------------------------------------------------------------------------
TWIN_IEEE, TWIN_MAC = '0xc02cedfffe2126a8', 'C02CED2126A8'
for row in ({'id': TWIN_IEEE, 'name': 'Temp-Obyvak', 'source': 'zigbee', 'kind': 'EndDevice', 'model': 'SBHT-203C', 'vendor': 'Shelly'},
            {'id': '0xc02cedfffe3301b4', 'name': 'Button-Hall', 'source': 'zigbee', 'kind': 'EndDevice', 'model': 'SBBT-102C', 'vendor': 'Shelly'},
            {'id': '0x00124b0024c15e07', 'name': 'Old door sensor', 'source': 'zigbee', 'kind': 'EndDevice', 'model': 'SNZB-04'},
            {'id': '0x5c0272fffe11aa20', 'name': 'Coordinator', 'source': 'zigbee', 'kind': 'Coordinator', 'model': 'EFR32MG24'}):
    d.store.upsert_device(dict(row, exposes={}))
plug = zigmon.PlugState('Kitchen plug', {'host': '192.0.2.31', 'password': PLUG_PASS, 'model': 'S3PL-00112EU'})
plug.info = {'id': 'shellyplugsg3-3c6105a1b210', 'mac': '3C6105A1B210', 'gen': 3, 'model': 'S3PL-00112EU', 'auth_en': True}
gen1 = zigmon.PlugState('Old plug', {'host': '192.0.2.32', 'password': PLUG_PASS})
gen1.info = {'mac': '68C63A0B1C2D', 'gen': 1, 'model': 'SHPLG-S'}
pro_l1 = zigmon.PlugState('Boiler L1', {'host': '192.0.2.33', 'switch_id': 0, 'mac': 'E8:6B:EA:30:41:08', 'model': 'SPSW-202XE16EU'})
pro_l2 = zigmon.PlugState('Boiler L2', {'host': '192.0.2.33', 'switch_id': 1, 'mac': 'E8:6B:EA:30:41:08', 'model': 'SPSW-202XE16EU'})
for name in ('Kitchen plug', 'Old plug', 'Boiler L1', 'Boiler L2'):
    d.store.upsert_device({'id': 'plug:' + name, 'name': name, 'source': 'plug', 'kind': 'wifi', 'vendor': 'Shelly', 'exposes': {}})
d.plugs = {'Kitchen plug': plug, 'Old plug': gen1, 'Boiler L1': pro_l1, 'Boiler L2': pro_l2}
ht = zigmon.PlugState('Attic H&T', {'host': '192.0.2.34'})
ht.device_id = 'sensor:Attic H&T'
ht.info = {'mac': 'B0B21C0F9E44', 'gen': 2, 'model': 'SNSN-0013A'}
d.sensors = {'Attic H&T': ht}

A_ID, B_ID, C_ID = 'f412fa0a1b20', 'a1b2c3d4e5f6', 'c0ffee123456'
A = KnownGateway(A_PORT, name='Hall gateway', gw_id=A_ID).start()
B = Known130(B_PORT, name='Attic gateway', gw_id=B_ID).start()
C = mockesp.FakeGateway(C_PORT, name='Old gateway', gw_id=C_ID, fw='1.2.0').start()      # no /known: 404
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def esp(body):
    return call('/api/esp', body, S)


def gwv(gid):
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == gid), None)


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def pair(gw, gid):
    gw.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % gw.port, 'code': gw.code[0], 'fingerprint': gw.fingerprint,
                     'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (gid, code, out))
    check(until(lambda: (gwv(gid) or {}).get('online') is True, 10), '%s not online' % gid)
    esp({'action': 'detect', 'id': gid})


def last_list(gw):
    return gw.known_posts[-1][2] if gw.known_posts else []


def by_mac(lst, mac):
    return next((e for e in lst if e['mac'] == mac), None)


try:
    # ---- 0. the addresses --------------------------------------------------------------------------------
    print('EUI-64 <-> MAC-48')
    check(zigmon.esp_eui_to_mac('0xC02CEDFFFE2126A8') == TWIN_MAC, 'IEEE -> MAC')
    check(zigmon.esp_eui_to_mac('c0:2c:ed:ff:fe:21:26:a8') == TWIN_MAC, 'IEEE with colons -> MAC')
    check(zigmon.esp_mac_to_eui('C0:2C:ED:21:26:A8') == TWIN_IEEE, 'MAC -> IEEE')
    check(zigmon.esp_eui_to_mac(zigmon.esp_mac_to_eui('3c-61-05-a1-b2-10')) == '3C6105A1B210', 'there and back')
    check(zigmon.esp_eui_to_mac('0x00124b0024c15e07') is None, 'an IEEE address not made from a MAC-48 has none')
    check(zigmon.esp_eui_to_mac('0xc02cedffff2126a8') is None and zigmon.esp_eui_to_mac('nonsense') is None
          and zigmon.esp_mac_to_eui('C02CED21') is None, 'the rest refused')

    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    check(S, 'the sign-in')
    pair(B, B_ID)
    pair(A, A_ID)
    pair(C, C_ID)

    # ---- 1. the push ----------------------------------------------------------------------------------------
    print('the list each gateway gets')
    check(until(lambda: any(by_mac(lst, 'C0FFEE123456') for _t, _r, lst in A.known_posts), 15), 'A got a list with every gateway')
    la = last_list(A)
    twin = by_mac(la, TWIN_MAC)
    check(twin == {'mac': TWIN_MAC, 'name': 'Temp-Obyvak', 'via': 'zigbee', 'model': 'SBHT-203C', 'match': 'exact'},
          'the Zigbee twin as its MAC-48: %r' % twin)
    check(by_mac(la, 'C02CED3301B4') is not None, 'the Zigbee button')
    check(not by_mac(la, '00124B0024C15E07') and not any('Old door' in e['name'] for e in la), 'not an IEEE address without FF:FE')
    check(not any(e['name'] == 'Coordinator' for e in la), 'not the coordinator')
    kp = by_mac(la, '3C6105A1B210')
    check(kp and kp['via'] == 'shelly' and kp['name'] == 'Kitchen plug' and kp['model'] == 'S3PL-00112EU',
          'a Shelly Wi-Fi plug by its Wi-Fi MAC (from GetDeviceInfo): %r' % kp)
    check(not by_mac(la, '68C63A0B1C2D'), 'not a Gen1 Shelly (no Bluetooth)')
    pro = [e for e in la if e['mac'] == 'E86BEA304108']
    check(len(pro) == 1 and pro[0]['name'] == 'Boiler L1', 'a Shelly Pro with two channels: one entry, by its configured MAC: %r' % pro)
    check((by_mac(la, 'B0B21C0F9E44') or {}).get('name') == 'Attic H&T', 'a Shelly sensor polled over RPC')
    gb = by_mac(la, B_ID.upper())
    check(gb == {'mac': B_ID.upper(), 'name': 'Attic gateway', 'via': 'gateway', 'match': 'exact'}, 'the other gateway: %r' % gb)
    check(by_mac(la, 'C0FFEE123456') is not None, 'the old gateway too (it is a gateway, whatever its firmware)')
    check(not by_mac(la, A_ID.upper()), 'not the gateway itself')
    hs = by_mac(la, '7CC6B6612B0E')
    check(hs and hs['via'] == 'ble' and hs['gw'] == 'Attic gateway' and hs['name'] == 'Hall motion',
          'a BLE sensor added on another gateway: %r' % hs)
    tg = by_mac(la, '7CC6B661449A')
    check(tg and tg['via'] == 'ble' and tg['name'] == "Jan's phone", 'a tag added on another gateway: %r' % tg)
    lk = by_mac(la, 'D0235311223 3'.replace(' ', ''))
    check(lk and lk['via'] == 'ble' and lk['gw'] == 'Attic gateway', '(5.88) a lock added on another gateway: %r' % lk)
    order = [e['via'] for e in la]
    check(order == sorted(order, key=['gateway', 'zigbee', 'shelly', 'ble'].index), 'the order a full gateway keeps: %r' % order)
    check(len({e['mac'] for e in la}) == len(la), 'one entry per address')
    raw = b' '.join(r for _t, r, _l in A.known_posts + B.known_posts).decode()
    check(PLUG_PASS not in raw and 'password' not in raw and '192.0.2.' not in raw and '127.0.0.1' not in raw
          and A.fingerprint not in raw and B.fingerprint not in raw and 'key' not in json.dumps([list(e) for e in la]),
          'nothing secret in it')
    check(until(lambda: B.known_posts and by_mac(last_list(B), A_ID.upper()), 10), 'B got one too')
    lb = last_list(B)
    check(not by_mac(lb, B_ID.upper()) and not by_mac(lb, '7CC6B6612B0E') and not by_mac(lb, '7CC6B661449A'),
          'B is not told of itself or its own sensors: %r' % [e['mac'] for e in lb])
    check(by_mac(lb, TWIN_MAC) is not None, 'B gets the Zigbee twin')

    # ---- 2. an older firmware: 404, tolerated ------------------------------------------------------------------
    print('an older firmware')
    time.sleep(4)
    posts_c = [x for x in C.requests if x[1].startswith('/zigmon/v1/known')]
    check(len(posts_c) == 1 and posts_c[0][0] == 'POST', 'asked once, not again: %r' % posts_c)
    check((gwv(C_ID) or {}).get('online') is True, 'it stays online')
    check(d._esp_rt_of(C_ID).get('known_api') is False and (gwv(C_ID) or {}).get('known', {}).get('api') is False,
          'remembered as without it')
    said = [x for x in LOG if 'what ZIGMon has' in x]
    check(said and all(x.startswith('debug') for x in said), 'nothing logged as a fault: %r' % said)

    # ---- 3. when it is sent: after a restart, when it changes, at most every 30 s, never when unchanged ----------
    print('when the list is sent')
    n0 = len(A.known_posts)
    time.sleep(3)
    check(len(A.known_posts) == n0, 'nothing changed: nothing sent (%d -> %d)' % (n0, len(A.known_posts)))
    A.reboot()
    check(until(lambda: len(A.known_posts) > n0, 15), 'sent again after the gateway restarted (its list went with it)')
    d.ESP_KNOWN_EVERY_S = 30
    rt = d._esp_rt_of(A_ID)
    row = d.esp_row(A_ID)
    t0 = time.time() + 1000                   # the loop's own clock stays out of the way
    rt['known_try'] = t0
    n1 = len(A.known_posts)
    d.store.upsert_device({'id': '0x8c65a3fffe0d4e11', 'name': 'Kids-Temp', 'source': 'zigbee', 'kind': 'EndDevice',
                           'model': 'SBHT-203C', 'exposes': {}})
    check(d._esp_known_push(row, rt, now=t0 + 5) is False and len(A.known_posts) == n1, 'a change 5 s after the last: waits')
    check(d._esp_known_push(row, rt, now=t0 + 31) is True and len(A.known_posts) == n1 + 1, 'and goes 30 s later')
    check(by_mac(last_list(A), '8C65A30D4E11') is not None, 'with the new device')
    check(d._esp_known_push(row, rt, now=t0 + 70) is False and len(A.known_posts) == n1 + 1, 'unchanged: not again')
    # hello's known_max caps it
    A.known_most = 3
    rt['hello'] = dict(rt.get('hello') or {}, known_max=3)
    d.store.upsert_device({'id': '0x8c65a3fffe0d4e12', 'name': 'Kids-Button', 'source': 'zigbee', 'kind': 'EndDevice', 'exposes': {}})
    check(d._esp_known_push(row, rt, now=t0 + 110) is True and len(last_list(A)) == 3
          and [e['via'] for e in last_list(A)][:2] == ['gateway', 'gateway'], 'at most known_max, the gateways first: %r' % last_list(A))
    A.known_most = 512
    rt['hello'] = dict(rt['hello'], known_max=512)
    rt['known_try'] = 0
    check(d._esp_known_push(row, rt) is True and len(last_list(A)) > 3, 'the whole list again')

    # (gateway 1.11.0, PROTOCOL.md 23.8) "Refresh now" on the gateway's Bluetooth sniffer: its event known_wanted -
    # the list sent again at once though nothing changed, at most every 20 s
    print('the gateway asks for the list again (known_wanted)')
    n2 = len(A.known_posts)
    rt['known_try'] = time.time()             # the loop just sent it: it would wait 30 s, and nothing changed
    check(d._esp_known_push(row, rt) is False and len(A.known_posts) == n2, 'unchanged: not sent by itself')
    rt['known_asked'] = 0
    check(d.esp_known_wanted(row) is True and len(A.known_posts) == n2 + 1, 'asked: sent at once (%d -> %d)' % (n2, len(A.known_posts)))
    check(d.esp_known_wanted(row) is False and len(A.known_posts) == n2 + 1, 'asked twice at once: taken once')
    rt['known_asked'] = time.time() - 25
    n3 = len(A.known_posts)
    check(d.esp_known_wanted(row) is True and len(A.known_posts) == n3 + 1, 'asked again 25 s later: sent again')
    src = (HERE / 'zigmon.py').read_text()
    check("one.get('what') == 'known_wanted'" in src and 'self.esp_known_wanted(row)' in src, 'the long poll hands the event to it')

    # ---- 4. what it heard: "also heard over Bluetooth" -----------------------------------------------------
    print('also heard over Bluetooth')
    A.known_seen = [
        {'mac': TWIN_MAC, 'via': 'zigbee', 'ble': 'C0:2C:ED:21:26:A8', 'rssi': -71, 'best': -64, 'match': 'exact', 'at': 0, 'ago': 40, 'n': 12},
        {'mac': '3C6105A1B210', 'via': 'shelly', 'ble': '3C:61:05:A1:B2:12', 'rssi': -58, 'best': -55, 'match': 'exact', 'at': 0, 'ago': 5, 'n': 300},
        {'mac': 'E86BEA304108', 'via': 'shelly', 'ble': 'E8:6B:EA:30:41:0B', 'rssi': -80, 'best': -80, 'match': 'likely', 'at': 0, 'ago': 9, 'n': 3},
        {'mac': 'AABBCCDDEEFF', 'via': 'zigbee', 'ble': 'AA:BB:CC:DD:EE:FF', 'rssi': -50, 'ago': 1},     # not in our list
        {'mac': 'C02CED3301B4', 'via': 'zigbee', 'ble': 'C0:2C:ED:33:01:B4', 'rssi': 'loud', 'ago': 1},  # a bad value
        'nonsense']
    took = d._esp_known_seen(row, rt)
    check(took == 3, 'three taken, the rest ignored: %r' % took)
    code, dv = call('/api/device?id=' + TWIN_IEEE, session=S)
    bh = dv.get('ble_heard') or []
    check(code == 200 and len(bh) == 1 and bh[0]['gateway'] == 'Hall gateway' and bh[0]['rssi'] == -71
          and abs(bh[0]['at'] - (time.time() - 40)) < 5 and bh[0]['ble'] == 'C0:2C:ED:21:26:A8' and not bh[0]['likely'],
          'the Zigbee device: heard by the Hall gateway: %r' % bh)
    st = d.status()
    sd = next((x for x in st['devices'] if x['id'] == TWIN_IEEE), {})
    check((sd.get('ble_heard') or [{}])[0].get('gateway') == 'Hall gateway', 'in the status too (the Devices table)')
    check(not next((x for x in st['devices'] if x['id'] == '0xc02cedfffe3301b4'), {}).get('ble_heard'), 'not the one with a bad value')
    lk = (d.esp_ble_heard_of('plug:Boiler L1') or [{}])[0]
    check(lk.get('likely') is True and lk.get('rssi') == -80, 'a likely match says so: %r' % lk)
    tw = call('/api/esp', session=S)[1].get('ble_known') or {}
    names = [t['name'] for t in tw.get('twins') or []]
    check(tw.get('notice') is False and 'Temp-Obyvak' in names and 'Kitchen plug' in names, 'Settings lists them, the notice off: %r' % tw)
    gk = (gwv(A_ID) or {}).get('known') or {}
    check(gk.get('api') is True and gk.get('sent', 0) > 5 and gk.get('kept') == gk.get('sent'), 'the gateway row says what was sent: %r' % gk)
    # the same line on the page: bleHeardText as index.php has it
    src = (HERE / 'web' / 'index.php').read_text()
    fn = src[src.index('function bleHeardText('):]
    fn = fn[:fn.index('\n}\n') + 3]
    js = ('function fmt(v,d){return Number(v).toFixed(d);}\nfunction ago(t){return Math.round(Date.now()/1000-t)+" s ago";}\n' + fn
          + '\nconsole.log(bleHeardText(%s));' % json.dumps(bh + [lk]))
    out = subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=30).stdout.strip()
    check(out.startswith('also heard over Bluetooth by Hall gateway (-71 dBm, 4') and 'probably' in out,
          'the line the Devices table shows: %r' % out)
    check("bleHeardText(d.ble_heard)" in src and 'esp-bleknown-host' in src, 'the Devices table and Settings draw it')

    # ---- 5. the notice: off by default --------------------------------------------------------------------------
    print('the notice')
    check(not [e for e in events() if 'Bluetooth still on' in e], 'off by default: no event')
    code, out = esp({'action': 'ble_notice', 'on': True})
    check(code == 200 and d.esp_ble_notice_on(), 'switched on: %s %r' % (code, out))
    d._esp_known_seen(row, rt)
    ev = [e for e in events() if e.startswith('Bluetooth still on')]
    check(len(ev) == 1 and 'on 1 Zigbee device: Temp-Obyvak' in ev[0], 'one event: %r' % ev)
    d._esp_known_seen(row, rt)
    check(len([e for e in events() if e.startswith('Bluetooth still on')]) == 1, 'not repeated')
    esp({'action': 'ble_notice', 'on': False})
    check(not d.esp_ble_notice_on(), 'off again')
finally:
    for g in (A, B, C):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    try:
        api.stop()
    except Exception:                                       # noqa: BLE001
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
