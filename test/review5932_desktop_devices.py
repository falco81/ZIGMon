#!/usr/bin/env python3
"""(5.93.1) The desktop app's hardware tools, each behind a switch of its own on the key (Settings - Messages - Desktop app,
the row "Devices"): the Raspberry Pi SD card writer (sd), flashing an ESP over USB (flash), setting a gateway up over USB and
pairing it (usb).

  * a key's "hardware" block: every switch off for an existing key and a new one, granted by an administrator only, never by
    a preset (the dialog's body carries none); hello and the keys page say it; a wrong block is refused; the event names it;
    the mark of the key's permissions changes with it;
  * the roads, each refused (403, in words naming the switch) without its switch, answered with it:
    GET pi-image (sd - it had none before), devices/builds and devices/factory (flash or usb), devices/slzb (flash),
    devices/known and POST devices/pair (usb); pair compares the certificate ZIGMon sees at the address with the one the
    gateway showed over USB before anything is paired;
  * the relay: api=notifier&do=pi-image / devices-* (devices-pair by POST only), only a chip, a board, a family in the address;
  * the page: the key's card has the Devices row with its three switches, the dialog's sentence names them, no preset sets them.

    python3 test/review5932_desktop_devices.py < /dev/null

Port 20352. Every name and key here is made up.
"""
import json
import shutil
import socket
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-hwgrants-'))
API_PORT = 20352
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


for _ in range(60):
    s_ = socket.socket()
    try:
        s_.bind(('127.0.0.1', API_PORT))
        s_.close()
        break
    except OSError:
        s_.close()
        time.sleep(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402

zigmon.log = lambda msg, level='info', *a, **k: None
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 1, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'notifier_dir': str(W / 'noapp'),
    'heating_enforce': 'never'})
d = zigmon.Daemon()
d.notify = lambda message, *a, **k: None
ASKED = []
FP = 'ab' * 32
OTHER = 'cd' * 32
d.notifier_pi_image = lambda: (ASKED.append('pi'), {'ok': True, 'version': '1.15.0'})[1]
d.esp_fw_flash_builds = lambda by='': (ASKED.append(('builds', by)), {'ok': True, 'version': '1.15.0', 'signed_by': 'k1',
                                                                      'builds': [{'chip': 'esp32s3', 'board': 'generic'}]})[1]
d.esp_fw_factory = lambda chip, board, by='': (ASKED.append(('factory', chip, board)),
                                               {'ok': True, 'chip': chip, 'board': board, 'data': 'AA=='})[1]
d.esp_fw_slzb_factory = lambda family, by='': (ASKED.append(('slzb', family)), {'ok': True, 'family': family})[1]
SEEN = {'fp': FP}
d.esp_probe = lambda address: {'ok': True, 'address': str(address), 'fingerprint': SEEN['fp']}
PAIRED = []
d.esp_pair = lambda address, code, fingerprint, confirmed, by='', name='': (
    PAIRED.append((address, code, fingerprint, confirmed, by, name)), {'ok': True, 'id': 'a1b2c3d4e5f6', 'name': name})[1]
d.esp_rows = lambda: [{'id': 'a1b2c3d4e5f6', 'name': 'Hall', 'fingerprint': FP, 'fw': '1.15.0', 'chip': 'esp32s3',
                       'board': 'generic', 'address': '192.0.2.40', 'key': 'secret-device-key'}]
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def call(path, body=None, session=None, key=None, method=None):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    if key is not None:
        headers['X-Zigmon-Notifier'] = key
    if body is not None and session:
        body = dict(body, session=session)
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method=method or ('GET' if body is None else 'POST'))
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


ROADS = [('/api/notifier/pi-image', None, ('sd',)),
         ('/api/notifier/devices/builds', None, ('flash', 'usb')),
         ('/api/notifier/devices/factory?chip=esp32s3&board=generic', None, ('flash', 'usb')),
         ('/api/notifier/devices/slzb?family=u', None, ('flash',)),
         ('/api/notifier/devices/known', None, ('usb',)),
         ('/api/notifier/devices/pair', {'address': '192.0.2.40', 'code': '123456', 'fingerprint': FP, 'name': 'Hall GW'}, ('usb',))]
WORDS = {'sd': 'Raspberry Pi SD card', 'flash': 'Flash an ESP', 'usb': 'Set up over USB'}

try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    check(S and SO, 'could not sign in')
    d.store.set_meta('notifier_enabled', '1')
    d._ntf_on = None

    print('keys: the hardware switches, every one off until granted')
    code, out = call('/api/notifier/keys', {'action': 'create', 'name': 'WORKSHOP-PC', 'sms': {'read': True},
                                            'audio': {'play': True}}, session=S)
    check(code == 200 and out.get('key', '').startswith('zmn_'), 'create: %s %r' % (code, out))
    KEY, KID = out['key'], out['id']
    stored = {k['id']: k for k in d.notifier_keys()}
    check('hardware' not in stored[KID], 'a new key got a hardware block: %r' % stored[KID])
    code, out = call('/api/notifier/hello', key=KEY)
    check(code == 200 and out.get('hardware') == {'sd': False, 'flash': False, 'usb': False}, 'hello.hardware: %r' % out.get('hardware'))
    mark0 = out.get('perms')
    code, out = call('/api/notifier/keys', session=S)
    row = next((k for k in out.get('keys') or [] if k['id'] == KID), {})
    check('hardware' not in row, 'the keys page shows switches never granted: %r' % row)

    print('the roads without their switch: 403, naming it')
    for path, body, need in ROADS:
        code, out = call(path, body, key=KEY)
        err = out.get('error', '')
        check(code == 403 and 'may not' in err and 'Settings - Messages - Desktop app' in err
              and all(WORDS[n] in err for n in need), '%s without %s: %s %r' % (path, need, code, out))
    check(ASKED == [] and PAIRED == [], 'something was fetched or paired without a switch: %r %r' % (ASKED, PAIRED))

    print('granting: an administrator only, a wrong block refused')
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'hardware': {'sd': True}}, session=SO)
    check(code == 403, 'an operator granted hardware: %s %r' % (code, out))
    for wrong in ({'sd': 'yes'}, {'erase': True}, ['sd'], 'sd'):
        code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'hardware': wrong}, session=S)
        check(code == 400, 'a wrong hardware block %r: %s %r' % (wrong, code, out))
    code, out = call('/api/notifier/keys', {'action': 'update', 'id': KID, 'hardware': {'sd': True}}, session=S)
    check(code == 200, 'grant sd: %s %r' % (code, out))
    check(any("changed the desktop notifier key 'WORKSHOP-PC'" in e and 'devices: Raspberry Pi SD card' in e for e in events()),
          'the grant is not in the events')
    code, out = call('/api/notifier/hello', key=KEY)
    check(out.get('hardware') == {'sd': True, 'flash': False, 'usb': False} and out.get('perms') != mark0,
          'hello after the grant (and a new mark): %r %r' % (out.get('hardware'), out.get('perms') != mark0))
    code, out = call('/api/notifier/pi-image', key=KEY)
    check(code == 200 and out.get('ok') and ASKED == ['pi'], 'the SD image with sd: %s %r %r' % (code, out, ASKED))
    code, out = call('/api/notifier/devices/builds', key=KEY)
    check(code == 403, 'builds with sd only: %s' % code)

    print('flash: builds, a factory image, SLZB-OS; not the known gateways nor pairing')
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'hardware': {'sd': False, 'flash': True}}, session=S)
    del ASKED[:]
    check(call('/api/notifier/pi-image', key=KEY)[0] == 403, 'sd taken away: the SD image still given')
    code, out = call('/api/notifier/devices/builds', key=KEY)
    check(code == 200 and out.get('builds') and ASKED[0][0] == 'builds' and 'WORKSHOP-PC' in ASKED[0][1],
          'builds with flash: %s %r %r' % (code, out, ASKED))
    d._esp_gh_raw_last = (b'{"version": "1.15.0"}', b'\x01' * 64)
    code, out = call('/api/notifier/devices/builds', key=KEY)
    import base64 as b64m
    check(b64m.b64decode(out.get('manifest', '')) == b'{"version": "1.15.0"}' and len(b64m.b64decode(out.get('signature', ''))) == 64,
          'builds carry firmware.json and its signature as signed: %r' % {k: out.get(k) for k in ('manifest', 'signature')})
    code, out = call('/api/notifier/devices/factory?chip=esp32s3&board=generic', key=KEY)
    check(code == 200 and ('factory', 'esp32s3', 'generic') in ASKED, 'factory with flash: %s %r' % (code, out))
    code, out = call('/api/notifier/devices/slzb?family=u', key=KEY)
    check(code == 200 and ('slzb', 'u') in ASKED, 'SLZB-OS with flash: %s %r' % (code, out))
    for path, body, _n in ROADS[4:]:
        check(call(path, body, key=KEY)[0] == 403, '%s with flash only' % path)

    print('usb: builds and a factory image (an update over USB), the known gateways, pairing - not SLZB-OS')
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'hardware': {'usb': True}}, session=S)
    check(call('/api/notifier/devices/slzb?family=u', key=KEY)[0] == 403, 'SLZB-OS with usb only')
    check(call('/api/notifier/devices/factory?chip=esp32s3&board=generic', key=KEY)[0] == 200, 'factory with usb')
    code, out = call('/api/notifier/devices/known', key=KEY)
    gw = (out.get('gateways') or [{}])[0]
    check(code == 200 and gw.get('id') == 'a1b2c3d4e5f6' and gw.get('fingerprint') == FP and 'address' not in gw
          and 'key' not in gw and 'secret-device-key' not in json.dumps(out), 'known gateways: %s %r' % (code, out))
    check(call('/api/notifier/devices/pair', key=KEY)[0] == 405, 'pair by GET')
    code, out = call('/api/notifier/devices/pair', {'address': '192.0.2.40', 'code': '123456', 'fingerprint': 'AB:' * 31 + 'AB',
                                                    'name': 'Hall GW'}, key=KEY)
    check(code == 200 and PAIRED and PAIRED[0][2] == FP and PAIRED[0][3] is True and 'WORKSHOP-PC' in PAIRED[0][4]
          and PAIRED[0][5] == 'Hall GW', 'pair: %s %r %r' % (code, out, PAIRED))
    SEEN['fp'] = OTHER
    del PAIRED[:]
    code, out = call('/api/notifier/devices/pair', {'address': '192.0.2.40', 'code': '123456', 'fingerprint': FP}, key=KEY)
    check(code == 400 and 'another certificate' in out.get('error', '') and not PAIRED,
          'another certificate at the address: %s %r %r' % (code, out, PAIRED))
    code, out = call('/api/notifier/devices/pair', {'address': '192.0.2.40', 'code': '123456', 'fingerprint': 'abc'}, key=KEY)
    check(code == 400 and not PAIRED, 'a short fingerprint: %s %r' % (code, out))

    print('a preset of the dialog keeps them: the update carries no hardware')
    call('/api/notifier/keys', {'action': 'update', 'id': KID, 'name': 'WORKSHOP-PC', 'sms': {'read': True, 'send': True,
                                'contacts': True}, 'devices': []}, session=S)
    check(d.notifier_hw_flags(d.notifier_key_by_id(KID)) == {'sd': False, 'flash': False, 'usb': True},
          'an edit of the key took the switches away')
    code, out = call('/api/notifier/keys', session=S)
    row = next((k for k in out.get('keys') or [] if k['id'] == KID), {})
    check(row.get('hardware') == {'sd': False, 'flash': False, 'usb': True}, 'the keys page: %r' % row.get('hardware'))

    print('the relay and the page')
    page = (HERE / 'web' / 'index.php').read_text(encoding='utf-8')
    for x in ("'pi-image', 'devices-builds', 'devices-factory', 'devices-slzb', 'devices-known', 'devices-pair'], true)",
              "|| $do === 'devices-pair');", "zigmon_relay('/api/notifier/devices/pair', 'POST', $in, 45.0",
              "preg_replace('/[^a-z0-9-]/', '', substr((string) ($_GET['board'] ?? ''), 0, 40))",
              "function ntfHwRow(k)", "r.appendChild(ntfHwRow(k));", "ntfAsk({action: 'update', id: k.id, hardware: want}",
              "if (hw && hw.flash) parts.push('flashes ESPs over USB');"):
        check(x in page, 'the page lacks: ' + x)
    i0 = page.index('var NTF_PRESETS')
    pre = page[i0:page.index('];', i0)]
    check('hardware' not in pre, 'a preset of the dialog holds the hardware switches')
finally:
    try:
        api.stop() if hasattr(api, 'stop') else None
    except Exception:                                    # noqa: BLE001
        pass
    try:
        d.store.close()
    except Exception:                                    # noqa: BLE001
        pass
    shutil.rmtree(W, ignore_errors=True)
print('review5932_desktop_devices: ' + ('all good' if not bad else '%d FAILED' % len(bad)))
sys.exit(1 if bad else 0)
