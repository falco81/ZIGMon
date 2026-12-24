#!/usr/bin/env python3
"""A small MQTT 3.1.1 broker in the test's own process - enough for paho to connect, subscribe and be sent
messages: CONNECT (a name and a password checked where set), SUBSCRIBE / UNSUBSCRIBE with + and #, PUBLISH at
QoS 0 and 1 (retained messages kept and replayed to a new subscription, an empty retained payload clearing one),
PINGREQ and DISCONNECT. It writes down who connected, with which client id, what each subscribed to and when each
went away, so a test can say that nobody was connected when nobody should be.

    from mockbroker import Broker
    b = Broker(18830, user='zig', password='fake pass').start()
    b.publish('home/kitchen/temp', b'21.5', retain=True)
    b.clients()        # [{'id': 'zigmon-explorer-...', 'subs': ['#'], 'user': 'zig'}]
"""
import socket
import struct
import threading
import time


def _matches(filt, topic):
    f, t = filt.split('/'), topic.split('/')
    if topic.startswith('$') and f[0] in ('#', '+'):
        return False
    for i, lv in enumerate(f):
        if lv == '#':
            return True
        if i >= len(t):
            return False
        if lv != '+' and lv != t[i]:
            return False
    return len(f) == len(t)


def _remaining(n):
    out = bytearray()
    while True:
        b = n % 128
        n //= 128
        out.append(b | (0x80 if n else 0))
        if not n:
            return bytes(out)


def _s(b):
    return struct.pack('!H', len(b)) + b


class _Client(object):
    def __init__(self, broker, sock):
        self.b, self.sock = broker, sock
        self.id, self.user, self.subs = '', '', {}
        self.wlock = threading.Lock()
        self.alive = True
        self.mid = 0

    def send(self, data):
        with self.wlock:
            try:
                self.sock.sendall(data)
            except OSError:
                self.alive = False

    def read(self, n):
        buf = b''
        while len(buf) < n:
            got = self.sock.recv(n - len(buf))
            if not got:
                raise EOFError
            buf += got
        return buf

    def packet(self):
        head = self.read(1)[0]
        mult, n = 1, 0
        while True:
            b = self.read(1)[0]
            n += (b & 127) * mult
            mult *= 128
            if not b & 128:
                break
        return head, self.read(n) if n else b''

    def deliver(self, topic, payload, qos, retain):
        q = min(qos, 1)
        flags = (q << 1) | (1 if retain else 0)
        var = _s(topic.encode('utf-8'))
        if q:
            self.mid = self.mid % 65535 + 1
            var += struct.pack('!H', self.mid)
        body = var + payload
        self.send(bytes([0x30 | flags]) + _remaining(len(body)) + body)

    def run(self):
        try:
            while self.alive:
                head, body = self.packet()
                kind = head >> 4
                if kind == 1:                                   # CONNECT
                    i = 2 + struct.unpack('!H', body[:2])[0]
                    level, flags = body[i], body[i + 1]
                    i += 4
                    ln = struct.unpack('!H', body[i:i + 2])[0]
                    self.id = body[i + 2:i + 2 + ln].decode()
                    i += 2 + ln
                    if flags & 0x04:                            # a will: skipped
                        for _ in range(2):
                            ln = struct.unpack('!H', body[i:i + 2])[0]
                            i += 2 + ln
                    user = pw = None
                    if flags & 0x80:
                        ln = struct.unpack('!H', body[i:i + 2])[0]
                        user = body[i + 2:i + 2 + ln].decode()
                        i += 2 + ln
                    if flags & 0x40:
                        ln = struct.unpack('!H', body[i:i + 2])[0]
                        pw = body[i + 2:i + 2 + ln].decode()
                        i += 2 + ln
                    self.user = user or ''
                    if self.b.user and (user != self.b.user or pw != self.b.password):
                        self.send(b'\x20\x02\x00\x05')
                        self.b.refused.append(self.id)
                        return
                    self.send(b'\x20\x02\x00\x00')
                    with self.b.lock:
                        self.b.live.append(self)
                        self.b.seen.append({'id': self.id, 'user': self.user, 'at': time.time()})
                elif kind == 3:                                 # PUBLISH from a client
                    qos, retain = (head >> 1) & 3, head & 1
                    ln = struct.unpack('!H', body[:2])[0]
                    topic = body[2:2 + ln].decode('utf-8')
                    i = 2 + ln
                    if qos:
                        mid = body[i:i + 2]
                        i += 2
                        self.send(b'\x40\x02' + mid)
                    self.b.published.append((self.id, topic))
                    self.b.publish(topic, body[i:], qos, bool(retain))
                elif kind == 4:                                 # PUBACK
                    pass
                elif kind == 8:                                 # SUBSCRIBE
                    mid, i, granted, new = body[:2], 2, b'', []
                    while i < len(body):
                        ln = struct.unpack('!H', body[i:i + 2])[0]
                        f = body[i + 2:i + 2 + ln].decode('utf-8')
                        q = body[i + 2 + ln]
                        i += 3 + ln
                        self.subs[f] = min(q, 1)
                        granted += bytes([min(q, 1)])
                        new.append(f)
                    self.send(b'\x90' + _remaining(2 + len(granted)) + mid + granted)
                    with self.b.lock:
                        kept = list(self.b.retained.items())
                    for f in new:
                        for t, p in kept:
                            if _matches(f, t):
                                self.deliver(t, p, self.subs[f], True)
                elif kind == 10:                                # UNSUBSCRIBE
                    mid, i = body[:2], 2
                    while i < len(body):
                        ln = struct.unpack('!H', body[i:i + 2])[0]
                        self.subs.pop(body[i + 2:i + 2 + ln].decode('utf-8'), None)
                        i += 2 + ln
                    self.send(b'\xb0\x02' + mid)
                elif kind == 12:                                # PINGREQ
                    self.send(b'\xd0\x00')
                elif kind == 14:                                # DISCONNECT
                    return
        except (EOFError, OSError, IndexError, struct.error):
            pass
        finally:
            self.alive = False
            with self.b.lock:
                if self in self.b.live:
                    self.b.live.remove(self)
                    self.b.gone.append({'id': self.id, 'at': time.time()})
            try:
                self.sock.close()
            except OSError:
                pass


class Broker(object):
    def __init__(self, port, user='', password=''):
        self.port, self.user, self.password = port, user, password
        self.lock = threading.Lock()
        self.live, self.seen, self.gone, self.refused, self.published = [], [], [], [], []
        self.retained = {}
        self.srv = None

    def start(self):
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(('127.0.0.1', self.port))
        self.srv.listen(16)
        threading.Thread(target=self._accept, name='mockbroker', daemon=True).start()
        return self

    def _accept(self):
        while True:
            try:
                s, _ = self.srv.accept()
            except OSError:
                return
            c = _Client(self, s)
            threading.Thread(target=c.run, name='mockbroker-client', daemon=True).start()

    def publish(self, topic, payload, qos=0, retain=False):
        payload = payload.encode('utf-8') if isinstance(payload, str) else bytes(payload)
        with self.lock:
            if retain:
                if payload:
                    self.retained[topic] = payload
                else:
                    self.retained.pop(topic, None)
            live = list(self.live)
        for c in live:
            for f, q in list(c.subs.items()):
                if _matches(f, topic):
                    c.deliver(topic, payload, min(q, qos), False)   # live copies go on with retain cleared
                    break

    def clients(self):
        with self.lock:
            return [{'id': c.id, 'user': c.user, 'subs': sorted(c.subs)} for c in self.live]

    def stop(self):
        try:
            self.srv.close()
        except OSError:
            pass
        with self.lock:
            live = list(self.live)
        for c in live:
            try:
                c.sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
