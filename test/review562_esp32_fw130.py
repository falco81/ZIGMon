#!/usr/bin/env python3
"""5.62: ZIGMon's side of gateway firmware 1.3.0 (esp32/PROTOCOL.md 5.2, 10.6 and 11.10), against test/mockesp_fw130.py.

  * store-and-forward: a gateway that kept events while ZIGMon could not reach it says so in hello; ZIGMon takes
    them oldest first (GET /stored, each page acknowledging the one before, the last one acknowledged too), puts
    their numbers and presses into the history at their own time - and fires no rule, no button binding and
    touches no live state for them; the state read right after is what is now; one event says how many;
  * an input button (the board button, a BLE Wall Switch's button): a device that presses - its presses are
    actions (bindings fire, the action history has them), its presses list for the Buttons editor; a state read
    again is no press;
  * BLE binary sensors: motion as occupancy, a window as a contact (inverted), beside their state;
  * the rooms of a BLE tag several gateways see: each gateway its room, the tag followed only once switched on;
    the strongest smoothed signal wins and keeps the tag until another is 6 dB stronger; the tag's own device with
    its room (history, a fact for rules), an event when it moves; esp_room_choose on its own;
  * a write-only secret in an item (a BLE sensor's key): shown as set and its last two characters, never its value;
    sent only when typed; a template keeps none of it; it is never written to the log, the events or the store;
  * the firmware repository: a version as a file (its name with version, chip and board), an administrator's only.

    python3 test/review562_esp32_fw130.py < /dev/null

Ports 20903 (the API), 20904 / 20905 (two fake gateways). Every name, address and key is made up.
"""
import base64
import json
import os
import socket
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-fw130-'))
API_PORT, A_PORT, B_PORT = 20903, 20904, 20905
bad = []
KEY = '231d39c1d7cc1ab1aee224cd096db932'      # the BTHome project's example key (made public by them)
NEWKEY = 'c0ffee00112233445566778899aabbcc'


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


for p in (API_PORT, A_PORT, B_PORT):
    if not port_free(p):
        print('port %d stays busy' % p)
        sys.exit(2)

sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402
import mockesp_fw130                                        # noqa: E402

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
FIRED, RULED = [], []
_fire, _rules = d.fire_bindings, d.queue_rules
d.fire_bindings = lambda dev, name, action: (FIRED.append((dev, action)), _fire(dev, name, action))
d.queue_rules = lambda dev, name, values: (RULED.append((dev, dict(values))), _rules(dev, name, values))
A_ID, B_ID = 'a1b2c3d4e5f6', 'b6c5d4e3f2a1'
A = mockesp_fw130.Gateway130(A_PORT, name='Hall gateway', gw_id=A_ID).start()
B = mockesp_fw130.Gateway130(B_PORT, name='Kitchen gateway', gw_id=B_ID).start()
B.store_forward = False
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)


def dev(gw, eid):
    return 'esp:%s:%s' % (gw, eid)


def call(path, body=None, session=None, raw=False):
    headers = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        headers['X-Zigmon-Session'] = session
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=headers,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            data = r.read()
            return (r.status, data, r.headers.get('Content-Disposition') or '') if raw else (r.status, json.loads(data or b'{}'))
    except urllib.error.HTTPError as e:
        data = e.read()
        return (e.code, data, '') if raw else (e.code, json.loads(data or b'{}'))


def esp(body, session=None):
    return call('/api/esp', body, session or S)


def events():
    d.store.flush(10)
    with d.store.lock:
        return [(r[0], r[1], r[2], r[3]) for r in d.store.db.execute('SELECT kind, detail, device, ts FROM events ORDER BY id').fetchall()]


def samples(dev_id, key):
    d.store.flush(10)
    with d.store.lock:
        return [(r[0], r[1]) for r in d.store.db.execute('SELECT ts, value FROM samples WHERE device=? AND key=? ORDER BY ts',
                                                          (dev_id, key)).fetchall()]


def live(dev_id):
    return (d.live.get(dev_id) or {}).get('payload') or {}


def gwv(gid):
    return next((g for g in call('/api/esp', session=S)[1].get('gateways') or [] if g['id'] == gid), None)


def pair(gw, gid):
    gw.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % gw.port, 'code': gw.code[0], 'fingerprint': gw.fingerprint,
                     'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (gid, code, out))
    check(until(lambda: (gwv(gid) or {}).get('online') is True, 10), '%s not online' % gid)
    esp({'action': 'detect', 'id': gid})


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    check(S and SO, 'the sign-ins')
    pair(A, A_ID)
    ents = {e['id']: e for m in (gwv(A_ID) or {}).get('modules') or [] for e in m['entities']}
    check(ents.get('button.boot', {}).get('input') is True and 'double_press' in ents['button.boot'].get('presses', []),
          'the board button described as an input with its presses: %r' % ents.get('button.boot'))
    check(ents.get('blepresence.jan_phone', {}).get('tag') == mockesp_fw130.TAG.lower(), 'the tag identity kept')
    check(ents.get('blesense.hall_motion_motion', {}).get('device_class') == 'motion', 'the device class kept')

    # ---- 1. an input button, live ----------------------------------------------------------------
    print('an input button: its presses are actions')
    BTN = dev(A_ID, 'button.boot')
    devrow = d.store.device(BTN) or {}
    check('action' in (devrow.get('exposes') or {}) and 'double_press' in (devrow['exposes']['action'].get('values') or []),
          'the button device exposes its presses: %r' % devrow.get('exposes'))
    n0 = len(FIRED)
    A.press('button.boot', 'double_press')
    check(until(lambda: (BTN, 'double_press') in FIRED[n0:], 6), 'the press fired the bindings: %r' % FIRED[n0:])
    check(until(lambda: any(k == 'action' and t == 'double_press' and dv == BTN for k, t, dv, _ in events()), 4),
          'the press is in the action history')
    n1 = len(FIRED)
    A.push('button.boot', 'state')        # its state again, no press
    time.sleep(1.5)
    check(not [f for f in FIRED[n1:] if f[0] == BTN], 'a state read again is no press: %r' % FIRED[n1:])
    A.press('blesense.wall_button2', 'hold_press')
    check(until(lambda: (dev(A_ID, 'blesense.wall_button2'), 'hold_press') in FIRED, 6), 'a BLE button: its press fired')

    # ---- 2. BLE binary sensors -----------------------------------------------------------------------
    print('BLE binary sensors: motion as occupancy, a window as a contact')
    A.push('blesense.hall_motion_motion', 'state', value=True)
    check(until(lambda: live(dev(A_ID, 'blesense.hall_motion_motion')).get('occupancy') is True, 6), 'motion: occupancy true')
    A.push('blesense.front_door_window', 'state', value=True)
    check(until(lambda: live(dev(A_ID, 'blesense.front_door_window')).get('contact') is False, 6), 'a window open: contact false')

    # ---- 3. store-and-forward ------------------------------------------------------------------------
    print('store-and-forward: what the gateway kept goes into the history at its own time')
    now = int(time.time())
    MOT = dev(A_ID, 'blesense.hall_motion')
    nr = len(RULED)
    nf = len(FIRED)
    for k in range(45):          # three pages of 20
        A.keep('blesense.hall_motion', 'state', at=now - 3600 + k * 60, attrs={'illuminance': 500 + k, 'battery': 96, 'rssi': -70})
    A.keep('button.boot', 'press', at=now - 1800, press='long_press', attrs={'press': 'long_press', 'presses': 9, 'at': now - 1800})
    A.keep('blesense.hall_motion_motion', 'state', at=now - 1700, value=True)
    A.keep('blepresence.jan_phone', 'state', at=now - 1600, value=True, attrs={'rssi': -60, 'last_seen': now - 1600})
    A.states['blesense.hall_motion']['attrs']['illuminance'] = 42       # what is now
    last_rid = A.rid
    A.reboot()          # a new boot: ZIGMon describes it again, says hello, takes what was kept, reads the state
    check(until(lambda: not A.kept, 15), 'the kept events all taken: %d left' % len(A.kept))
    check(until(lambda: A.stored_calls and A.stored_calls[-1] == (last_rid, 0), 5), 'the last one acknowledged: %r' % A.stored_calls[-3:])
    afters = [a for a, _m in A.stored_calls]
    check(afters == sorted(afters) and afters[0] == 0, 'asked oldest first, each page after the last: %r' % afters)
    ill = samples(MOT, 'illuminance')
    past = [(t, v) for t, v in ill if t < now - 60]
    check(len(past) >= 40 and past[0][0] == now - 3600 and past[0][1] == 500, 'the readings at their own time: %r' % past[:3])
    check(until(lambda: live(MOT).get('illuminance') == 42, 6), 'the live state is what is now (42), not the last kept: %r' % live(MOT))
    check(any(k == 'action' and t == 'long_press' and dv == BTN and ts == now - 1800 for k, t, dv, ts in events()),
          'the kept press in the action history at its time')
    check(not [f for f in FIRED[nf:] if f[1] == 'long_press'], 'a kept press fires no binding: %r' % FIRED[nf:])
    check(not [r for r in RULED[nr:] if r[0] == MOT and r[1].get('illuminance', 0) >= 500], 'kept readings run no rule')
    said = until(lambda: [t for k, t, dv, _ in events() if 'it kept while ZIGMon could not reach it' in t], 5) or []
    check(said and '48 events' in said[-1], 'one event says how many: %r' % said[-1:])
    # a gateway without store-and-forward is not asked
    pair(B, B_ID)
    check(not B.stored_calls, 'a gateway without it is never asked: %r' % B.stored_calls)

    # ---- 4. the rooms of a BLE tag -----------------------------------------------------------------
    print('the rooms of a BLE tag several gateways see')
    check(esp({'action': 'room', 'id': A_ID, 'room': 'Hall'})[0] == 200 and esp({'action': 'room', 'id': B_ID, 'room': 'Kitchen'})[0] == 200,
          'the rooms set')
    view = call('/api/esp', session=S)[1]
    tags = view.get('tags') or []
    check(len(tags) == 1 and tags[0]['tag'] == mockesp_fw130.TAG.lower() and tags[0]['on'] is False
          and sorted(g['room'] for g in tags[0]['gateways']) == ['Hall', 'Kitchen'], 'one tag, both gateways, off: %r' % tags)
    TAGDEV = tags[0]['device']
    A.seen(-60)
    time.sleep(1.2)
    check(d.store.device(TAGDEV) is None, 'not followed while it is off')
    code, out = esp({'action': 'tag_rooms', 'tag': mockesp_fw130.TAG, 'on': True}, SO)
    check(code == 403, 'an operator cannot switch it: %s' % code)
    check(esp({'action': 'tag_rooms', 'tag': mockesp_fw130.TAG, 'on': True})[0] == 200, 'followed')
    A.seen(-82)
    B.seen(-60)
    check(until(lambda: live(TAGDEV).get('room') == 'Kitchen', 8), 'in the Kitchen (B stronger): %r' % live(TAGDEV))
    for _ in range(4):
        A.seen(-58)               # a little stronger, not 6 dB: it stays
        time.sleep(0.3)
    time.sleep(1.0)
    check(live(TAGDEV).get('room') == 'Kitchen', 'hysteresis: stays in the Kitchen: %r' % live(TAGDEV))
    for _ in range(12):
        A.seen(-45)
        time.sleep(0.25)
    check(until(lambda: live(TAGDEV).get('room') == 'Hall', 8), 'moved to the Hall: %r' % live(TAGDEV))
    check(any('is in Hall' in t and dv == TAGDEV for k, t, dv, _ in events()), 'an event when it moved')
    check(until(lambda: (call('/api/esp', session=S)[1].get('tags') or [{}])[0].get('room') == 'Hall', 4), 'Settings shows the room')
    # the choice on its own
    t0 = 1000.0
    ch = d.esp_room_choose
    check(ch({'a': (-60, t0, True), 'b': (-70, t0, True)}, None, t0) == 'a', 'the strongest')
    check(ch({'a': (-60, t0, True), 'b': (-56, t0, True)}, 'a', t0) == 'a', 'kept within the margin')
    check(ch({'a': (-60, t0, True), 'b': (-53, t0, True)}, 'a', t0) == 'b', 'taken over beyond it')
    check(ch({'a': (-60, t0 - 400, True), 'b': (-80, t0, True)}, 'a', t0) == 'b', 'a gateway that stopped hearing it does not count')
    check(ch({'a': (-60, t0, False)}, 'a', t0) is None, 'nobody hears it: away')

    # ---- 5. a write-only secret in an item ------------------------------------------------------------
    print('a BLE sensor key: write-only, never logged')
    code, cfg = esp({'action': 'config_get', 'id': A_ID})
    sec = next((s for s in cfg.get('sections') or [] if s['id'] == 'blesense'), {})
    devs = next((f for f in sec.get('fields') or [] if f['key'] == 'devices'), {})
    kf = next((f for f in devs.get('item_fields') or [] if f['key'] == 'key'), None)
    check(kf is not None and kf['type'] == 'secret', 'the key field is offered as a secret: %r' % devs.get('item_fields'))
    ht = next((x for x in devs.get('value') or [] if x.get('id') == 'hall_ht'), {})
    check(ht.get('key_set') is True and ht.get('key_hint') == KEY[-2:] and 'key' not in ht, 'shown as set and its last two only: %r' % ht)
    check(KEY not in json.dumps(cfg), 'the key is nowhere in what Settings gets')
    items = [dict({k: v for k, v in x.items() if k in ('name', 'mac', 'format')}, _was=i) for i, x in enumerate(devs['value'])]
    code, out = esp({'action': 'config_set', 'id': A_ID, 'section': 'blesense', 'values': {'devices': items}})
    check(code == 200 and A.sensors[1]['key'] == KEY, 'left out: the gateway keeps its key: %s %r' % (code, out))
    posted = A.config_posts[-1][1]['devices']
    check(all('key' not in x for x in posted), 'no key sent when none was typed: %r' % posted)
    items[0]['key'] = NEWKEY
    code, out = esp({'action': 'config_set', 'id': A_ID, 'section': 'blesense', 'values': {'devices': items}})
    check(code == 200 and A.sensors[0]['key'] == NEWKEY, 'typed: sent and set: %s %r' % (code, out))
    code, out = esp({'action': 'template_save', 'id': A_ID, 'name': 'BLE set-up'})
    t = json.dumps(d.esp_templates())
    check(code == 200 and NEWKEY not in t and KEY not in t and '"key_set"' not in t and '"key_hint"' not in t, 'a template keeps none of it')
    d.store.flush(10)
    every = '\n'.join(LOG) + json.dumps(events())
    with d.store.lock:
        every += json.dumps([tuple(r) for r in d.store.db.execute('SELECT * FROM meta').fetchall()])
    check(NEWKEY not in every and KEY not in every, 'the keys are nowhere in the log, the events or the store')

    # ---- 6. a firmware of the repository as a file ------------------------------------------------------
    print('the firmware repository: a version as a file')
    img = mockesp.fw_image('1.3.0', chip='esp32s3', size=52000, board='slzb-06mg26u')
    code, out = call('/api/esp/firmware', {'part': 1, 'of': 1, 'upload_id': os.urandom(6).hex(), 'notes': '',
                                           'data': base64.b64encode(img).decode()}, S)
    check(code == 200, 'uploaded: %s %r' % (code, out))
    fw = next((f for f in d.esp_fw_repo() if f['version'] == '1.3.0'), None)
    code, data, disp = call('/api/esp/firmware/file?id=%s' % fw['id'], session=S, raw=True)
    check(code == 200 and data == img and 'ZigmonGateway-1.3.0-esp32s3-slzb-06mg26u.bin' in disp, 'the file: %s %d %s' % (code, len(data), disp))
    code, data, disp = call('/api/esp/firmware/file?id=%s' % fw['id'], session=SO, raw=True)
    check(code == 403, 'an operator may not: %s' % code)
    code, data, disp = call('/api/esp/firmware/file?id=deadbeef', session=S, raw=True)
    check(code == 404, 'no such firmware: %s' % code)
    # the request line of the API's access log is all: no event, no log line of its own
    check(not any(fw['id'] in x and not x.startswith('debug api ') for x in LOG) and not any('ZigmonGateway-1.3.0' in e[1] for e in events()),
          'the download is not logged')
    page = (HERE / 'web' / 'index.php').read_text()
    check("?api=esp-fw-file&id=" in page and "$what === 'esp-fw-file'" in page, 'the page offers it per version')
finally:
    for g in (A, B):
        try:
            g.stop()
        except Exception:                                   # noqa: BLE001
            pass
    api_stop = getattr(api, 'stop', None)
    if api_stop:
        api_stop()

print('FAILED: %d' % len(bad) if bad else 'all good')
os._exit(1 if bad else 0)
