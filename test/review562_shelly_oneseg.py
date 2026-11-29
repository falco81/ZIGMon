#!/usr/bin/env python3
"""5.62: what a Shelly Power Strip Gen4 (firmware 2.2.0, digest on, HTTP, Connection: close) showed
when measured by itself - each as a check that fails on 5.61.

1. A request's head and body go to the socket in ONE send(). http.client writes them in two, two TCP
   segments; the box ACKs the head and drops the body, and Linux sends it again 250-700 ms later.
   Counted by the sends each connection makes, over HTTP and over HTTPS.
2. "Too many requests" to a request that carried no digest the box has taken is not the box
   overloaded (it answers unsigned requests 401 and 429 by turns): no two minutes of one thing at a
   time, the challenge asked for again a moment later. A 429 to a signed request is still taken as
   the box's load.
3. The ladder of a Switch.Set: the first wait 1.5 s at least, all of them within plug_timeout (5 s
   and 3 s); a Toggle is still asked once.
4. The box's one challenge, shared: a request that went unsigned and comes back 401 with the nonce
   already held keeps counting nc on, never back at 1 under a request signed meanwhile.
5. A scene's commands to one box take their places at the box in the order the scene lists them,
   even when the first one is slow to get there; another box in the same scene is not held up.

    python3 test/review562_shelly_oneseg.py
    ZIGMON_SRC=/path/to/old python3 test/review562_shelly_oneseg.py     # against another zigmon.py
"""
import hashlib
import http.client
import json
import os
import re
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
SRC = os.environ.get('ZIGMON_SRC') or str(HERE)
sys.path.insert(0, SRC)
sys.argv = ['zigmon']
import zigmon                                            # noqa: E402

W = Path(tempfile.mkdtemp(prefix='zigmon-oneseg-'))
PASSWORD = 'oneseg-test-pass'
REALM = 'shellypstripg4-test'
bad = []


def check(ok, what):
    print(('  ok      ' if ok else '  FAILED  ') + what)
    if not ok:
        bad.append(what)


# ---- a box that closes every connection, with SHA-256 digest -------------------------------
class Box(BaseHTTPRequestHandler):
    """HTTP/1.0 answers with Connection: close, as the strip sends them. self.server.box holds what
    this box does: 'unsigned' = 'alt429' (429 and 401 by turns, 429 first) or '401';
    'slow_first_unsigned' (s) holds back the answer to the first unsigned request; 'signed_429' how
    many signed requests are answered 429 before the box takes them."""
    protocol_version = 'HTTP/1.0'

    def log_message(self, *a):
        pass

    def reply(self, status, body=b'', head=()):
        self.send_response(status)
        for k, v in head:
            self.send_header(k, v)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Connection', 'close')
        self.end_headers()
        self.wfile.write(body)

    def challenge(self):
        self.reply(401, b'', [('WWW-Authenticate', 'Digest qop="auth", realm="%s", nonce="%s", algorithm=SHA-256'
                               % (REALM, self.server.box['nonce']))])

    def do_POST(self):
        box = self.server.box
        raw = self.rfile.read(int(self.headers.get('Content-Length') or 0))
        req = json.loads(raw or b'{}')
        auth = self.headers.get('Authorization', '')
        with box['lock']:
            box['requests'].append((time.monotonic(), bool(auth), req.get('method')))
        if box.get('password'):
            if not auth:
                with box['lock']:
                    box['unsigned_n'] += 1
                    n = box['unsigned_n']
                if n == 1 and box.get('slow_first_unsigned'):
                    time.sleep(box['slow_first_unsigned'])
                if box.get('unsigned') == 'alt429' and n % 2 == 1:
                    self.reply(429, b'{"code":429}')
                    return
                self.challenge()
                return
            f = dict(re.findall(r'(\w+)="?([^",]+)"?', auth))
            ha1 = hashlib.sha256(('admin:%s:%s' % (REALM, box['password'])).encode()).hexdigest()
            ha2 = hashlib.sha256(b'POST:/rpc').hexdigest()
            want = hashlib.sha256(('%s:%s:%s:%s:auth:%s' % (ha1, f.get('nonce'), f.get('nc'), f.get('cnonce'),
                                                             ha2)).encode()).hexdigest()
            nc = int(f.get('nc') or '0', 16)
            with box['lock']:
                fresh = nc > box['max_nc'].get(f.get('nonce'), 0)
                if fresh:
                    box['max_nc'][f.get('nonce')] = nc
            if f.get('response') != want or f.get('nonce') != box['nonce'] or not fresh:
                with box['lock']:
                    box['rejected'] += 1
                self.challenge()
                return
            with box['lock']:
                if box.get('signed_429', 0) > 0:
                    box['signed_429'] -= 1
                    self.reply(429, b'{"code":429}')
                    return
        method, params = req.get('method'), req.get('params') or {}
        with box['lock']:
            if method in ('Switch.Set', 'Switch.Toggle'):
                box['sets'].append((time.monotonic(), int(params.get('id') or 0), self.server.server_address[1]))
        result = {'was_on': False} if method in ('Switch.Set', 'Switch.Toggle') else \
            {'id': int(params.get('id') or 0), 'output': False, 'apower': 0.0}
        self.reply(200, json.dumps({'id': req.get('id'), 'src': 'box', 'result': result}).encode())


def start_box(password='', tls_ctx=None, **kw):
    srv = ThreadingHTTPServer(('127.0.0.1', 0), Box)
    srv.daemon_threads = True
    if tls_ctx is not None:
        srv.socket = tls_ctx.wrap_socket(srv.socket, server_side=True)
    srv.box = {'lock': threading.Lock(), 'password': password, 'nonce': 'n%x' % int(time.time() * 1000),
               'requests': [], 'unsigned_n': 0, 'max_nc': {}, 'rejected': 0, 'sets': []}
    srv.box.update(kw)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv, '127.0.0.1:%d' % srv.server_address[1]


zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'api_port': 0, 'token_file': str(W / 'api-token'),
                      'pin': '1234', 'plugs': [], 'sensors': [], 'mqtt_host': '', 'log_file': str(W / 'z.log'),
                      'state_dir': str(W / 'state'), 'log_to_journal': False, 'weather': False,
                      'plug_timeout': 5.0, 'binding_debounce_ms': 0, 'plug_keepalive_s': 0})
(W / 'state').mkdir()
zigmon.open_log()

# ---- 1. one send() a request ----------------------------------------------------------------
SENDS = {}
_real_send = http.client.HTTPConnection.send


def counted_send(self, data):
    SENDS.setdefault(id(self), [self, 0])[1] += 1
    return _real_send(self, data)


http.client.HTTPConnection.send = counted_send


def sends_per_request(rpc, calls):
    SENDS.clear()
    for _ in range(calls):
        rpc.set_output(True)
        rpc.switch_status()
    return sorted({n for _conn, n in SENDS.values()}), len(SENDS)


print('1. a request in one send()')
srv1, host1 = start_box(PASSWORD)
rpc = zigmon.ShellyRPC(host1, PASSWORD, label='strip')
per, conns = sends_per_request(rpc, 3)
check(conns >= 6 and per == [1], 'over HTTP every request goes in one send() (sends per connection: %s, %d '
      'connections) - 5.61 wrote the head and the body in two, two TCP segments' % (per, conns))

cert, key = W / 'box.crt', W / 'box.key'
made = subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2', '-subj',
                       '/CN=127.0.0.1', '-keyout', str(key), '-out', str(cert)],
                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0 if shutil.which('openssl') \
    else False
if made:
    sctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    sctx.load_cert_chain(str(cert), str(key))
    srv1s, host1s = start_box(PASSWORD, tls_ctx=sctx)
    rpcs = zigmon.ShellyRPC('https://' + host1s, PASSWORD, label='strip over HTTPS')
    per, conns = sends_per_request(rpcs, 2)
    check(conns >= 4 and per == [1], 'over HTTPS every request goes in one send() (sends per connection: %s)'
          % (per,))
else:
    print('  skipped HTTPS: no openssl here to make a certificate')
check(isinstance(zigmon.ShellyRPC(host1, PASSWORD).open_connection(), zigmon.ShellyHTTP)
      if hasattr(zigmon, 'ShellyHTTP') else False,
      'the connection for the websocket, the backups and the warm spares is the one-send kind too')
src = Path(SRC, 'zigmon.py').read_text()
warm = src[src.index('    def _warm_round('):src.index('    def _warm_tls(')]
check('http.client.HTTPConnection(' not in warm, 'a warm spare is opened as the one-send kind')
http.client.HTTPConnection.send = _real_send

# ---- 2. 429 to an unsigned request ------------------------------------------------------------
print('2. "too many requests" before the box knows who is asking')


def crowded(host):
    return zigmon.ShellyRPC._crowded.get(host, 0) > time.time()


srv2, host2 = start_box(PASSWORD, unsigned='alt429')
rpc2 = zigmon.ShellyRPC(host2, PASSWORD, label='strip')
zigmon.ShellyRPC._challenges.pop(host2, None)
t0 = time.monotonic()
try:
    rpc2.set_output(True)
    ok = True
except zigmon.PlugError as e:
    ok = str(e)
took = time.monotonic() - t0
check(ok is True, 'a Switch.Set answered 429 unsigned gets through (%s)' % ok)
check(not crowded(host2), 'and the box is NOT put into two minutes of one thing at a time (5.61 did)')
check(0.9 <= took <= 3.0, 'the challenge asked again a moment later (%.2f s)' % took)
check(zigmon.ShellyRPC._challenges.get(host2) is not None, 'the challenge it got is kept')

srv2b, host2b = start_box(PASSWORD, unsigned='alt429')
rpc2b = zigmon.ShellyRPC(host2b, PASSWORD, label='strip')
zigmon.ShellyRPC._challenges.pop(host2b, None)
try:
    rpc2b.switch_status()
    ok = True
except zigmon.PlugError as e:
    ok = str(e)
check(ok is True and not crowded(host2b), 'a reading answered 429 unsigned: through, and no slow mode (%s)' % ok)

srv2.box['signed_429'] = 1                 # the challenge is held now: this 429 is the box's load
try:
    rpc2.set_output(False)
    ok = True
except zigmon.PlugError as e:
    ok = str(e)
check(ok is True and crowded(host2), 'a 429 to a SIGNED request is still the box saying it is busy: retried, '
      'and one thing at a time for a while, as before (%s, crowded %s)' % (ok, crowded(host2)))

# ---- 3. the ladder ------------------------------------------------------------------------------
print('3. the ladder of a Switch.Set')


def ladder_of(timeout, call):
    zigmon.CONFIG['plug_timeout'] = timeout
    r = zigmon.ShellyRPC('127.0.0.1:9', PASSWORD, label='gone')
    waits = []

    def lost(body, auth=None):
        waits.append(r.timeout)
        raise zigmon.PlugError('cannot reach gone (timed out)')
    r._post = lost
    try:
        call(r)
    except zigmon.PlugError:
        pass
    return waits


for t in (5.0, 3.0):
    w = ladder_of(t, lambda r: r.set_output(True))
    check(bool(w) and w[0] >= 1.5 and sum(w) <= t + 1e-6 and len(w) >= 2,
          'plug_timeout %.0f: the waits %s - the first 1.5 s at least, %.1f s in all, asked %d times'
          % (t, w, sum(w), len(w)))
w = ladder_of(5.0, lambda r: r.toggle_output())
check(len(w) == 1, 'a Toggle is asked once (%s)' % w)
zigmon.CONFIG['plug_timeout'] = 5.0

# ---- 4. one challenge per box, its nc counting on --------------------------------------------
print('4. the box\'s one challenge, shared')
srv4, host4 = start_box(PASSWORD, slow_first_unsigned=0.5)
zigmon.ShellyRPC._challenges.pop(host4, None)
poll_said = {}


def slow_poll():
    try:
        zigmon.ShellyRPC(host4, PASSWORD, label='strip').switch_status()
        poll_said['ok'] = True
    except zigmon.PlugError as e:
        poll_said['ok'] = str(e)


tp = threading.Thread(target=slow_poll)
tp.start()
time.sleep(0.1)                     # the poll's unsigned request is out, its 401 held back by the box
said = []
for on in (True, False, True):
    try:
        zigmon.ShellyRPC(host4, PASSWORD, label='strip').set_output(on)     # a press overtakes the poll
        said.append(True)
    except zigmon.PlugError as e:
        said.append(str(e))
first = zigmon.ShellyRPC._challenges.get(host4)
tp.join(10)
check(said == [True] * 3, 'three presses while the poll waits: all answered (%s)' % said)
check(poll_said.get('ok') is True, 'the poll whose 401 came last is answered too, with the next nc - 5.61 '
      'started the count at 1 again, was refused and said "rejected the password" (%s)' % poll_said.get('ok'))
check(srv4.box['rejected'] == 0, 'the box refused no signed request (%d)' % srv4.box['rejected'])
check(zigmon.ShellyRPC._challenges.get(host4) is first and first is not None,
      'the challenge is the same one, kept on success')
ncs = sorted(srv4.box['max_nc'].values())
check(ncs == [4], 'one nonce, its nc counted to 4 across the clients (%s)' % ncs)

# ---- 5. a scene's order at one box ----------------------------------------------------------
print('5. a scene\'s sockets on one box, in the order written')
srvA, hostA = start_box('')
srvB, hostB = start_box('')
d = zigmon.Daemon()
plugs = [{'name': 'Strip-%d' % i, 'host': hostA, 'switch_id': i, 'kind': 'plug', 'host_state': 'enabled'}
         for i in range(4)]
plugs.append({'name': 'Lamp-B', 'host': hostB, 'switch_id': 0, 'kind': 'plug', 'host_state': 'enabled'})
d.store.set_meta('managed', json.dumps({'plugs': plugs, 'sensors': []}))
d.reload_devices()
d.connected = False
targets = ['Strip-0', 'Strip-1', 'Strip-2', 'Strip-3', 'Lamp-B']
d.store.set_meta('scenes', json.dumps([{'id': 'sc-on', 'name': 'On', 'enabled': True,
                                        'actions': [{'target': t, 'do': 'on'} for t in targets]},
                                       {'id': 'sc-off', 'name': 'Off', 'enabled': True,
                                        'actions': [{'target': t, 'do': 'off'} for t in targets]}]))
_real_already = d._plug_already


def slow_first(p, on, origin):
    if p.name == 'Strip-0':
        time.sleep(0.08)            # the first socket's thread is slow to reach the box
    return False


d._plug_already = slow_first
orders, parallel = [], []
for n, sc in enumerate(('sc-on', 'sc-off', 'sc-on')):
    srvA.box['sets'][:] = []
    srvB.box['sets'][:] = []
    ok, msg = d.run_scene(sc, 'the test')
    deadline = time.monotonic() + 10
    while (len(srvA.box['sets']) < 4 or len(srvB.box['sets']) < 1) and time.monotonic() < deadline:
        time.sleep(0.01)
    orders.append([sid for _t, sid, _p in srvA.box['sets']])
    a0 = next((t for t, sid, _p in srvA.box['sets'] if sid == 0), None)
    b0 = srvB.box['sets'][0][0] if srvB.box['sets'] else None
    parallel.append(a0 is not None and b0 is not None and b0 < a0)
    time.sleep(0.3)
check(all(o == [0, 1, 2, 3] for o in orders), 'the strip\'s four sockets reach it in the scene\'s order every '
      'time, the slow first one waited for (%s) - 5.61 let the second overtake it' % orders)
check(all(parallel), 'the other box in the scene is not held up behind the strip (%s)' % parallel)
d._plug_already = _real_already

shutil.rmtree(str(W), ignore_errors=True)
if bad:
    print('%d check(s) failed' % len(bad))
    os._exit(1)
print('all review562_shelly_oneseg checks passed')
os._exit(0)
