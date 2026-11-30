#!/usr/bin/env python3
"""BLE presence of phones (esp32/PROTOCOL.md 11.13), ZIGMon's side, against two fake gateways (test/mockesp_fw130.py)
that both have the same phone as a tag - recognised by its identity key, described as "tag": "irk:<fingerprint>":

  * the tag identity of a phone ("irk:" + 16 hex digits) is kept - the same on both gateways, so it is one thing;
  * a person whose device list names the phone on gateway A is home while gateway B sees it and A does not (any
    gateway that has the tag counts), and B's change alone settles them at once; they leave once neither sees it and
    their grace is over; the arrival and the departure are events, and "person: home" holds as a rule condition;
  * the People editor's list says it is a phone, added on 2 gateways;
  * a fingerprint that is not 16 hex digits is no tag; nothing that looks like a key is in the status.

    python3 test/esp32_ble_phones.py < /dev/null

Ports 20963 (the API), 20964 / 20965 (two fake gateways). Every name, address and key is made up.
"""
import json
import os
import socket
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-blephones-'))
API_PORT, A_PORT, B_PORT = 20963, 20964, 20965
FP = 'irk:c90f1d7b0315307e'      # the fingerprint of the Bluetooth Core spec's sample IRK (Vol 3 Part H D.7), not a phone's
bad = []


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
A_ID, B_ID = 'a1b2c3d4e5f6', 'b6c5d4e3f2a1'


class PhoneGateway(mockesp_fw130.Gateway130):
    """Gateway130 whose tag blepresence.jan_phone is a phone by its key (its "tag" the key's fingerprint)."""
    def __init__(self, port, **kw):
        mockesp_fw130.Gateway130.__init__(self, port, **kw)
        for e in self.entities:
            if e['id'] == 'blepresence.jan_phone':
                e['tag'] = FP


A = PhoneGateway(A_PORT, name='Hall gateway', gw_id=A_ID).start()
B = PhoneGateway(B_PORT, name='Kitchen gateway', gw_id=B_ID).start()
B.store_forward = False
A.store_forward = False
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
        return [(r[0], r[1]) for r in d.store.db.execute('SELECT kind, detail FROM events ORDER BY id').fetchall()]


def pair(gw, gid):
    gw.new_code()
    code, out = esp({'action': 'pair', 'address': '127.0.0.1:%d' % gw.port, 'code': gw.code[0], 'fingerprint': gw.fingerprint,
                     'confirmed': True})
    check(code == 200, 'pairing %s: %s %r' % (gid, code, out))
    check(until(lambda: (gwv(gid) or {}).get('online') is True, 10), '%s not online' % gid)
    esp({'action': 'detect', 'id': gid})


def jan():
    return next((p for p in d.presence_state()['people'] if p['name'] == 'Jan'), {})


try:
    print('the identity of a phone by its key')
    check(zigmon.ESP_TAG_RE.match(FP) and zigmon.ESP_TAG_RE.match(FP.upper().replace('IRK', 'irk')), 'irk:<16 hex> is a tag')
    check(not zigmon.ESP_TAG_RE.match('irk:c90f1d7b0315307') and not zigmon.ESP_TAG_RE.match('irk:' + 'ab' * 16)
          and not zigmon.ESP_TAG_RE.match('irk:c90f1d7b0315307g'), 'only 16 hex digits')
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    pair(A, A_ID)
    pair(B, B_ID)
    for gid in (A_ID, B_ID):
        ents = {e['id']: e for m in (gwv(gid) or {}).get('modules') or [] for e in m['entities']}
        check(ents.get('blepresence.jan_phone', {}).get('tag') == FP, '%s: the phone\'s tag identity kept: %r' % (gid, ents.get('blepresence.jan_phone')))

    print('a person carries the phone; any gateway that sees it counts')
    A_DEV = 'esp:%s:blepresence.jan_phone' % A_ID
    d.save_people([{'name': 'Jan', 'macs': [A_DEV], 'grace_s': 0, 'notify': False}])
    pid = d.people()[0]['id']
    tags = {t['value']: t for t in d.esp_presence_tags()}
    check(tags.get(A_DEV, {}).get('phone') is True and tags[A_DEV].get('gateways') == 2,
          'the People editor: a phone, on 2 gateways: %r' % tags.get(A_DEV))
    A.seen(-95, here=False)
    B.seen(-62, here=True)                       # only the kitchen gateway sees it, the one not on Jan's list
    check(until(lambda: jan().get('home') is True, 8), 'home while gateway B sees the phone: %r' % jan())
    check('in range' in (jan().get('reason') or '') and 'Kitchen gateway' in (jan().get('device') or ''),
          'said why: %r / %r' % (jan().get('reason'), jan().get('device')))
    check(d._gate_holds('person:%s:home' % pid, d.presence_state()), 'the rule condition "Jan is home" holds')
    check(until(lambda: any(k == 'presence' and 'Jan arrived' in t for k, t in events()), 5), 'the arrival is an event')
    B.seen(-97, here=False)                      # neither sees it: gone, at once (grace 0)
    check(until(lambda: jan().get('home') is False, 8), 'out once no gateway sees it: %r' % jan())
    check(until(lambda: any(k == 'presence' and 'Jan left' in t for k, t in events()), 5), 'the departure is an event')
    A.seen(-60, here=True)                       # the listed gateway itself, as before
    check(until(lambda: jan().get('home') is True, 8), 'home again by gateway A: %r' % jan())

    print('nothing like a key anywhere')
    st = json.dumps(d.presence_state()) + json.dumps(d.esp_presence_tags())
    check('ec0234a357c8ad05341010a60a397d9b' not in st.lower() and FP in json.dumps([e for m in gwv(A_ID)['modules'] for e in m['entities']]),
          'the fingerprint only')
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
