#!/usr/bin/env python3
"""A fake LG TV (webOS) for the tests and the screenshots: SSAP over its websocket, as the
community's documents describe it (LGWebOSRemote, aiowebostv, lgtv2).

  * wss on `port` (3001 on a real TV, its own self-signed certificate) and plain ws on
    `plain_port` (3000): JSON {type, id, uri, payload}. "hello" answered; "register" with a
    client-key it gave lets a client in at once, any other makes the TV "ask" (`prompt`: allow
    after `prompt_s`, deny, ignore) and allowed it hands back a new client-key. `reject_signed`:
    a newer firmware that refuses the signed manifest (the client must ask unsigned).
  * ssap:// requests and subscriptions: getPowerState, getForegroundAppInfo, audio/getVolume,
    volumeUp/Down, setVolume, setMute, tv/channelUp/Down, listLaunchPoints, system.launcher/launch,
    tv/getExternalInputList, tv/switchInput, createToast, insertText, system/turnOff,
    connectionmanager/getinfo, system/getSystemInfo, getPointerInputSocket.
  * The pointer socket it names (same port): "type:button\\nname:UP\\n\\n" lines.
  * UDP: Wake-on-LAN on `wol_port`; an SSDP responder on `ssdp_port` (its LOCATION a UPnP
    description served over HTTP on `http_port`).

What the tests turn: power, prompt, reject_signed, new_cert(), drop(); what it was sent (buttons,
launched, toasts, inputs_set, volume, texts, wol, connects, registers). Made up, every name.
"""
import json
import os
import secrets
import socket
import ssl
import sys
import tempfile
import threading
import time
import base64
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mockesp import make_cert                                # noqa: E402
from mocktv import Client, GUID                             # noqa: E402

APPS = [{'id': 'netflix', 'title': 'Netflix'}, {'id': 'youtube.leanback.v4', 'title': 'YouTube'},
        {'id': 'amazon', 'title': 'Prime Video'}, {'id': 'com.disney.disneyplus-prod', 'title': 'Disney+'},
        {'id': 'com.webos.app.livetv', 'title': 'Live TV'}, {'id': 'spotify-beehive', 'title': 'Spotify'},
        {'id': 'com.webos.app.browser', 'title': 'Web Browser'}, {'id': 'cz.o2.tv', 'title': 'O2 TV'}]
INPUTS = [{'id': 'HDMI_1', 'label': 'HDMI 1', 'appId': 'com.webos.app.hdmi1', 'connected': True},
          {'id': 'HDMI_2', 'label': 'PlayStation', 'appId': 'com.webos.app.hdmi2', 'connected': True},
          {'id': 'HDMI_3', 'label': 'HDMI 3', 'appId': 'com.webos.app.hdmi3', 'connected': False}]


class FakeLgTV(object):
    def __init__(self, port, plain_port, wol_port, ssdp_port=None, http_port=None, host='127.0.0.1',
                 mac='a8:23:fe:4c:7d:21', name='LG OLED55C3', model='OLED55C34LA'):
        self.port, self.plain_port, self.wol_port, self.host = port, plain_port, wol_port, host
        self.ssdp_port, self.http_port = ssdp_port, http_port
        self.mac, self.name, self.model = mac, name, model
        self.dir = tempfile.mkdtemp(prefix='fake-lg-')
        self.lock = threading.RLock()
        self.power = 'on'                 # on (Active), standby (closed to everybody)
        self.prompt = 'allow'             # allow, deny, ignore
        self.prompt_s = 0.4
        self.wake_s = 0.3
        self.reject_signed = False
        self.keys = set()
        self.clients = []
        self.subs = []                    # (client, id, uri)
        self.buttons, self.launched, self.toasts, self.inputs_set, self.texts, self.wol = [], [], [], [], [], []
        self.connects, self.registers, self.requests = [], [], []
        self.asked = 0
        self.front = 'com.webos.app.livetv'
        self.volume, self.muted = 12, False
        self.apps = [dict(a) for a in APPS]
        self.ptr_path = '/resources/%s/netinput.pointer.sock' % secrets.token_hex(8)
        self.new_cert()

    def new_cert(self):
        where = tempfile.mkdtemp(dir=self.dir)
        self.cert, self.keyfile, self.fingerprint = make_cert(where, cn='LG webOS TV %s' % secrets.token_hex(3))

    def set_power(self, power):
        with self.lock:
            self.power = power
            if power != 'on':
                self.drop()

    def drop(self):
        with self.lock:
            for c in list(self.clients):
                c.close()
            self.clients = []
            self.subs = []

    # -- start, stop --
    def start(self):
        self.listeners = []
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(self.cert, self.keyfile)
        self.ctx = ctx
        for port, secure in ((self.port, True), (self.plain_port, False)):
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            s.bind((self.host, port))
            s.listen(16)
            self.listeners.append(s)
            threading.Thread(target=self._accept, args=(s, secure), daemon=True).start()
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        u.bind((self.host, self.wol_port))
        self.udp = u
        threading.Thread(target=self._wol_loop, daemon=True).start()
        self.ssdp = self.http = None
        if self.ssdp_port and self.http_port:
            tv = self

            class Handler(BaseHTTPRequestHandler):
                def log_message(self, *a):
                    pass

                def do_GET(self):
                    body = ('<?xml version="1.0"?><root><device><deviceType>urn:schemas-upnp-org:device:Basic:1'
                            '</deviceType><friendlyName>%s</friendlyName><manufacturer>LG Electronics</manufacturer>'
                            '<modelName>%s</modelName><UDN>uuid:0b6e1a4c-5d2e-4f3a-8b7c-9d0e1f2a3b4c</UDN></device>'
                            '</root>' % (tv.name, tv.model)).encode()
                    self.send_response(200)
                    self.send_header('Content-Type', 'text/xml')
                    self.send_header('Content-Length', str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
            srv = ThreadingHTTPServer((self.host, self.http_port), Handler)
            srv.daemon_threads = True
            threading.Thread(target=srv.serve_forever, kwargs={'poll_interval': 0.1}, daemon=True).start()
            self.http = srv
            d = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            d.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            d.bind((self.host, self.ssdp_port))
            self.ssdp = d
            threading.Thread(target=self._ssdp_loop, daemon=True).start()
        return self

    def restart(self):
        """The websocket servers again - on the certificate it has now (after new_cert)."""
        for s in self.listeners:
            self._shut(s)
        self.drop()
        time.sleep(0.1)
        self.start_listeners_only()

    def start_listeners_only(self):
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(self.cert, self.keyfile)
        self.ctx = ctx
        self.listeners = []
        for port, secure in ((self.port, True), (self.plain_port, False)):
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            s.bind((self.host, port))
            s.listen(16)
            self.listeners.append(s)
            threading.Thread(target=self._accept, args=(s, secure), daemon=True).start()

    @staticmethod
    def _shut(x):
        try:
            x.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        time.sleep(0.05)
        try:
            x.close()
        except OSError:
            pass

    def stop(self):
        for x in self.listeners + [self.udp] + ([self.ssdp] if self.ssdp else []):
            self._shut(x)
        if self.http:
            self.http.shutdown()
            self.http.server_close()
        self.drop()

    # -- UDP --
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

    def _ssdp_loop(self):
        while True:
            try:
                data, addr = self.ssdp.recvfrom(4096)
            except OSError:
                return
            text = data.decode('latin-1')
            if 'M-SEARCH' not in text or 'webos-second-screen' not in text:
                continue
            ans = ('HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\nLOCATION: http://%s:%d/desc.xml\r\n'
                   'SERVER: WebOS/4.1.0 UPnP/1.0\r\nST: urn:lge-com:service:webos-second-screen:1\r\n'
                   'USN: uuid:0b6e1a4c::urn:lge-com:service:webos-second-screen:1\r\n\r\n' % (self.host, self.http_port))
            try:
                self.ssdp.sendto(ans.encode(), addr)
            except OSError:
                pass

    # -- the websockets --
    def _accept(self, s, secure):
        while True:
            try:
                raw, _a = s.accept()
            except OSError:
                return
            threading.Thread(target=self._client, args=(raw, secure), daemon=True).start()

    def _client(self, raw, secure):
        if self.power != 'on':
            raw.close()
            return
        try:
            raw.settimeout(10)
            sock = self.ctx.wrap_socket(raw, server_side=True) if secure else raw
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
            acc = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
            sock.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                          'Sec-WebSocket-Accept: %s\r\n\r\n' % acc).encode())
            sock.settimeout(None)
        except (OSError, IndexError, ValueError):
            try:
                raw.close()
            except OSError:
                pass
            return
        c = Client(self, sock, '', '')
        c.unmasked = 0
        c.pointer = path == self.ptr_path
        c.secure = secure
        with self.lock:
            self.clients.append(c)
            if not c.pointer:
                self.connects.append({'secure': secure})
        try:
            for text in c.frames():
                if c.pointer:
                    if True:
                        fields = dict(l.split(':', 1) for l in text.split('\n') if ':' in l)
                        if fields.get('type') == 'button':
                            self.buttons.append(fields.get('name'))
                    continue
                try:
                    msg = json.loads(text)
                except ValueError:
                    continue
                threading.Thread(target=self._on, args=(c, msg), daemon=True).start()
        except (OSError, ConnectionError):
            pass
        finally:
            c.open = False
            with self.lock:
                if c in self.clients:
                    self.clients.remove(c)
                self.subs = [x for x in self.subs if x[0] is not c]
            try:
                sock.close()
            except OSError:
                pass

    unmasked = 0

    def _push(self, uri):
        for c, mid, u in list(self.subs):
            if u == uri:
                c.send({'type': 'response', 'id': mid, 'payload': self._answer(uri, {})})

    def _answer(self, uri, pl):
        name = uri.replace('ssap://', '')
        if name == 'com.webos.service.tvpower/power/getPowerState':
            return {'returnValue': True, 'state': 'Active', 'processing': 'Request Power Off'}
        if name == 'com.webos.applicationManager/getForegroundAppInfo':
            return {'returnValue': True, 'appId': self.front or '', 'windowId': '', 'processId': ''}
        if name == 'audio/getVolume':
            return {'returnValue': True, 'volumeStatus': {'volume': self.volume, 'muteStatus': self.muted,
                                                          'soundOutput': 'tv_speaker'}}
        return None

    def _on(self, c, msg):
        typ, mid, uri = msg.get('type'), msg.get('id'), str(msg.get('uri') or '')
        pl = msg.get('payload') if isinstance(msg.get('payload'), dict) else {}
        if typ == 'hello':
            return c.send({'type': 'hello', 'id': mid, 'payload': {
                'protocolVersion': 1, 'deviceType': 'tv', 'deviceOS': 'webOS', 'deviceOSVersion': '4.1.0',
                'deviceOSReleaseVersion': '23.20.56', 'deviceUUID': '0b6e1a4c-5d2e-4f3a-8b7c-9d0e1f2a3b4c',
                'pairingTypes': ['PIN', 'PROMPT', 'COMBINED']}})
        if typ == 'register':
            signed = 'signatures' in (pl.get('manifest') or {})
            self.registers.append({'key': pl.get('client-key') or '', 'signed': signed})
            if signed and self.reject_signed:
                return c.send({'type': 'error', 'id': mid, 'error': '500 Application error', 'payload': {}})
            if pl.get('client-key') and pl['client-key'] in self.keys:
                c.admitted = True
                return c.send({'type': 'registered', 'id': mid, 'payload': {'client-key': pl['client-key']}})
            self.asked += 1
            c.send({'type': 'response', 'id': mid, 'payload': {'pairingType': 'PROMPT', 'returnValue': True}})
            if self.prompt == 'ignore':
                return
            time.sleep(self.prompt_s)
            if self.prompt == 'deny':
                return c.send({'type': 'error', 'id': mid, 'error': '403 User denied access', 'payload': {}})
            k = secrets.token_hex(16)
            self.keys.add(k)
            c.admitted = True
            return c.send({'type': 'registered', 'id': mid, 'payload': {'client-key': k}})
        if not c.admitted:
            return c.send({'type': 'error', 'id': mid, 'error': '401 insufficient permissions (not registered)',
                           'payload': {}})
        name = uri.replace('ssap://', '')
        self.requests.append(name)
        known = self._answer(uri, pl)
        if typ == 'subscribe' and known is not None:
            self.subs.append((c, mid, uri))
            return c.send({'type': 'response', 'id': mid, 'payload': dict(known, subscribed=True)})
        if known is not None:
            return c.send({'type': 'response', 'id': mid, 'payload': known})
        out = {'returnValue': True}
        if name == 'audio/volumeUp':
            self.volume = min(100, self.volume + 1)
            self._push('ssap://audio/getVolume')
        elif name == 'audio/volumeDown':
            self.volume = max(0, self.volume - 1)
            self._push('ssap://audio/getVolume')
        elif name == 'audio/setVolume':
            self.volume = int(pl.get('volume') or 0)
            self._push('ssap://audio/getVolume')
        elif name == 'audio/setMute':
            self.muted = bool(pl.get('mute'))
            self._push('ssap://audio/getVolume')
        elif name in ('tv/channelUp', 'tv/channelDown'):
            self.buttons.append(name)
        elif name == 'com.webos.applicationManager/listLaunchPoints':
            out['launchPoints'] = [dict(a, icon='http://x/%s.png' % a['id']) for a in self.apps]
        elif name == 'system.launcher/launch':
            if not any(a['id'] == pl.get('id') for a in self.apps):
                return c.send({'type': 'error', 'id': mid, 'error': '404 no such app', 'payload': {'returnValue': False}})
            self.front = pl['id']
            self.launched.append(pl['id'])
            self._push('ssap://com.webos.applicationManager/getForegroundAppInfo')
        elif name == 'tv/getExternalInputList':
            out['devices'] = [dict(i) for i in INPUTS]
        elif name == 'tv/switchInput':
            self.inputs_set.append(pl.get('inputId'))
        elif name == 'system.notifications/createToast':
            self.toasts.append(pl.get('message'))
        elif name == 'com.webos.service.ime/insertText':
            self.texts.append(pl.get('text'))
        elif name == 'system/turnOff':
            c.send({'type': 'response', 'id': mid, 'payload': out})
            threading.Timer(0.15, self.set_power, args=('standby',)).start()
            return
        elif name == 'com.webos.service.connectionmanager/getinfo':
            out.update(wiredInfo={'macAddress': self.mac}, wifiInfo={'macAddress': 'a8:23:fe:00:00:01'})
        elif name == 'system/getSystemInfo':
            out.update(modelName=self.model, features={'3d': False})
        elif name == 'com.webos.service.networkinput/getPointerInputSocket':
            out['socketPath'] = '%s://%s:%d%s' % ('wss' if c.secure else 'ws', self.host,
                                                  self.port if c.secure else self.plain_port, self.ptr_path)
        else:
            return c.send({'type': 'error', 'id': mid, 'error': '404 no such service or method', 'payload': {}})
        c.send({'type': 'response', 'id': mid, 'payload': out})


if __name__ == '__main__':
    tv = FakeLgTV(int(sys.argv[1]) if len(sys.argv) > 1 else 3001, int(sys.argv[2]) if len(sys.argv) > 2 else 3000,
                  int(sys.argv[3]) if len(sys.argv) > 3 else 9).start()
    print('a fake LG TV: wss :%d, ws :%d, WoL udp :%d, certificate %s' % (tv.port, tv.plain_port, tv.wol_port,
                                                                         tv.fingerprint[:16]))
    while True:
        time.sleep(3600)
