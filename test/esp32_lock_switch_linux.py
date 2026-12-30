#!/usr/bin/env python3
"""A lock's own on/off switch on the gateway (esp32 PROTOCOL.md 5.4), the real firmware built for Linux (esp32/linux):
the Yeelock and Tuya lock modules as they run, a fake Yeelock over GATT (test/fake_gatt.py) counting connects.

  * a lock switched off (web /x/enable, the item's "enabled", the CLI `<module> item <id> on|off`): no entity, no state,
    a command to it 404, its Check refused - and no BLE work for it: the gateway never connects to it;
  * the CLI's `modules` (registry::describe, what ZIGMon's describe gets) lists it only as switched off; the items keep it,
    "enabled": false; the switch survives a restart (NVS "o<n>"), a lock from before (no "o<n>") is on;
  * switched on again: described as before (the same entity id and uid), its commands reach the lock again;
  * a Yeelock key file's locks (/x/keys): strict, never a key in the answer or the log, then picked and added (cloud_import).

    TMPDIR=/tmp/zp python3 test/esp32_lock_switch_linux.py < /dev/null

Port 20549. Every name, address and key is made up.
"""
import http.cookiejar
import json
import os
import re
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fake_gatt  # noqa: E402

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-gwlocksw-'))
GW = 20549
KEY = '00112233445566778899aabbccddeeff'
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
YEE_SVC = fake_gatt.u128('58af3dca-6fc0-4fa3-9464-74662f043a00')
YEE_CMD = fake_gatt.u128('58af3dca-6fc0-4fa3-9464-74662f043a3b')
YEE_NTF = fake_gatt.u128('58af3dca-6fc0-4fa3-9464-74662f043a3a')


def yee_answer(h, data, dev):
    if h != dev.handle_of(YEE_CMD):
        return
    if data[:1] != b'\x08':          # the action: unlocking, unlocked (a time sync gets no answer)
        ntf = dev.handle_of(YEE_NTF)
        time.sleep(0.1)
        dev.notify(ntf, b'\x02' + bytes(19))
        time.sleep(0.1)
        dev.notify(ntf, b'\x03' + bytes(19))


YEE = fake_gatt.FakeDevice(str(W / 'gatt.sock'), [
    (fake_gatt.u16(0x1800), [(fake_gatt.u16(0x2A00), 0x02, b'EL_FAKE1', False)]),
    (YEE_SVC, [(YEE_CMD, 0x0C, b'', False), (YEE_NTF, 0x10, b'', True)]),
    (fake_gatt.u16(0x180F), [(fake_gatt.u16(0x2A19), 0x12, bytes([77]), True)]),
], on_write=yee_answer)
LOCK = 'E1:00:00:00:00:13'
env = dict(os.environ, ZGW_DATA=str(W / 'gw'), ZGW_HTTPS_PORT=str(GW), ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(W / 'noled'),
           ZGW_BLE_FAKE=str(feed), ZGW_GATT_FAKE=str(W / 'gatt.sock'))
OUT = []
PROC = [None]


def start():
    proc = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    threading.Thread(target=lambda: [OUT.append(ln.decode(errors='replace')) for ln in proc.stdout], daemon=True).start()
    PROC[0] = proc


def stop():
    proc = PROC[0]
    if proc is None:
        return
    proc.terminate()
    try:
        proc.wait(5)
    except subprocess.TimeoutExpired:
        proc.kill()
    PROC[0] = None


ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE
op = [None]
CSRF = ['x']


def web(path, body=None):
    q = urllib.request.Request('https://127.0.0.1:%d/api%s' % (GW, path),
                               data=None if body is None else json.dumps(body).encode(),
                               headers={'Content-Type': 'application/json', 'X-Gw-Csrf': CSRF[0]},
                               method='GET' if body is None else 'POST')
    try:
        with op[0].open(q, timeout=20) as x:
            return x.status, json.loads(x.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def login():
    op[0] = urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx),
                                        urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
    if not until(lambda: web('/setup', {'password': 'admin pass 12'})[0] in (200, 409), 30):
        return False
    code, s = web('/login', {'password': 'admin pass 12'})
    CSRF[0] = s.get('csrf', 'x')
    return code == 200


def cli(line, wait_for, secs=8):
    n = len(OUT)
    PROC[0].stdin.write((line + '\n').encode())
    PROC[0].stdin.flush()
    return until(lambda: (lambda t: t if wait_for in t else None)(''.join(OUT[n:])), secs, 0.1) or ''.join(OUT[n:])


def mod(mid):
    code, m = web('/m/' + mid)
    return m if code == 200 else {}


def job_done(job, secs=40):
    return until(lambda: next((j for j in web('/state')[1].get('jobs') or [] if j.get('id') == job and j.get('status') == 'done'), None),
                 secs, 0.5)


stop_adv = [False]


def advertise():
    while not stop_adv[0]:
        with open(feed, 'a') as f:
            f.write('[NEW] Device %s EL_FAKE1\n[CHG] Device %s RSSI: -55\n' % (LOCK, LOCK))
        time.sleep(0.5)


try:
    start()
    if not check(login(), 'the gateway answers, logged in'):
        raise SystemExit
    threading.Thread(target=advertise, daemon=True).start()

    print('two Yeelocks, one Tuya lock')
    check(web('/m/yeelock/enabled', {'enabled': True})[0] == 200, 'yeelock on')
    code, r = web('/m/yeelock/items', {'name': 'Drawer', 'id': 'drawer', 'sn': 'FAKE1', 'key': KEY})
    check(code == 200, 'a lock added: %s %r' % (code, r))
    code, r = web('/m/yeelock/items', {'name': 'Shed', 'id': 'shed', 'sn': 'FAKE2', 'key': KEY, 'enabled': False})
    check(code == 200, 'a lock added switched off: %s %r' % (code, r))
    check(web('/m/tuyalock/enabled', {'enabled': True})[0] == 200, 'tuyalock on')
    code, r = web('/m/tuyalock/items', {'name': 'Box', 'id': 'box', 'uuid': 'tuyafakeuuid0009', 'local_key': 'abcdefghijklmnop',
                                        'device_id': 'bf0000000000000009'})
    check(code == 200, 'a Tuya lock added: %s %r' % (code, r))
    m = mod('yeelock')
    items = {i['id']: i for i in m.get('items') or []}
    check(items.get('drawer', {}).get('enabled') is True and items.get('shed', {}).get('enabled') is False,
          'the items say which is on: %r' % {k: v.get('enabled') for k, v in items.items()})
    ents = {e['id'] for e in m.get('entities') or []}
    check(ents == {'yeelock.drawer'}, 'one added switched off is not described: %r' % ents)
    check(any(f.get('key') == 'enabled' and f.get('type') == 'bool' for f in m['schema']['collection']['fields'])
          and m['schema']['collection'].get('switch', {}).get('call') == 'enable', 'the schema: the "enabled" field and the switch')
    tabs = [(i.get('tab'), i.get('call'), i.get('kind')) for i in m['schema']['collection'].get('imports') or []]
    check(tabs == [('Yeelock account', 'cloud', None), ('Key file', 'keys', 'file')], 'the Yeelock imports as tabs: %r' % tabs)
    # the first check of the new lock (it connects): let it end before counting
    until(lambda: not any(j.get('status') != 'done' for j in web('/state')[1].get('jobs') or []), 40, 0.5)
    code, r = web('/command', {'entity': 'yeelock.drawer', 'action': 'unlock'})
    j = job_done(r.get('job'))
    check(code == 202 and j and j.get('ok') is True, 'the lock that is on works: %s %r' % (code, j))
    n_conn = len(YEE.connects)
    check(n_conn >= 1, 'it was connected to: %r' % YEE.connects)

    print('switched off')
    code, r = web('/m/yeelock/x/enable', {'id': 'drawer', 'enabled': False})
    check(code == 200 and r.get('enabled') is False, 'off: %s %r' % (code, r))
    m = mod('yeelock')
    check(not m.get('entities'), 'not described: %r' % [e['id'] for e in m.get('entities') or []])
    st = web('/state')[1].get('entities') or {}
    check('yeelock.drawer' not in st and 'yeelock.shed' not in st and 'tuyalock.box' in st, 'no state for it: %r' % sorted(st))
    code, r = web('/command', {'entity': 'yeelock.drawer', 'action': 'unlock'})
    check(code == 404, 'a command to it: 404: %s %r' % (code, r))
    code, r = web('/command', {'entity': 'yeelock.shed', 'action': 'open'})
    check(code == 404, 'to the other one off: 404: %s %r' % (code, r))
    code, r = web('/m/yeelock/x/check', {'id': 'drawer'})
    check(code == 409, 'its Check refused: %s %r' % (code, r))
    out = cli('yeelock do drawer battery', 'refused')
    check('refused (404)' in out, 'the CLI\'s do: refused: %r' % out[-200:])
    out = cli('modules', 'yeelock.shed')
    check(re.search(r'yeelock\.drawer\s+switched off', out) and re.search(r'yeelock\.shed\s+switched off', out)
          and not re.search(r'yeelock\.drawer\s+lock\b', out), 'describe: only its id, as switched off: %r' % out[-900:])
    time.sleep(6)                     # a scan's worth: nothing may reach for it
    check(len(YEE.connects) == n_conn, 'no BLE connect to a lock switched off: %r' % YEE.connects[n_conn:])

    print('the CLI, a restart')
    out = cli('tuyalock item box off', 'box is')
    check('box is off' in out, 'tuyalock item box off: %r' % out[-200:])
    check('tuyalock.box' not in (web('/state')[1].get('entities') or {}), 'the Tuya lock: no state')
    code, r = web('/command', {'entity': 'tuyalock.box', 'action': 'open'})
    check(code == 404, 'a command to the Tuya lock off: 404: %s' % code)
    out = cli('yeelock list', 'Shed')
    check('OFF' in out, 'yeelock list says OFF: %r' % out[-400:])
    stop()
    start()
    check(login(), 'up again')
    m = mod('yeelock')
    check({i['id']: i.get('enabled') for i in m.get('items') or []} == {'drawer': False, 'shed': False} and not m.get('entities'),
          'the switch kept across a restart: %r' % {i['id']: i.get('enabled') for i in m.get('items') or []})
    check({i['id']: i.get('enabled') for i in mod('tuyalock').get('items') or []} == {'box': False}, 'the Tuya one too')

    print('switched on again')
    out = cli('yeelock item drawer on', 'drawer is')
    check('drawer is on' in out, 'yeelock item drawer on: %r' % out[-200:])
    code, r = web('/m/tuyalock/x/enable', {'id': 'box', 'enabled': True})
    check(code == 200 and r.get('enabled') is True, 'the Tuya lock on: %s %r' % (code, r))
    e = {x['id']: x for x in mod('yeelock').get('entities') or []}
    check(list(e) == ['yeelock.drawer'] and e['yeelock.drawer'].get('uid') == 'sn:FAKE1', 'described again, the same id and uid: %r' % e)
    check('uid' in {x['id']: x for x in mod('tuyalock').get('entities') or []}.get('tuyalock.box', {}), 'the Tuya lock described again')
    code, r = web('/m/yeelock/items/shed', {'name': 'Shed', 'sn': 'FAKE2', 'enabled': True})
    check(code == 200 and 'yeelock.shed' in {x['id'] for x in mod('yeelock').get('entities') or []}, 'on again by Edit: %s %r' % (code, r))
    n_conn = len(YEE.connects)
    code, r = web('/command', {'entity': 'yeelock.drawer', 'action': 'unlock'})
    j = job_done(r.get('job'))
    check(code == 202 and j and j.get('ok') is True and len(YEE.connects) > n_conn, 'its commands reach the lock again: %s %r' % (code, j))

    print('a Yeelock key file')
    code, r = web('/m/yeelock/x/keys', {'devices': [{'name': 'Gate', 'sn': 'FAKE3', 'sign_key': 'a0a1a2a3a4a5a6a7a8a9'},
                                                    {'name': 'Drawer again', 'sn': 'FAKE1', 'sign_key': KEY}]})
    res = {x['sn']: x for x in r.get('results') or []}
    check(code == 200 and set(res) == {'FAKE3', 'FAKE1'} and res['FAKE1'].get('known') is True and res['FAKE3'].get('has_key'),
          'read: %s %r' % (code, r))
    check('a0a1a2a3' not in json.dumps(r) and '00112233' not in json.dumps(r), 'no key in the answer')
    code, r = web('/m/yeelock/x/keys', {'devices': [{'name': 'Fine', 'sn': 'FAKE4', 'sign_key': KEY}, {'name': 'Bad', 'sn': 'FAKE5', 'sign_key': 'beef'}]})
    check(code == 400 and 'lock 2' in r.get('error', '') and 'beef' not in r.get('error', ''), 'a bad record refuses the file: %s %r' % (code, r))
    code, r = web('/m/yeelock/x/keys', {'devices': [{'sn': 'FAKE6', 'sign_key': KEY}, {'sn': 'EL_FAKE6', 'sign_key': KEY}]})
    check(code == 400 and 'twice' in r.get('error', ''), 'a serial number twice: %s %r' % (code, r))
    code, r = web('/m/yeelock/x/keys', {'devices': [{'name': 'Gate', 'sn': 'FAKE3', 'sign_key': 'a0a1a2a3a4a5a6a7a8a9'}]})
    code, r = web('/m/yeelock/x/cloud_import', {'sns': ['FAKE3']})
    check(code == 200 and r.get('added') == 1, 'picked and added: %s %r' % (code, r))
    items = {i['sn']: i for i in mod('yeelock').get('items') or []}
    check('FAKE3' in items and items['FAKE3']['name'] == 'Gate' and items['FAKE3'].get('enabled') is True, 'the lock from the file: %r' % items.get('FAKE3'))
    log = ''.join(OUT)
    check(KEY not in log and 'a0a1a2a3' not in log, 'never a key in the log')
finally:
    stop_adv[0] = True
    YEE.close()
    stop()
if bad:
    print(''.join(OUT)[-3000:])
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall passed')
