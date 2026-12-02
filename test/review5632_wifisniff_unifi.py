#!/usr/bin/env python3
"""ZIGMon's side of esp32/PROTOCOL.md 18.5: "Tell the gateways' Wi-Fi sniffers my UniFi network" - ZIGMon builds a compact
description of the user's own Wi-Fi from the UniFi controller (the WLANs: SSID, security, PMF, bands; every access
point: its name, its MAC, the per-radio BSSIDs when the controller lists them, its channels) and sends it to each
paired gateway with the wifisniff module, so the sniffer's security monitor knows the user's own access points.

  * the description: from the controller's detail WITH per-radio BSSIDs (the signed-in API's vap_table) and WITHOUT
    (the official API: the AP's MAC only - the gateway matches its family); the WLANs that are off left out, one entry
    per SSID, no SSID over 32 bytes, hidden and PMF required carried; the bounds (32 SSIDs, 64 APs, 256 BSSIDs and
    families together); nothing of the controller's secrets, its address or a client's address in it;
  * the controller's own parsing: vap_table's BSSIDs kept per access point, a WLAN's pmf_mode "required" kept;
  * opt-in: off by default - nothing is sent while it is off (not even after hello); an administrator's switch (an
    operator gets 403); on: sent to a gateway whose firmware says "wifi_own" in hello and that has the wifisniff
    module - never to an older one (no hello flag) or one without the module; again when it changes, after a restart,
    every 10 minutes, at most every 30 s; switched off: the gateway that had it gets an empty one (it forgets), once;
  * a firmware that answers 404 anyway: remembered, not asked again until it restarts; the gateway stays online;
  * the logs: counts only, never an address or an SSID;
  * Settings: the switch and the status line (counts, gateways reached) in the ESP32 gateways card (index.php).

    python3 test/review5632_wifisniff_unifi.py < /dev/null

Ports 21790 (the API), 21791-21793 (three fake gateways). Every name, address and key is made up (02:00:5E:.. and
00:00:5E:00:53:.. documentation-style addresses, "Fake-..." SSIDs).
"""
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
W = Path(tempfile.mkdtemp(prefix='zigmon-wifiown-'))
API_PORT, A_PORT, B_PORT, C_PORT = 21790, 21791, 21792, 21793
bad = []
UNIFI_PASS = 'unifi-pass-Xq7!'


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
import mockesp_wifisniff                                    # noqa: E402

# ---- the controller's answers (made up) ---------------------------------------------------------------------------------
LEGACY_DEVICES = {'data': [
    {'type': 'uap', 'mac': '02:00:5e:10:20:30', 'name': 'Hall AP', 'model': 'U6LR', 'ip': '192.0.2.21', 'state': 1,
     'radio_table': [{'name': 'wifi0', 'radio': 'ng', 'ht': 20}, {'name': 'wifi1', 'radio': 'na', 'ht': 80}],
     'radio_table_stats': [{'name': 'wifi0', 'radio': 'ng', 'channel': 6}, {'name': 'wifi1', 'radio': 'na', 'channel': 36}],
     'vap_table': [{'bssid': '06:00:5e:10:20:30', 'essid': 'Fake-Home', 'channel': 6, 'radio': 'ng'},
                   {'bssid': '06:00:5e:10:20:31', 'essid': 'Fake-Home', 'channel': 36, 'radio': 'na'},
                   {'bssid': '0a:00:5e:10:20:30', 'essid': 'Fake-IoT', 'channel': 6, 'radio': 'ng'},
                   {'bssid': 'nonsense', 'essid': 'Fake-Home'}]},
    {'type': 'uap', 'mac': '02:00:5e:10:55:60', 'name': 'Attic AP', 'model': 'U7PRO', 'ip': '192.0.2.22', 'state': 1,
     'radio_table_stats': [{'name': 'wifi0', 'radio': 'ng', 'channel': 11}]},
    {'type': 'usw', 'mac': '02:00:5e:99:99:99', 'name': 'Switch'}]}
LEGACY_WLANS = {'data': [
    {'name': 'Fake-Home', 'enabled': True, 'security': 'wpapsk', 'wpa3_support': True, 'pmf_mode': 'optional',
     'wlan_band': 'both', 'x_passphrase': 'secret-passphrase-1'},
    {'name': 'Fake-IoT', 'enabled': True, 'security': 'wpapsk', 'pmf_mode': 'required', 'wlan_bands': ['2g'],
     'wlan_band_2g': True, 'hide_ssid': True, 'x_passphrase': 'secret-passphrase-2'},
    {'name': 'Fake-Old', 'enabled': False, 'security': 'open'}]}


def legacy_get(cfg, path):
    if path.endswith('/stat/device'):
        return 200, LEGACY_DEVICES
    if path.endswith('/list/wlanconf'):
        return 200, LEGACY_WLANS
    return 200, {'data': []}


LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never',
    'esp_fw_dir': str(W / 'espfw')})


class OwnMixin(object):
    """POST/GET /zigmon/v1/wifi-own as the firmware has them (mod_wifisniff.cpp), and "wifi_own" in hello."""

    def own_init(self, flag=True, refuse=False):
        self.own_posts = []
        self.own_flag = flag          # hello says "wifi_own": 1
        self.own_refuse = refuse      # answers 404 anyway

    def answer(self, h, status, obj, nonce=None, sign=True):
        if isinstance(obj, dict) and 'mac_tail' in obj and status == 200 and self.own_flag:
            obj = dict(obj, wifi_own=1)
        return mockesp_wifisniff.SniffGateway.answer(self, h, status, obj, nonce, sign)

    def handle(self, h, method):
        if urlsplit(h.path).path != '/zigmon/v1/wifi-own':
            return mockesp_wifisniff.SniffGateway.handle(self, h, method)
        n = int(h.headers.get('Content-Length') or 0)
        raw = h.rfile.read(n) if n else b''
        self.requests.append((method, h.path))
        nonce = self._check(h, method, raw)
        if nonce is None:
            return None
        if self.own_refuse:
            return self.answer(h, 404, {'ok': False, 'error': 'not found'}, nonce)
        body = json.loads(raw or b'{}')
        if method == 'POST':
            if not isinstance(body.get('ssids'), list) and not isinstance(body.get('aps'), list):
                return self.answer(h, 400, {'ok': False, 'error': 'ssids, aps: lists are expected'}, nonce)
            self.own_posts.append((time.time(), raw, body))
            nb = sum(1 + len(a.get('bssids') or []) for a in body.get('aps') or [])
            return self.answer(h, 200, {'ok': True, 'ssids': len(body.get('ssids') or []), 'aps': len(body.get('aps') or []),
                                        'bssids': nb, 'dropped': 0, 'cleared': 1, 'max_bssids': 256}, nonce)
        return self.answer(h, 200, {'v': 1, 'have': bool(self.own_posts)}, nonce)


class OwnGateway(OwnMixin, mockesp_wifisniff.SniffGateway):
    def __init__(self, port, flag=True, refuse=False, **kw):
        kw.setdefault('fw', '1.3.2')
        mockesp_wifisniff.SniffGateway.__init__(self, port, **kw)
        self.own_init(flag, refuse)


d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_WIFIOWN_EVERY_S = 1                # the loop-driven pushes come quickly here; 30 s checked below

A_ID, B_ID, C_ID = 'f412fa0a1b31', 'a1b2c3d4e5a7', 'c0ffee1234b8'
A = OwnGateway(A_PORT, name='Hall gateway', gw_id=A_ID).start()                     # takes it
B = OwnGateway(B_PORT, name='Old gateway', gw_id=B_ID, flag=False, fw='1.3.0').start()   # an older firmware: no hello flag
C = OwnGateway(C_PORT, name='Odd gateway', gw_id=C_ID, refuse=True).start()          # says so, then 404 anyway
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


def esp(body, session=None):
    return call('/api/esp', dict(body, session=session or S), session or S)


def gwv(gid):
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == gid), None)


def pair(gw, gid):
    gw.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % gw.port, 'code': gw.code[0], 'fingerprint': gw.fingerprint,
                     'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (gid, code, out))
    check(until(lambda: (gwv(gid) or {}).get('online') is True, 10), '%s not online' % gid)
    esp({'action': 'detect', 'id': gid})


def own_reqs(gw):
    return [x for x in gw.requests if x[1].startswith('/zigmon/v1/wifi-own')]


try:
    # ---- 1. the description ---------------------------------------------------------------------------------------------
    print('the description from the controller')
    orig_signed = zigmon._unifi_signed_get
    zigmon._unifi_signed_get = legacy_get
    try:
        det = zigmon._unifi_detail_legacy({'site': 'default', 'host': '192.0.2.1', 'password': UNIFI_PASS}, 'https://192.0.2.1:443', None)
    finally:
        zigmon._unifi_signed_get = orig_signed
    hall = next(a for a in det['aps'] if a['name'] == 'Hall AP')
    check([b['bssid'] for b in hall['bssids']] == ['06:00:5E:10:20:30', '06:00:5E:10:20:31', '0A:00:5E:10:20:30'],
          'the signed-in API: vap_table\'s BSSIDs kept per access point, a bad one left out: %r' % hall['bssids'])
    iot = next(s for s in det['ssids'] if s['name'] == 'Fake-IoT')
    home = next(s for s in det['ssids'] if s['name'] == 'Fake-Home')
    check(iot['pmf'] == 'required' and home['pmf'] == '' and home['security'] == 'WPA2/WPA3', 'PMF required and the security kept: %r %r' % (iot, home))
    det['checked'] = 1795867000
    body = zigmon.esp_wifi_own_payload(det)
    check(body['v'] == 1 and body['source'] == 'unifi' and body['at'] == 1795867000, 'the envelope: %r' % {k: body[k] for k in ('v', 'source', 'at')})
    check([s['ssid'] for s in body['ssids']] == ['Fake-Home', 'Fake-IoT'], 'the WLANs that are on: %r' % body['ssids'])
    check(body['ssids'][0] == {'ssid': 'Fake-Home', 'sec': 'WPA2/WPA3', 'bands': '2.4/5'}, 'WPA2/WPA3 on both bands: %r' % body['ssids'][0])
    check(body['ssids'][1] == {'ssid': 'Fake-IoT', 'sec': 'WPA2', 'pmf': 'required', 'bands': '2.4', 'hidden': True},
          'hidden, PMF required: %r' % body['ssids'][1])
    ha = next(a for a in body['aps'] if a['name'] == 'Hall AP')
    check(ha == {'name': 'Hall AP', 'mac': '02:00:5E:10:20:30', 'bssids': ['06:00:5E:10:20:30', '06:00:5E:10:20:31', '0A:00:5E:10:20:30'],
                 'channels': [6, 36]}, 'an access point with its BSSIDs and channels: %r' % ha)
    at_ = next(a for a in body['aps'] if a['name'] == 'Attic AP')
    check(at_ == {'name': 'Attic AP', 'mac': '02:00:5E:10:55:60', 'channels': [11]}, 'without a vap_table: its MAC (the family) only: %r' % at_)
    check(not any(a['name'] == 'Switch' for a in body['aps']), 'not the switch')
    raw = json.dumps(body)
    check('secret-passphrase' not in raw and UNIFI_PASS not in raw and '192.0.2.' not in raw and 'x_passphrase' not in raw,
          'nothing secret, no address of the controller or an access point')
    # the official API (no BSSIDs, no PMF): the AP's MAC only
    official = {'aps': [{'mac': '02:00:5e:20:30:40', 'name': 'Office AP', 'radios': [{'band': '2.4', 'channel': 1}, {'band': '5', 'channel': 'x'}]},
                        {'mac': '', 'name': 'No MAC'}, {'mac': '03:00:5e:20:30:41', 'name': 'Group address'}],
                'ssids': [{'name': 'Fake-Home', 'enabled': True, 'security': 'WPA2/WPA3', 'band': '2.4/5'},
                          {'name': 'Fake-Home', 'enabled': True, 'security': 'Open'},
                          {'name': 'F' * 33, 'enabled': True}, {'name': 'Fake-Derived', 'enabled': True, 'derived': True}],
                'checked': 1795867100}
    ob = zigmon.esp_wifi_own_payload(official)
    check(ob['aps'] == [{'name': 'Office AP', 'mac': '02:00:5E:20:30:40', 'channels': [1]}], 'the official API: the MAC only: %r' % ob['aps'])
    check([s['ssid'] for s in ob['ssids']] == ['Fake-Home', 'Fake-Derived'] and ob['ssids'][0]['sec'] == 'WPA2/WPA3',
          'one entry per SSID (the first), none over 32 bytes: %r' % ob['ssids'])
    check(zigmon.esp_wifi_own_payload({}) is None and zigmon.esp_wifi_own_payload(None) is None
          and zigmon.esp_wifi_own_payload({'aps': [], 'ssids': [{'name': 'x', 'enabled': False}]}) is None, 'nothing to say: None')
    # the bounds
    many = {'aps': [{'mac': '02:00:5e:01:%02x:00' % i, 'name': 'AP %d' % i,
                     'bssids': [{'bssid': '06:00:5e:01:%02x:%02x' % (i, 0x80 + k)} for k in range(6)]} for i in range(80)],
            'ssids': [{'name': 'Fake-Net-%d' % i, 'enabled': True, 'security': 'WPA2'} for i in range(40)], 'checked': 1}
    mb = zigmon.esp_wifi_own_payload(many)
    total = sum(1 + len(a.get('bssids') or []) for a in mb['aps'])
    check(len(mb['ssids']) == 32 and len(mb['aps']) == 64 and total == 256, 'bounded as the gateway: %d SSIDs, %d APs, %d BSSIDs'
          % (len(mb['ssids']), len(mb['aps']), total))
    check(len(json.dumps(mb)) < 16384, 'within the gateway\'s 16 KB body: %d' % len(json.dumps(mb)))

    # ---- 2. opt-in: off by default, an administrator's --------------------------------------------------------------------
    print('off by default, an administrator\'s switch')
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('helper', 'operator', 'helper pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    OP = call('/api/auth/login', {'name': 'helper', 'password': 'helper pass 12'})[1].get('token') or ''
    check(S and OP, 'the sign-ins')
    d.wifi['detail'] = det                     # the controller's detail, as wifi_detail_poll keeps it
    check(d.esp_wifiown_on() is False, 'off by default')
    for gw, gid in ((A, A_ID), (B, B_ID), (C, C_ID)):
        pair(gw, gid)
    for gw in (A, B, C):
        gw.ws_on = True
        gw._mod_sync()
    for gid in (A_ID, B_ID, C_ID):
        esp({'action': 'detect', 'id': gid})
    time.sleep(4)                              # several hellos and rounds
    check(not own_reqs(A) and not own_reqs(B) and not own_reqs(C), 'off: nothing sent to any gateway, after hello or not')
    view = call('/api/esp', session=S)[1].get('wifi_own') or {}
    check(view.get('on') is False and view.get('ssids') == 2 and view.get('aps') == 2, 'Settings: off, what there is to send: %r' % view)
    code, out = esp({'action': 'wifi_own', 'on': True}, OP)
    check(code == 403 and d.esp_wifiown_on() is False, 'an operator may not switch it on: %s %r' % (code, out))
    code, out = call('/api/esp', session=OP)
    check(code == 403, 'nor see it: %s' % code)
    code, out = esp({'action': 'wifi_own', 'on': True})
    check(code == 200 and d.esp_wifiown_on() is True, 'the administrator switches it on: %s %r' % (code, out))

    # ---- 3. sent to the gateways that take it ------------------------------------------------------------------------------
    print('sent to the gateways that take it')
    check(until(lambda: A.own_posts, 15), 'A got the description')
    got = A.own_posts[-1][2]
    check(got['ssids'] == body['ssids'] and got['aps'] == body['aps'], 'what A got is the description: %r' % got)
    check(not own_reqs(B), 'never to an older firmware (no "wifi_own" in its hello)')
    check(until(lambda: d._esp_rt_of(C_ID).get('wifiown_api') is False, 10) and len(own_reqs(C)) == 1,
          'a 404 anyway: remembered, asked once: %r' % own_reqs(C))
    check((gwv(C_ID) or {}).get('online') is True, 'it stays online')
    # the gateway got it a moment before ZIGMon has its answer written down: wait for that, not a race with it
    until(lambda: ((gwv(A_ID) or {}).get('wifi_own') or {}).get('api') is True, 10)
    gw_a = (gwv(A_ID) or {}).get('wifi_own') or {}
    check(gw_a.get('fits') is True and gw_a.get('api') is True and gw_a.get('at') and (gw_a.get('kept') or {}).get('aps') == 2,
          'the gateway row says so: %r' % gw_a)
    view = call('/api/esp', session=S)[1].get('wifi_own') or {}
    check(view.get('on') is True and view.get('reached') == 1 and view.get('gateways') == 2 and view.get('pushed_at'),
          'Settings: reached 1 of the 2 that say they take it: %r' % view)
    said = [x for x in LOG if 'Wi-Fi sniffer' in x or 'wifi-own' in x]
    joined = ' '.join(LOG)
    check(said and all(x.startswith('debug') for x in said), 'logged at debug only: %r' % said[:4])
    check('06:00:5E' not in joined.upper() and '02:00:5E:10' not in joined.upper() and 'Fake-Home' not in joined and 'Fake-IoT' not in joined,
          'never an address or an SSID in the log')
    # a gateway without the wifisniff module: not sent
    rt_a, row_a = d._esp_rt_of(A_ID), d.esp_row(A_ID)
    nomod = dict(row_a, described={'modules': [{'id': 'led'}]})
    check(d._esp_wifiown_fits(nomod, rt_a) is False and d._esp_wifiown_fits(row_a, rt_a) is True, 'only with the wifisniff module')

    # ---- 4. when: unchanged not again, a change at once (30 s apart), a restart, every 10 minutes ------------------------
    print('when it is sent')
    n0 = len(A.own_posts)
    time.sleep(3)
    check(len(A.own_posts) == n0, 'unchanged: not sent again (%d -> %d)' % (n0, len(A.own_posts)))
    d.ESP_WIFIOWN_EVERY_S = 30
    t0 = time.time() + 1000
    rt_a['wifiown_try'] = t0
    det2 = json.loads(json.dumps(det))
    det2['aps'][0]['bssids'].append({'bssid': '0e:00:5e:10:20:32', 'ssid': 'Fake-Home', 'channel': 6})
    det2['checked'] = 1795867600
    d.wifi['detail'] = det2
    n1 = len(A.own_posts)
    check(d._esp_wifiown_push(row_a, rt_a, now=t0 + 5) is False and len(A.own_posts) == n1, 'a change 5 s after the last: waits')
    check(d._esp_wifiown_push(row_a, rt_a, now=t0 + 31) is True and len(A.own_posts) == n1 + 1, 'and goes 30 s later')
    check('0E:00:5E:10:20:32' in next(a for a in A.own_posts[-1][2]['aps'] if a['name'] == 'Hall AP')['bssids'], 'with the new BSSID')
    d.wifi['detail'] = dict(det2, checked=1795867900)          # only the time changed
    check(d._esp_wifiown_push(row_a, rt_a, now=t0 + 70) is False, 'only the controller\'s read time changed: not again')
    check(d._esp_wifiown_push(row_a, rt_a, now=t0 + 31 + 600) is True, 'again after 10 minutes (the gateway\'s "updated" stays fresh)')
    d.ESP_WIFIOWN_EVERY_S = 1
    rt_a['wifiown_try'] = 0
    n2 = len(A.own_posts)
    A.reboot()
    check(until(lambda: len(A.own_posts) > n2, 15), 'sent again after the gateway restarted (it keeps it in RAM only)')
    check(until(lambda: d._esp_rt_of(C_ID).get('wifiown_api') is False, 5), 'C still remembered as without it')

    # ---- 5. off again: the gateway that had it gets an empty one, once; nothing more --------------------------------------
    print('switched off')
    code, out = esp({'action': 'wifi_own', 'on': False})
    check(code == 200 and d.esp_wifiown_on() is False, 'off: %s %r' % (code, out))
    check(until(lambda: A.own_posts and A.own_posts[-1][2].get('ssids') == [] and A.own_posts[-1][2].get('aps') == [], 10),
          'A got an empty one (it forgets)')
    n3 = len(A.own_posts)
    time.sleep(3)
    check(len(A.own_posts) == n3, 'once: nothing more while off (%d -> %d)' % (n3, len(A.own_posts)))
    check(not own_reqs(B), 'B never got anything')
    view = call('/api/esp', session=S)[1].get('wifi_own') or {}
    check(view.get('on') is False and view.get('reached') == 0, 'Settings: off, none reached now: %r' % view)
    d.store.flush(10)
    with d.store.lock:
        evs = [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]
    check(any('your UniFi network: on (owner)' in e for e in evs) and any('your UniFi network: off (owner)' in e for e in evs),
          'the switch is an event, with who: %r' % [e for e in evs if 'UniFi' in e])

    # ---- 6. the page: the switch and the line ------------------------------------------------------------------------------
    print('Settings')
    src = (HERE / 'web' / 'index.php').read_text()
    check('esp-wifiown-host' in src and "action: 'wifi_own'" in src and 'drawEspWifiOwn();' in src, 'the ESP32 gateways card draws it')
    fn = src[src.index('function espWifiOwnLine('):]
    fn = fn[:fn.index('\n}\n') + 3]
    js = ('function ago(t){return Math.round(Date.now()/1000-t)+" s ago";}\n' + fn + '\nconsole.log(JSON.stringify(['
          'espWifiOwnLine(%s), espWifiOwnLine(%s), espWifiOwnLine(%s), espWifiOwnLine(%s)]));'
          % (json.dumps({'on': True, 'unifi': True, 'ssids': 2, 'aps': 2, 'bssids': 5, 'read_at': int(time.time()) - 30,
                         'gateways': 2, 'reached': 1, 'pushed_at': int(time.time()) - 5}),
             json.dumps({'on': False, 'unifi': True}), json.dumps({'on': True, 'unifi': False}),
             json.dumps({'on': True, 'unifi': True, 'ssids': 1, 'aps': 1, 'bssids': 1, 'gateways': 0, 'reached': 0})))
    out = json.loads(subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=30).stdout.strip() or '[]')
    check(len(out) == 4 and out[0].startswith('2 SSIDs, 2 access points (5 BSSIDs and families), read from the controller ')
          and 'reached 1 of 2 gateways, last sent ' in out[0], 'the line: %r' % out[:1])
    check(len(out) == 4 and out[1].startswith('Off') and 'not set up' in out[2] and 'no gateway with the Wi-Fi sniffer takes it yet' in out[3],
          'the other lines: %r' % out[1:])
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
