#!/usr/bin/env python3
"""A fake Samsung TV (Tizen, 2016 and later) for the tests and the screenshots: what ZIGMon talks to.

  * HTTP on `http_port` (8001 on a real TV): GET /api/v2/ - its name, model, wifiMac, PowerState and
    TokenAuthSupport; GET /api/v2/applications/<id> - whether that app runs and is in front; POST of
    the same starts it.
  * A websocket over TLS on `ws_port` (8002), on its own self-signed certificate:
    /api/v2/channels/samsung.remote.control?name=<base64>&token=<token>. A client with the token it
    gave is let in at once; any other makes the TV "ask" (`prompt`: allow after `prompt_s`, deny, or
    ignore), and allowed it is given a new token in ms.channel.connect. It takes ms.remote.control
    (Click, Press, Release, SendInputString) and ms.channel.emit (ed.apps.launch, ed.installedApp.get).
    KEY_POWER puts it in standby (or off, `standby_answers` False) and closes the websockets.
  * A UDP listener on `wol_port`: a magic packet for its MAC wakes it (after `wake_s`).

What the tests turn: power, prompt, new_cert() (another certificate: a "changed" TV), drop() (every
websocket closed, as a TV whose network blinked), the lists of what it was sent (keys, launched,
texts, wol, connects). Every name and number here is made up.
"""
import base64
import hashlib
import json
import os
import secrets
import socket
import ssl
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit, unquote

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mockesp import make_cert                                # noqa: E402

GUID = '258EAFA5-E914-47DA-95CA-C5AB0DC85B11'
APPS = [{'appId': '3201907018807', 'name': 'Netflix', 'app_type': 2},
        {'appId': '111299001912', 'name': 'YouTube', 'app_type': 2},
        {'appId': '3201910019365', 'name': 'Prime Video', 'app_type': 2},
        {'appId': '3201901017640', 'name': 'Disney+', 'app_type': 2},
        {'appId': '3201606009684', 'name': 'Spotify - Music and Podcasts', 'app_type': 2},
        {'appId': 'org.tizen.browser', 'name': 'Internet', 'app_type': 4},
        {'appId': '3201512006963', 'name': 'Plex', 'app_type': 2},
        {'appId': '3202010022079', 'name': 'O2 TV', 'app_type': 2}]


def ws_frame(text, op=0x1):
    data = text.encode('utf-8') if isinstance(text, str) else text
    n = len(data)
    head = bytes([0x80 | op]) + (bytes([n]) if n < 126 else bytes([126]) + n.to_bytes(2, 'big') if n < 65536
                                  else bytes([127]) + n.to_bytes(8, 'big'))
    return head + data


class Client(object):
    def __init__(self, tv, sock, name, token):
        self.tv, self.sock, self.name, self.token = tv, sock, name, token
        self.lock = threading.Lock()
        self.open = True
        self.admitted = False

    def send(self, obj):
        with self.lock:
            if not self.open:
                return
            try:
                self.sock.sendall(ws_frame(json.dumps(obj)))
            except OSError:
                self.open = False

    def close(self):
        """The close frame, then the socket shut - and closed by the thread that reads it (closed
        here, its number could go to another connection while that thread still reads it)."""
        with self.lock:
            if not self.open:
                return
            self.open = False
            try:
                self.sock.sendall(ws_frame(b'\x03\xe8', 0x8))
            except (OSError, ValueError):
                pass
        try:
            socket.socket.shutdown(self.sock, socket.SHUT_RDWR)
        except (OSError, ValueError):
            pass

    def frames(self):
        buf = b''

        def need(k):
            nonlocal buf
            while len(buf) < k:
                chunk = self.sock.recv(65536)
                if not chunk:
                    raise ConnectionError()
                buf += chunk
            out, buf = buf[:k], buf[k:]
            return out
        while self.open:
            b1, b2 = need(2)
            n = b2 & 0x7F
            if n == 126:
                n = int.from_bytes(need(2), 'big')
            elif n == 127:
                n = int.from_bytes(need(8), 'big')
            mask = need(4) if b2 & 0x80 else b'\0\0\0\0'
            if not b2 & 0x80:
                self.tv.unmasked += 1               # a client must mask: counted, for the test
            data = bytes(b ^ mask[i % 4] for i, b in enumerate(need(n)))
            op = b1 & 0x0F
            if op == 0x8:
                return
            if op == 0x9:
                continue
            if op == 0x1:
                yield data.decode('utf-8', 'replace')


class FakeTV(object):
    def __init__(self, ws_port, http_port, wol_port, host='127.0.0.1', mac='a4:30:7a:5e:91:c2',
                 name='[TV] Samsung Q80 Series (55)', model='QE55Q80TATXXH'):
        self.ws_port, self.http_port, self.wol_port, self.host = ws_port, http_port, wol_port, host
        self.mac, self.name, self.model = mac, name, model
        self.dir = tempfile.mkdtemp(prefix='fake-tv-')
        self.lock = threading.RLock()
        self.power = 'on'                 # on, standby, off
        self.standby_answers = True       # in standby: :8001 says PowerState standby (else it is silent)
        self.prompt = 'allow'             # allow, deny, ignore
        self.prompt_s = 0.4
        self.wake_s = 0.3
        self.token_support = True
        self.tokens = set()
        self.clients = []
        self.keys, self.presses, self.launched, self.texts, self.wol, self.connects = [], [], [], [], [], []
        self.asked = 0                    # how many times the TV showed its Allow prompt
        self.unmasked = 0
        self.front = None                 # the app in front
        self.apps = [dict(a) for a in APPS]
        self.list_apps = True
        self.servers = []
        self.new_cert()

    # -- the certificate --
    def new_cert(self):
        where = tempfile.mkdtemp(dir=self.dir)
        self.cert, self.keyfile, self.fingerprint = make_cert(where, cn='Samsung TV %s' % secrets.token_hex(3))

    # -- power --
    def set_power(self, power):
        with self.lock:
            self.power = power
            if power != 'on':
                self.front = None
                for c in list(self.clients):
                    c.close()
                self.clients = []

    def drop(self):
        """Every websocket closed, the TV still on (its network blinked)."""
        with self.lock:
            for c in list(self.clients):
                c.close()
            self.clients = []

    # -- start, stop --
    def start(self):
        tv = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'

            def log_message(self, *a):
                pass

            def answer(self, code, obj):
                body = json.dumps(obj).encode('utf-8')
                self.send_response(code)
                self.send_header('Content-Type', 'application/json')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def gone(self):
                # off: as if nothing were there - the connection dropped without a word
                self.close_connection = True
                try:
                    self.connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass

            def do_GET(self):
                p = urlsplit(self.path).path
                if tv.power == 'off' or (tv.power == 'standby' and not tv.standby_answers):
                    return self.gone()
                if p in ('/api/v2/', '/api/v2'):
                    return self.answer(200, tv.info())
                if p.startswith('/api/v2/applications/'):
                    aid = unquote(p.rsplit('/', 1)[1])
                    a = next((x for x in tv.apps if x['appId'] == aid), None)
                    if a is None:
                        return self.answer(404, {'code': 404, 'message': 'Not found'})
                    return self.answer(200, {'id': aid, 'name': a['name'], 'running': tv.front == aid,
                                             'visible': tv.front == aid and tv.power == 'on', 'version': '1.0'})
                return self.answer(404, {'code': 404})

            def do_POST(self):
                p = urlsplit(self.path).path
                if tv.power != 'on':
                    return self.gone()
                if p.startswith('/api/v2/applications/'):
                    aid = unquote(p.rsplit('/', 1)[1])
                    if not any(x['appId'] == aid for x in tv.apps):
                        return self.answer(404, {'code': 404})
                    tv.front = aid
                    tv.launched.append(('http', aid))
                    return self.answer(200, {'ok': True})
                return self.answer(404, {'code': 404})

        class Server(ThreadingHTTPServer):
            daemon_threads = True
            allow_reuse_address = True

            def handle_error(self, request, client_address):
                pass
        srv = Server((self.host, self.http_port), Handler)
        threading.Thread(target=srv.serve_forever, kwargs={'poll_interval': 0.1}, daemon=True).start()
        self.http = srv
        self._ws_listen()
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        u.bind((self.host, self.wol_port))
        self.udp = u
        threading.Thread(target=self._wol_loop, daemon=True).start()
        return self

    def _ws_listen(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((self.host, self.ws_port))
        s.listen(16)
        self.ws_sock = s
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(self.cert, self.keyfile)
        threading.Thread(target=self._ws_accept, args=(s, ctx), daemon=True).start()

    def restart_ws(self):
        """The websocket server again - on the certificate it has now (after new_cert)."""
        self._close_listener(self.ws_sock)
        self.drop()
        time.sleep(0.1)
        self._ws_listen()

    def stop(self):
        self.http.shutdown()
        self.http.server_close()
        for x in (self.ws_sock, self.udp):
            self._close_listener(x)
        self.drop()

    @staticmethod
    def _close_listener(x):
        # shut first: that wakes the thread waiting in accept() or recvfrom() on it, which a close
        # alone does not - and the number is not handed on while that thread still waits on it
        try:
            x.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        time.sleep(0.05)
        try:
            x.close()
        except OSError:
            pass

    # -- what it says of itself --
    def info(self):
        return {'device': {'FrameTVSupport': 'false', 'GamePadSupport': 'true', 'ImeSyncedSupport': 'true',
                           'OS': 'Tizen', 'PowerState': self.power if self.power != 'off' else 'standby',
                           'TokenAuthSupport': 'true' if self.token_support else 'false', 'VoiceSupport': 'true',
                           'countryCode': 'CZ', 'description': 'Samsung DTV RCR', 'developerIP': '0.0.0.0',
                           'developerMode': '0', 'duid': 'uuid:5d2a0f41-7e3c-4c2c-9d1e-1f2b3c4d5e6f',
                           'firmwareVersion': 'Unknown', 'id': 'uuid:5d2a0f41-7e3c-4c2c-9d1e-1f2b3c4d5e6f',
                           'ip': self.host, 'model': '20_TIZEN_6.0', 'modelName': self.model, 'name': self.name,
                           'networkType': 'wired', 'resolution': '3840x2160', 'smartHubAgreement': 'true',
                           'type': 'Samsung SmartTV', 'udn': 'uuid:5d2a0f41-7e3c-4c2c-9d1e-1f2b3c4d5e6f',
                           'wifiMac': self.mac.upper()},
                'id': 'uuid:5d2a0f41-7e3c-4c2c-9d1e-1f2b3c4d5e6f', 'isSupport': '{}', 'name': self.name,
                'remote': '1.0', 'type': 'Samsung SmartTV', 'uri': 'http://%s:%d/api/v2/' % (self.host, self.http_port),
                'version': '2.0.25'}

    # -- Wake-on-LAN --
    def _wol_loop(self):
        want = b'\xff' * 6 + bytes.fromhex(self.mac.replace(':', '')) * 16
        while True:
            try:
                data, _a = self.udp.recvfrom(2048)
            except OSError:
                return
            ok = data == want
            self.wol.append(ok)
            if ok and self.power != 'on':
                t = threading.Timer(self.wake_s, self.set_power, args=('on',))
                t.daemon = True
                t.start()

    # -- the websocket --
    def _ws_accept(self, s, ctx):
        while True:
            try:
                raw, _a = s.accept()
            except OSError:
                return
            threading.Thread(target=self._ws_client, args=(raw, ctx), daemon=True).start()

    def _ws_client(self, raw, ctx):
        try:
            raw.settimeout(10)
            sock = ctx.wrap_socket(raw, server_side=True)
        except (ssl.SSLError, OSError):
            raw.close()
            return
        try:
            head = b''
            while b'\r\n\r\n' not in head:
                chunk = sock.recv(4096)
                if not chunk:
                    sock.close()
                    return
                head += chunk
            lines = head.split(b'\r\n\r\n', 1)[0].decode('latin-1').split('\r\n')
            path = lines[0].split(' ')[1]
            key = next((l.split(':', 1)[1].strip() for l in lines if l.lower().startswith('sec-websocket-key:')), '')
            if self.power != 'on' or not path.startswith('/api/v2/channels/samsung.remote.control'):
                sock.sendall(b'HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n')
                sock.close()
                return
            q = parse_qs(urlsplit(path).query)
            name = base64.b64decode((q.get('name') or [''])[0] or b'').decode('utf-8', 'replace')
            token = (q.get('token') or [''])[0]
            acc = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
            sock.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                          'Sec-WebSocket-Accept: %s\r\n\r\n' % acc).encode())
            sock.settimeout(None)
        except (OSError, IndexError, ValueError):
            try:
                sock.close()
            except OSError:
                pass
            return
        c = Client(self, sock, name, token)
        with self.lock:
            self.clients.append(c)
            self.connects.append({'name': name, 'token': token})
        threading.Thread(target=self._admit, args=(c,), daemon=True).start()
        try:
            for text in c.frames():
                try:
                    msg = json.loads(text)
                except ValueError:
                    continue
                self._on(c, msg)
        except (OSError, ConnectionError):
            pass
        finally:
            c.open = False
            with self.lock:
                if c in self.clients:
                    self.clients.remove(c)
            try:
                sock.close()
            except OSError:
                pass

    def _admit(self, c):
        if self.token_support and c.token and c.token in self.tokens:
            c.admitted = True
            c.send({'event': 'ms.channel.connect', 'data': {'id': secrets.token_hex(8), 'token': c.token,
                                                             'clients': [{'attributes': {'name': c.name}}]}})
            return
        if not self.token_support:
            c.admitted = True
            c.send({'event': 'ms.channel.connect', 'data': {'id': secrets.token_hex(8), 'clients': []}})
            return
        self.asked += 1
        how = self.prompt
        if how == 'ignore':
            return
        time.sleep(self.prompt_s)
        if how == 'deny':
            c.send({'event': 'ms.channel.unauthorized'})
            time.sleep(0.1)
            c.close()
            return
        tok = '%08d' % secrets.randbelow(10 ** 8)
        self.tokens.add(tok)
        c.admitted = True
        c.send({'event': 'ms.channel.connect', 'data': {'id': secrets.token_hex(8), 'token': tok,
                                                         'clients': [{'attributes': {'name': c.name}}]}})

    def _on(self, c, msg):
        if not c.admitted:
            return                                  # nothing is taken before Allow
        method = msg.get('method')
        p = msg.get('params') or {}
        if method == 'ms.remote.control':
            kind = p.get('TypeOfRemote')
            if kind == 'SendRemoteKey':
                cmd, key = p.get('Cmd'), p.get('DataOfCmd')
                self.presses.append((cmd, key))
                if cmd in ('Click', 'Release'):
                    self.keys.append(key)
                if key == 'KEY_POWER' and cmd in ('Click', 'Release') and self.power == 'on':
                    threading.Timer(0.15, self.set_power, args=('standby' if self.standby_answers else 'off',)).start()
            elif kind == 'SendInputString':
                try:
                    self.texts.append(base64.b64decode(p.get('Cmd') or '').decode('utf-8'))
                except ValueError:
                    pass
        elif method == 'ms.channel.emit':
            ev = p.get('event')
            if ev == 'ed.apps.launch':
                aid = (p.get('data') or {}).get('appId')
                if any(x['appId'] == aid for x in self.apps):
                    self.front = aid
                    self.launched.append(('ws', aid, (p.get('data') or {}).get('action_type')))
            elif ev == 'ed.installedApp.get' and self.list_apps:
                c.send({'event': 'ed.installedApp.get', 'from': 'host',
                        'data': {'data': [dict(a, icon='/opt/share/webappservice/apps_icon/%s/icon.png' % a['appId'])
                                          for a in self.apps]}})


if __name__ == '__main__':
    tv = FakeTV(int(sys.argv[1]) if len(sys.argv) > 1 else 8002, int(sys.argv[2]) if len(sys.argv) > 2 else 8001,
                int(sys.argv[3]) if len(sys.argv) > 3 else 9).start()
    print('a fake Samsung TV: wss :%d, http :%d, WoL udp :%d, certificate %s' % (tv.ws_port, tv.http_port, tv.wol_port,
                                                                                tv.fingerprint[:16]))
    while True:
        time.sleep(3600)
