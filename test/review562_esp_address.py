#!/usr/bin/env python3
"""ESP32 gateways: when a gateway's address changes (esp32/PROTOCOL.md 15), ZIGMon's side, against the fake gateway.

  * Change address (an administrator's): taken only when the pinned certificate AND a signed hello with the
    gateway's id answer there - then kept, said as an event ("checked: same certificate and key"), and the
    gateway asked there at once; refused with its reason for a different device (another certificate), for the
    gateway that made a new certificate (pair it again), for another id, an answer not signed with the key,
    nothing listening; the address and the port given apart; the tries rate-limited; an operator, a viewer and
    nobody refused before the gateway is asked;
  * finding it again by itself (on by default): after ESP_REFIND_AFTER_S unreachable, its name
    <hostname>.local and an mDNS browse for _zigmon-gw._tcp with TXT id=<its id> - against a fake mDNS
    responder - each address found checked the same way (a decoy with the same TXT id but another certificate
    refused, a decoy of another id ignored), at most every ESP_REFIND_EVERY_S, off when switched off; said on the
    card ("found again at ... via mDNS");
  * the gateway's own notice (opt-in on the gateway): off unless a gateway says "announce": true in its hello;
    signed with the device key (a wrong signature, an old time, a nonce again, another id refused); one per
    gateway per ESP_ANNOUNCE_GAP_S and ESP_ANNOUNCE_MOST of all of them; ZIGMon's answer signed back; the
    address it names taken only after the same check (a different device there refused); through the PHP relay;
  * nothing secret in the log, the events, the answers, the view;
  * the page (Playwright): the address and how it was set on the card, the offline hint, the Change address…
    dialog (a refusal said in it, a change taken); and the gateway's own ZIGMon page (webmock): the opt-in.

    python3 test/review562_esp_address.py < /dev/null

Ports 21400-21412. Every name and number here is made up.
"""
import hashlib
import hmac
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / 'test'))
W = Path(tempfile.mkdtemp(prefix='zigmon-espaddr-'))
API_PORT, GW_PORT, MDNS_PORT, PHP_PORT, WEBMOCK_PORT = 21400, 21401, 21410, 21411, 21412
P2, P3, P4, P5, P6, P7, P8 = 21402, 21403, 21404, 21405, 21406, 21407, 21408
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


sys.argv = ['zigmon']
sys.path.insert(0, str(HERE))
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))
zigmon.load_config()
(W / 'state').mkdir()
zigmon.CONFIG.update({
    'db_file': str(W / 'z.db'), 'api_port': API_PORT, 'api_host': '127.0.0.1', 'token_file': str(W / 'token'),
    'pin': '', 'sensors': [], 'plugs': [], 'mqtt_host': '', 'log_file': '', 'state_dir': str(W / 'state'),
    'debug': 0, 'blacklist': 0, 'public_view': False, 'deck_dir': str(W / 'nodeck'), 'heating_enforce': 'never'})

# ---- the parts on their own -------------------------------------------------------------------
print('the notice\'s vector (PROTOCOL.md 15)')
body = (b'{"v":1,"id":"a1b2c3d4e5f6","ip":"192.168.1.41","port":443,"hostname":"zigmon-gw-d4e5f6","net":"wifi",'
        b'"fw":"1.3.0","boot":"9f3a01c2","why":"changed"}')
check(zigmon.esp_announce_sig(bytes(range(32)), 'a1b2c3d4e5f6', '1764340000', '00112233445566778899aabbccddeeff', body)
      == 'a1b50f7c399962499fcbffcbb2c941f85733c0c79816788dc68be2e5d9b58219', 'the notice signature')
check(zigmon.esp_announce_answer_sig(bytes(range(32)), '00112233445566778899aabbccddeeff', 'checking')
      == '307be0deda1510b4e2711329096c65a66385f8f7281d3169801688052ca7ebf3', 'the answer signature')


# ---- a fake mDNS responder --------------------------------------------------------------------
def dns_name(name):
    out = b''
    for label in name.rstrip('.').split('.'):
        out += bytes([len(label)]) + label.encode()
    return out + b'\x00'


def rr(name, rtype, rdata, ttl=120):
    return dns_name(name) + struct.pack('>HHIH', rtype, 0x8001, ttl, len(rdata)) + rdata


class FakeMdns(object):
    """Answers what ZIGMon asks: A for <hostname>.local, PTR for _zigmon-gw._tcp.local (with SRV, TXT and A for each
    instance) - from self.hosts {name: ip} and self.instances [(instance, id, target, ip, port)]. self.asked counts."""

    def __init__(self, port):
        self.hosts, self.instances, self.asked = {}, [], []
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind(('127.0.0.1', port))
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                data, src = self.s.recvfrom(9000)
            except OSError:
                return
            try:
                qd = struct.unpack('>H', data[4:6])[0]
                off, qs = 12, []
                for _ in range(qd):
                    labels, off = zigmon._mdns_name(data, off)
                    qtype = struct.unpack('>H', data[off:off + 2])[0]
                    off += 4
                    qs.append(('.'.join(labels).lower(), qtype))
            except Exception:                               # noqa: BLE001
                continue
            self.asked.append((time.time(), qs))
            ans = []
            for name, qtype in qs:
                if qtype == 1 and name in self.hosts:
                    ans.append(rr(name, 1, socket.inet_aton(self.hosts[name])))
                if qtype == 12 and name == '_zigmon-gw._tcp.local':
                    for inst, gid, target, ip, port in self.instances:
                        full = '%s._zigmon-gw._tcp.local' % inst
                        ans.append(rr(name, 12, dns_name(full)))
                        ans.append(rr(full, 33, struct.pack('>HHH', 0, 0, port) + dns_name(target)))
                        txt = b''.join(bytes([len(x)]) + x for x in (b'id=' + gid.encode(), b'v=1', b'fw=1.3.0'))
                        ans.append(rr(full, 16, txt))
                        ans.append(rr(target, 1, socket.inet_aton(ip)))
            if ans:
                head = struct.pack('>HHHHHH', struct.unpack('>H', data[:2])[0], 0x8400, 0, len(ans), 0, 0)
                self.s.sendto(head + b''.join(ans), src)


mdns = FakeMdns(MDNS_PORT)

d = zigmon.Daemon()
d.notify = lambda *a, **k: None
d.ESP_WAIT_S = 1
d.ESP_BACKOFF_S = (0.2, 0.5)
d.ESP_CERT_BACKOFF_S = 0.5
d.ESP_HELLO_S = 2
d.ESP_CHECK_TIMEOUT_S = 3.0
d.ESP_MDNS_DEST = ('127.0.0.1', MDNS_PORT)
d.ESP_MDNS_WAIT_S = 0.5
d.ESP_REFIND_RESOLVER = False
d.ESP_REFIND_AFTER_S = 3600          # not yet: first the change by hand
d.ESP_ADDR_TRIES = (100, 60)
d.ESP_ANNOUNCE_GAP_S = 0
gw = mockesp.FakeGateway(GW_PORT).start()
GWID = mockesp.GW_ID
HOSTNAME = gw.config['system']['hostname']
api = zigmon.ApiServer(d)
api.start()
time.sleep(0.3)
other = None


def call(path, body=None, session=None, headers=None):
    heads = {'X-Zigmon-Token': d.token, 'Content-Type': 'application/json', 'X-Zigmon-Client': '192.168.40.10'}
    if session:
        heads['X-Zigmon-Session'] = session
    heads.update(headers or {})
    req = urllib.request.Request('http://127.0.0.1:%d%s' % (API_PORT, path), headers=heads,
                                 data=None if body is None else json.dumps(body).encode(),
                                 method='GET' if body is None else 'POST')
    try:
        with urllib.request.urlopen(req, timeout=40) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


ANSWERS = []


def say(path, body=None, session=None, headers=None):
    code, out = call(path, body, session, headers)
    ANSWERS.append(json.dumps(out))
    return code, out


def events():
    d.store.flush(10)
    with d.store.lock:
        return [r[0] for r in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]


def row():
    return d.esp_row(GWID)


def view(session):
    code, out = call('/api/esp', session=session)
    return next((g for g in out.get('gateways') or [] if g['id'] == GWID), None)


def online():
    return (d._esp_rt_of(GWID) or {}).get('online') is True


def wait_offline():
    return until(lambda: d._esp_rt_of(GWID).get('online') is False, 10)


def addr(address, port=None, session=None):
    b = {'action': 'address', 'id': GWID, 'address': address}
    if port is not None:
        b['port'] = port
    return say('/api/esp', b, session)


def announce(headers, raw, path='/api/esp/announce'):
    code, out = say(path, {'raw': raw.decode() if isinstance(raw, bytes) else raw, 'from': '192.168.1.41'},
                    headers=dict(headers, **{'X-Zigmon-Token': ''}))
    return code, out


try:
    d.account_add('owner', 'admin', 'owner pass 12', must_change=False, quiet=True)
    d.account_add('jana', 'operator', 'jana pass 12', must_change=False, quiet=True)
    d.account_add('eva', 'viewer', 'eva pass 1234', must_change=False, quiet=True)
    S = call('/api/auth/login', {'name': 'owner', 'password': 'owner pass 12'})[1].get('token') or ''
    SO = call('/api/auth/login', {'name': 'jana', 'password': 'jana pass 12'})[1].get('token') or ''
    SV = call('/api/auth/login', {'name': 'eva', 'password': 'eva pass 1234'})[1].get('token') or ''
    check(S and SO and SV, 'the sign-ins')

    print('pairing: its address set at pairing, its hostname kept')
    code, out = say('/api/esp', {'action': 'pair', 'address': '127.0.0.1:%d' % GW_PORT, 'code': gw.new_code(),
                                 'fingerprint': gw.fingerprint, 'confirmed': True, 'name': 'Hall'}, S)
    check(code == 200 and out.get('id') == GWID, 'pairing: %s %r' % (code, out))
    KEY = (row() or {}).get('key') or ''
    check(until(online, 8), 'not online after pairing')
    g = view(S)
    check(g and g['address'] == '127.0.0.1:%d' % GW_PORT and g['address_how'] == 'pairing' and g['hostname'] == HOSTNAME
          and g['refind'] is True and g['announce'] is False, 'the view after pairing: %r' % {k: (g or {}).get(k) for k in (
              'address', 'address_how', 'hostname', 'refind', 'announce')})

    # ---- 1. Change address, by hand ----------------------------------------------------------------
    print('change address: permissions')
    gw.move(P2)
    check(wait_offline(), 'not offline after moving')
    n = len(gw.requests)
    for who in (SO, SV, None):
        code, _ = addr('127.0.0.1:%d' % P2, session=who)
        check(code == 403, 'a change of address by %s: %s' % (who and who[:4], code))
    check(len(gw.requests) == n and row()['address'] == '127.0.0.1:%d' % GW_PORT, 'the gateway was asked for somebody refused')

    print('change address: nothing there, a different device, another id, not signed, a new certificate')
    code, out = addr('127.0.0.1:%d' % P8, session=S)
    check(code == 502 and 'nothing answers' in out.get('error', ''), 'nothing there: %s %r' % (code, out))
    other = mockesp.FakeGateway(P3, gw_id='f0f0f0f0f0f0').start()
    other.key = b'k' * 32
    code, out = addr('127.0.0.1:%d' % P3, session=S)
    check(code == 409 and 'a different device answers there' in out.get('error', ''), 'a different device: %s %r' % (code, out))
    gw.hello_id = 'ffffffffffff'
    code, out = addr('127.0.0.1:%d' % P2, session=S)
    check(code == 409 and 'it says it is gateway ffffffffffff' in out.get('error', ''), 'another id: %s %r' % (code, out))
    gw.hello_id = None
    gw.bad_sig = True
    code, out = addr('127.0.0.1:%d' % P2, session=S)
    check(code == 409 and 'not signed with the key' in out.get('error', ''), 'not signed: %s %r' % (code, out))
    gw.bad_sig = False
    keep = (gw.cert, gw.keyfile, gw.fingerprint)
    gw.move(P4, new_cert=True)
    code, out = addr('127.0.0.1', port=P4, session=S)
    check(code == 409 and 'made a new certificate' in out.get('error', '') and 'pair it again' in out.get('error', ''),
          'a new certificate: %s %r' % (code, out))
    gw.stop()
    gw.cert, gw.keyfile, gw.fingerprint = keep
    gw.move(P2)
    check(row()['address'] == '127.0.0.1:%d' % GW_PORT, 'the address changed by a refusal: %r' % row()['address'])
    ev = events()
    check(any('address 127.0.0.1:%d refused (a different device answers there' % P3 in e for e in ev)
          and any('refused (it says it is gateway ffffffffffff' in e for e in ev), 'the refusals said: %r' % ev[-6:])
    code, out = say('/api/esp', {'action': 'address', 'id': GWID, 'address': '127.0.0.1:%d' % P2, 'port': '99999'}, S)
    check(code == 400 and 'port' in out.get('error', ''), 'a bad port: %s %r' % (code, out))
    code, out = say('/api/esp', {'action': 'address', 'id': GWID, 'address': 'http://x'}, S)
    check(code == 400, 'http://: %s %r' % (code, out))

    print('change address: the same certificate and key - taken')
    code, out = addr('127.0.0.1', port=str(P2), session=S)
    check(code == 200 and out.get('changed') is True and 'same certificate and key' in out.get('message', ''),
          'the change: %s %r' % (code, out))
    check(row()['address'] == '127.0.0.1:%d' % P2 and row()['address_how'] == 'manual' and row()['address_prev'] ==
          '127.0.0.1:%d' % GW_PORT, 'kept: %r' % {k: row().get(k) for k in ('address', 'address_how', 'address_prev')})
    check(until(online, 8), 'not online at the new address')
    check(any('ESP32 gateway Hall: address changed from 127.0.0.1:%d to 127.0.0.1:%d (checked: same certificate and key) by owner'
              % (GW_PORT, P2) == e for e in events()), 'the event: %r' % events()[-4:])
    g = view(S)
    check(g['address_how'] == 'manual' and g['address_by'] == 'owner' and g['address_how_words'] == 'changed by hand',
          'the view: %r' % {k: g.get(k) for k in ('address_how', 'address_by', 'address_how_words')})
    code, out = addr('127.0.0.1:%d' % P2, session=S)
    check(code == 200 and out.get('changed') is False, 'the same address again: %s %r' % (code, out))

    print('change address: rate-limited')
    d.ESP_ADDR_TRIES = (2, 60)
    d._esp_rt_of(GWID)['addr_tries'] = []
    codes = [addr('127.0.0.1:%d' % P8, session=S)[0] for _ in range(3)]
    check(codes[:2] == [502, 502] and codes[2] == 400, 'the tries: %r' % codes)
    code, out = addr('127.0.0.1:%d' % P8, session=S)
    check(code == 400 and 'too many tries' in out.get('error', ''), 'too many: %s %r' % (code, out))
    d.ESP_ADDR_TRIES = (100, 60)

    # ---- 2. finding it again by itself --------------------------------------------------------------
    print('finding it again: by its name over mDNS')
    d.ESP_REFIND_AFTER_S = 1
    d.ESP_REFIND_EVERY_S = 2
    gw.move(GW_PORT, host='127.0.0.2')       # the port stays, the address changes (DHCP)
    d._esp_change(GWID, address='127.0.0.1:%d' % GW_PORT)
    d.esp_restart(GWID)
    mdns.hosts['%s.local' % HOSTNAME] = '127.0.0.2'
    check(until(lambda: row()['address'] == '127.0.0.2:%d' % GW_PORT, 20), 'not found by its name: %r' % row()['address'])
    check(row()['address_how'] == 'hostname' and until(online, 8), 'how: %r' % row().get('address_how'))
    check(any(('address changed from 127.0.0.1:%d to 127.0.0.2:%d (checked: same certificate and key) - found by its name %s.local'
               % (GW_PORT, GW_PORT, HOSTNAME)) in e for e in events()), 'the event: %r' % events()[-3:])
    g = view(S)
    check((g.get('refind_note') or {}).get('words', '').startswith('found again at 127.0.0.2:%d by its name' % GW_PORT),
          'on the card: %r' % g.get('refind_note'))
    mdns.hosts.clear()

    print('finding it again: the mDNS browse for its id (a decoy refused, another id ignored)')
    decoy = mockesp.FakeGateway(P6, host='127.0.0.5', gw_id=GWID).start()      # its id, another certificate
    mdns.instances = [('zigmon-gw-000001', '000000000001', 'zigmon-gw-000001.local', '127.0.0.6', P7),
                      ('zigmon-gw-decoy', GWID, 'zigmon-gw-decoy.local', '127.0.0.5', P6),
                      ('zigmon-gw-d4e5f6', GWID, '%s.local' % HOSTNAME, '127.0.0.3', P5)]
    before = len(events())
    gw.move(P5, host='127.0.0.3')
    check(until(lambda: row()['address'] == '127.0.0.3:%d' % P5, 25), 'not found over mDNS: %r' % row()['address'])
    check(row()['address_how'] == 'mdns' and until(online, 8), 'how: %r' % row().get('address_how'))
    ev = events()[before:]
    check(any('found via mDNS' in e and '127.0.0.3:%d' % P5 in e for e in ev), 'the event: %r' % ev)
    check(any('mDNS named 127.0.0.5:%d, but a different device answers there' % P6 in e for e in ev), 'the decoy: %r' % ev)
    check(not any('127.0.0.6' in e for e in ev), 'another id was tried: %r' % ev)
    check('found again at 127.0.0.3:%d via mDNS' % P5 in (view(S).get('refind_note') or {}).get('words', ''),
          'on the card: %r' % view(S).get('refind_note'))
    decoy.close()

    print('finding it again: rate-limited, and off when switched off')
    mdns.instances = []
    gw.stop()
    check(wait_offline(), 'not offline')
    time.sleep(1.2)
    t0 = time.time()
    time.sleep(5.5)
    asked = [a for a in mdns.asked if a[0] >= t0]
    check(1 <= len(asked) <= 4, 'asked %d times in 5.5 s (every %d s at most)' % (len(asked), d.ESP_REFIND_EVERY_S))
    check('nothing found' in (view(S).get('refind_note') or {}).get('words', ''), 'the card: %r' % view(S).get('refind_note'))
    code, out = say('/api/esp', {'action': 'refind', 'id': GWID, 'on': False}, S)
    check(code == 200 and row().get('refind') is False, 'refind off: %s %r' % (code, out))
    code, _ = say('/api/esp', {'action': 'refind', 'id': GWID, 'on': True}, SO)
    check(code == 403, 'refind by an operator: %s' % code)
    time.sleep(2.5)
    t1 = time.time()
    time.sleep(4.5)
    check(not [a for a in mdns.asked if a[0] >= t1], 'asked while switched off')
    say('/api/esp', {'action': 'refind', 'id': GWID, 'on': True}, S)
    d.ESP_REFIND_AFTER_S = 3600
    gw.start()
    check(until(online, 10), 'back')

    # ---- 3. the gateway's own notice --------------------------------------------------------------
    print('the notice: off unless a gateway announces itself')
    h, raw = gw.notice('127.0.0.4', P6)
    code, out = announce(h, raw)
    check(code == 404 and row()['address'] == '127.0.0.3:%d' % P5, 'a notice while none announces: %s %r' % (code, out))
    gw.announce = True
    check(until(lambda: row().get('announce') is True, 10), 'hello\'s announce not kept')
    check(view(S)['announce'] is True, 'the view: announce')

    print('the notice: refused unsigned, wrongly signed, old, again, of another gateway, malformed')
    h, raw = gw.notice('127.0.0.4', P6, key=b'x' * 32)
    code, out = announce(h, raw)
    check(code == 401, 'a wrong signature: %s %r' % (code, out))
    check(any('a notice of a new address not signed with its key' in e for e in events()), 'said: %r' % events()[-2:])
    h, raw = gw.notice('127.0.0.4', P6, ts=int(time.time()) - 900)
    check(announce(h, raw)[0] == 401, 'an old notice')
    h, raw = gw.notice('127.0.0.4', P6, gw_id='0123456789ab')
    check(announce(h, raw)[0] == 403, 'another gateway\'s notice')
    h, raw = gw.notice('127.0.0.4', P6)
    check(announce(dict(h, **{'X-Gw-Sig': 'zz'}), raw)[0] == 400, 'a malformed signature')
    check(announce(h, raw + b' ')[0] == 401, 'a body changed after signing')
    h2, raw2 = gw.notice('not-an-ip', P6)
    check(announce(h2, raw2)[0] == 400, 'not an IP')
    check(row()['address'] == '127.0.0.3:%d' % P5, 'the address changed by a refused notice')

    print('the notice: a different device at the address it names - not taken')
    other.move(P7, host='127.0.0.4')
    h, raw = gw.notice('127.0.0.4', P7)
    code, out = announce(h, raw)
    check(code == 202 and out.get('result') == 'checking', 'the notice: %s %r' % (code, out))
    check(until(lambda: any('announced 127.0.0.4:%d, not taken: a different device answers there' % P7 in e for e in events()), 10),
          'the refusal said: %r' % events()[-3:])
    check(row()['address'] == '127.0.0.3:%d' % P5, 'taken anyway: %r' % row()['address'])
    other.stop()
    check(announce(h, raw)[0] == 401, 'the same nonce again')

    print('the notice: the gateway moved - checked, taken, the answer signed back')
    gw.move(P6, host='127.0.0.4')
    check(wait_offline(), 'not offline')
    h, raw = gw.notice('127.0.0.4', P6)
    code, out = announce(h, raw)
    want = hmac.new(gw.key, ('zigmon-announce-resp\n%s\n%s' % (h['X-Gw-Nonce'], out.get('result'))).encode(),
                    hashlib.sha256).hexdigest()
    check(code == 202 and out.get('result') == 'checking' and out.get('sig') == want, 'the answer: %s %r' % (code, out))
    check(until(lambda: row()['address'] == '127.0.0.4:%d' % P6, 10), 'not taken: %r' % row()['address'])
    check(row()['address_how'] == 'announced' and until(online, 8), 'how: %r' % row().get('address_how'))
    check(any('address changed from 127.0.0.3:%d to 127.0.0.4:%d (checked: same certificate and key) - as the gateway announced'
              % (P5, P6) in e for e in events()), 'the event: %r' % events()[-3:])
    h, raw = gw.notice('127.0.0.4', P6, why='boot')
    code, out = announce(h, raw)
    check(code == 200 and out.get('result') == 'same', 'where it is already: %s %r' % (code, out))

    print('the notice: rate-limited, per gateway and for all')
    d.ESP_ANNOUNCE_GAP_S = 30
    d._esp_rt_of(GWID)['announce_at'] = 0
    codes = [announce(*gw.notice('127.0.0.4', P6))[0] for _ in range(2)]
    check(codes == [200, 429], 'one per gateway per 30 s: %r' % codes)
    d.ESP_ANNOUNCE_GAP_S = 0
    d.ESP_ANNOUNCE_MOST = (3, 60)
    d._esp_ann_hits.clear()
    got = [announce(*gw.notice('127.0.0.4', P6)) for _ in range(4)]
    check([c for c, _o in got] == [200, 200, 200, 429] and 'too many' in got[3][1].get('error', ''),
          'for all: %r' % [c for c, _o in got])
    d.ESP_ANNOUNCE_MOST = (30, 60)
    d.ESP_ANNOUNCE_GAP_S = 0
    d._esp_ann_hits.clear()

    # ---- 4. through the relay, and the page ---------------------------------------------------------
    print('the relay and the page')
    web = W / 'web'
    shutil.copytree(str(HERE / 'web'), str(web))
    tx = (web / 'zigmon-api.php').read_text()
    tx = tx.replace("const ZIGMON_PORT  = 9849;", "const ZIGMON_PORT  = %d;" % API_PORT)
    tx = tx.replace("const ZIGMON_TOKEN = '/run/zigmon/api-token';", "const ZIGMON_TOKEN = '%s';" % (W / 'token'))
    (web / 'zigmon-api.php').write_text(tx)
    (W / 'token').write_text(d.token)
    php = subprocess.Popen(['php', '-S', '127.0.0.1:%d' % PHP_PORT, '-t', str(web)], cwd=str(web),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                           env=dict(os.environ, PHP_CLI_SERVER_WORKERS='4'))
    until(lambda: socket.create_connection(('127.0.0.1', PHP_PORT), 0.2).close() or True, 10)
    time.sleep(0.5)

    def via_php(h, raw):
        req = urllib.request.Request('http://127.0.0.1:%d/index.php?api=esp-announce' % PHP_PORT, data=raw,
                                     headers=dict(h, **{'Content-Type': 'application/json'}), method='POST')
        try:
            with urllib.request.urlopen(req, timeout=20) as r:
                return r.status, json.loads(r.read() or b'{}')
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read() or b'{}')
    gw.move(P7, host='127.0.0.4')
    h, raw = gw.notice('127.0.0.4', P7)
    code, out = via_php(h, raw)
    check(code == 202 and out.get('result') == 'checking', 'through the relay: %s %r' % (code, out))
    check(until(lambda: row()['address'] == '127.0.0.4:%d' % P7, 10), 'not taken through the relay: %r' % row()['address'])
    h, raw = gw.notice('127.0.0.4', P7, key=b'y' * 32)
    check(via_php(h, raw)[0] == 401, 'a wrong signature through the relay')
    check(via_php(h, b'\x01' + raw)[0] == 400, 'a body that is not plain through the relay')
    check(until(online, 8), 'online before the page')

    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if os.environ.get('NO_PAGE'):
        print('  (the page left out: NO_PAGE)')
    elif not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        wm_web = W / 'gwweb'
        subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(wm_web)], check=True,
                       stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
        wm = subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(WEBMOCK_PORT), 'app'],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                              env=dict(os.environ, WEB_DIR=str(wm_web)))
        until(lambda: socket.create_connection(('127.0.0.1', WEBMOCK_PORT), 0.2).close() or True, 10)
        try:
            shots = os.environ.get('SHOTS') or str(W / 'shots')
            cfg = {'base': 'http://127.0.0.1:%d' % PHP_PORT, 'gw': GWID, 'shots': shots, 'other': '127.0.0.1:%d' % P3,
                   'new_host': '127.0.0.4', 'new_port': P8, 'webmock': 'http://127.0.0.1:%d' % WEBMOCK_PORT}
            other.move(P3, host='127.0.0.1')
            gw.move(P8, host='127.0.0.4')        # its address changed: the page tells ZIGMon the new one by hand
            got = subprocess.run(['node', str(HERE / 'test' / 'review562_esp_address_ui.js')], capture_output=True, text=True,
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
            check(res.get('checked', 0) >= 12, 'the page checked too little: %r' % res.get('checked'))
            check(row()['address'] == '127.0.0.4:%d' % P8 and row()['address_how'] == 'manual',
                  'the page\'s change not kept: %r' % {k: row().get(k) for k in ('address', 'address_how')})
        finally:
            wm.terminate()
    php.terminate()

    # ---- 5. nothing secret anywhere ----------------------------------------------------------------
    print('no secret anywhere')
    texts = {'the log': '\n'.join(LOG), 'the events': '\n'.join(events()), 'the answers': '\n'.join(ANSWERS),
             'the view': json.dumps(call('/api/esp', session=S)[1]), 'the status': json.dumps(d.status())}
    for name, text in texts.items():
        check(KEY and KEY not in text, 'the device key in %s' % name)
        check(KEY[-12:] not in text, 'a piece of the device key in %s' % name)
finally:
    for g_ in (gw, other):
        try:
            if g_ is not None:
                g_.close()
        except Exception:                                   # noqa: BLE001
            pass
    try:
        d.store.flush(5)
    except Exception:                                       # noqa: BLE001
        pass

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
