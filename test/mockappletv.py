#!/usr/bin/env python3
"""A fake Apple TV (tvOS 15 and later) for the tests and the screenshots: the Companion protocol's
server side, as pyatv's protocol documentation describes it - written apart from zigmon.py, on the
cryptography package's own primitives, so that the two meet only on the wire.

  * TCP on `port` (49153 on a real one): frames of a type byte and a 3-byte length.
  * Pair-setup (PS_Start / PS_Next, `_pd` TLV8 in OPACK): SRP-6a, 3072-bit, SHA-512, the user
    "Pair-Setup" and the PIN it "shows" (`pin`, in `shown`); a wrong PIN answered with TLV error 2;
    M5/M6 the Ed25519 long-term keys, each signed over HKDF-SHA512 of the SRP key. `pair_mode`:
    normal, silent (M1 never answered), busy (error 6).
  * Pair-verify (PV_Start / PV_Next): X25519, the TV's signature, the client's checked against
    the keys it was paired with (`clients`); then ChaCha20-Poly1305 both ways.
  * E_OPACK requests: _systemInfo, _sessionStart, TVRCSessionStart, _interest (events pushed:
    SystemStatus), FetchAttentionState (or "No request handler", `attention` False), _hidC
    (Sleep/Wake change its state), _mcc, FetchLaunchableApplicationsEvent, _launchApp.
  * A UDP mDNS responder on `mdns_port`: a question for _companion-link._tcp, _airplay._tcp or
    _device-info._tcp answered (unicast, to the asker) with PTR, SRV, TXT and A.

What the tests turn: pin, pair_mode, attention, state (1 asleep, 3 awake), new_identity() (another
Apple TV at the same address), forget() (no client known), drop() (every connection closed), and
what it was sent (hid, launched, mcc, interest, connects, verifies). Every name here is made up.
"""
import hashlib
import os
import secrets
import socket
import struct
import sys
import threading
import time

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

N = int('FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DD'
        'EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED'
        'EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F'
        '83655D23DCA3AD961C62F356208552BB9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B'
        'E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF6955817183995497CEA956AE515D2261898FA0510'
        '15728E5A8AAAC42DAD33170D04507A33A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7'
        'ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864D87602733EC86A64521F2B18177B200C'
        'BBE117577A615D6C770988C0BAD946E208E24FA074E5AB3143DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF', 16)
G = 5
NLEN = 384
APPS = {'com.netflix.Netflix': 'Netflix', 'com.google.ios.youtube': 'YouTube', 'com.apple.TVWatchList': 'TV',
        'com.apple.TVMusic': 'Music', 'com.disney.disneyplus': 'Disney+', 'com.apple.TVSettings': 'Settings',
        'com.plexapp.plex': 'Plex', 'com.apple.TVPhotos': 'Photos', 'tv.twitch': 'Twitch'}


def H(*parts):
    return hashlib.sha512(b''.join(parts)).digest()


def i2b(n, size=0):
    raw = n.to_bytes(max(1, (n.bit_length() + 7) // 8), 'big')
    return raw.rjust(size, b'\0') if size else raw


def hkdf(ikm, salt, info):
    return HKDF(algorithm=hashes.SHA512(), length=32, salt=salt.encode(), info=info.encode()).derive(ikm)


def raw_pub(key):
    return key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)


def nonce(word):
    return b'\0\0\0\0' + word.encode()


# -- TLV8 and OPACK, the fake's own --
def tlv(*items):
    out = b''
    for t, v in items:
        if not v:
            out += bytes([t, 0])
        for i in range(0, len(v), 255):
            out += bytes([t, len(v[i:i + 255])]) + v[i:i + 255]
    return out


def untlv(b):
    out, i, last = {}, 0, None
    while i + 2 <= len(b):
        t, n = b[i], b[i + 1]
        v = b[i + 2:i + 2 + n]
        out[t] = out[t] + v if (t == last and t in out) else v
        last = t
        i += 2 + n
    return out


def pack(obj, refs=None):
    """OPACK as Apple writes it: a string, bytes or number written before is a pointer (0xA0+)."""
    refs = [] if refs is None else refs

    def ref(o):
        for i, x in enumerate(refs):
            if type(x) is type(o) and x == o:
                return bytes([0xA0 + i]) if i <= 0x20 else b'\xc1' + bytes([i])
        refs.append(o)
        return None
    if obj is None:
        return b'\x04'
    if obj is True:
        return b'\x01'
    if obj is False:
        return b'\x02'
    if isinstance(obj, int):
        if 0 <= obj <= 39:
            return bytes([8 + obj])
        r = ref(obj)
        if r:
            return r
        for code, size in ((0x30, 1), (0x31, 2), (0x32, 4)):
            if 0 <= obj < 1 << (8 * size):
                return bytes([code]) + obj.to_bytes(size, 'little')
        return b'\x33' + obj.to_bytes(8, 'little', signed=True)
    if isinstance(obj, float):
        r = ref(obj)
        return r or b'\x36' + struct.pack('<d', obj)
    if isinstance(obj, str):
        r = ref(obj)
        if r:
            return r
        raw = obj.encode()
        return (bytes([0x40 + len(raw)]) if len(raw) <= 32 else b'\x61' + bytes([len(raw)]) if len(raw) < 256
                else b'\x62' + len(raw).to_bytes(2, 'little')) + raw
    if isinstance(obj, bytes):
        r = ref(obj)
        if r:
            return r
        return (bytes([0x70 + len(obj)]) if len(obj) <= 32 else b'\x91' + bytes([len(obj)]) if len(obj) < 256
                else b'\x92' + len(obj).to_bytes(2, 'little')) + obj
    if isinstance(obj, (list, tuple)):
        body = b''.join(pack(x, refs) for x in obj)
        return (bytes([0xD0 + len(obj)]) + body) if len(obj) < 15 else b'\xdf' + body + b'\x03'
    if isinstance(obj, dict):
        body = b''.join(pack(k, refs) + pack(v, refs) for k, v in obj.items())
        return (bytes([0xE0 + len(obj)]) + body) if len(obj) < 15 else b'\xef' + body + b'\x03'
    raise TypeError(type(obj))


def unpack(b):
    seen = []

    def get(i):
        t = b[i]
        i += 1
        if t in (1, 2):
            return t == 1, i
        if t == 4:
            return None, i
        if t == 7:
            return -1, i
        if 8 <= t <= 0x2F:
            return t - 8, i
        if 0x30 <= t <= 0x33:
            n = 1 << (t - 0x30)
            v = int.from_bytes(b[i:i + n], 'little', signed=t == 0x33)
            seen.append(v)
            return v, i + n
        if t == 0x36:
            v = struct.unpack('<d', b[i:i + 8])[0]
            seen.append(v)
            return v, i + 8
        if 0x40 <= t <= 0x64:
            if t <= 0x60:
                n = t - 0x40
            else:
                w = t - 0x60
                n, i = int.from_bytes(b[i:i + w], 'little'), i + w
            v = b[i:i + n].decode()
            seen.append(v)
            return v, i + n
        if 0x70 <= t <= 0x94:
            if t <= 0x90:
                n = t - 0x70
            else:
                w = 1 << (t - 0x91)
                n, i = int.from_bytes(b[i:i + w], 'little'), i + w
            v = b[i:i + n]
            seen.append(v)
            return v, i + n
        if 0xA0 <= t <= 0xC0:
            return seen[t - 0xA0], i
        if 0xD0 <= t <= 0xDF:
            out = []
            while (len(out) < (t & 15)) if (t & 15) != 15 else b[i] != 3:
                v, i = get(i)
                out.append(v)
            return out, i + (1 if (t & 15) == 15 else 0)
        if 0xE0 <= t <= 0xEF:
            out = {}
            while (len(out) < (t & 15)) if (t & 15) != 15 else b[i] != 3:
                k, i = get(i)
                v, i = get(i)
                out[k] = v
            return out, i + (1 if (t & 15) == 15 else 0)
        raise ValueError('opack 0x%02x' % t)
    return get(0)[0]


class Conn(object):
    def __init__(self, atv, sock):
        self.atv, self.sock = atv, sock
        self.lock = threading.Lock()
        self.enc = None                  # (out cipher, in cipher)
        self.out_n = self.in_n = 0
        self.srp = {}
        self.verify = {}
        self.client_id = None
        self.interest = set()
        self.open = True

    def send(self, ftype, payload):
        with self.lock:
            if not self.open:
                return
            if self.enc and payload:
                head = bytes([ftype]) + (len(payload) + 16).to_bytes(3, 'big')
                payload = self.enc[0].encrypt(self.out_n.to_bytes(12, 'little'), payload, head)
                self.out_n += 1
            else:
                head = bytes([ftype]) + len(payload).to_bytes(3, 'big')
            try:
                self.sock.sendall(head + payload)
            except OSError:
                self.open = False

    def send_opack(self, ftype, obj):
        self.send(ftype, pack(obj))

    def close(self):
        self.open = False
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


class FakeAppleTV(object):
    def __init__(self, port, mdns_port=None, host='127.0.0.1', name='Living Room', model='AppleTV14,1'):
        self.port, self.mdns_port, self.host, self.name, self.model = port, mdns_port, host, name, model
        self.lock = threading.RLock()
        self.pin = '4321'
        self.pair_mode = 'normal'        # normal, silent, busy
        self.attention = True            # FetchAttentionState answered (newer tvOS: "No request handler")
        self.state = 3                   # 1 asleep, 2 screensaver, 3 awake
        self.clients = {}                # client id -> its Ed25519 public key (paired)
        self.conns = []
        self.shown, self.hid, self.launched, self.mcc, self.connects, self.verifies = [], [], [], [], [], []
        self.requests = []
        self.wrong_pins = 0
        self.mdns_asked = 0
        self.apps = dict(APPS)
        self.new_identity()

    def new_identity(self):
        """Another Apple TV at this address: a new long-term key and identifier."""
        self.ltsk = Ed25519PrivateKey.generate()
        self.atv_id = ('%s-%s' % (secrets.token_hex(4), secrets.token_hex(6))).upper().encode()

    def forget(self):
        self.clients = {}

    def drop(self):
        with self.lock:
            for c in list(self.conns):
                c.close()
            self.conns = []

    def set_state(self, state):
        self.state = state
        for c in list(self.conns):
            if c.enc and 'SystemStatus' in c.interest:
                c.send_opack(8, {'_i': 'SystemStatus', '_x': secrets.randbelow(1 << 30), '_c': {'state': state}, '_t': 1})

    # -- start, stop --
    def start(self):
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((self.host, self.port))
        s.listen(16)
        self.listener = s
        threading.Thread(target=self._accept, daemon=True).start()
        self.udp = None
        if self.mdns_port:
            u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            u.bind((self.host, self.mdns_port))
            self.udp = u
            threading.Thread(target=self._mdns, daemon=True).start()
        return self

    def stop(self):
        for x in (self.listener, self.udp):
            if x is None:
                continue
            try:
                x.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            time.sleep(0.05)
            x.close()
        self.drop()

    # -- mDNS --
    def _mdns(self):
        def name(n):
            return b''.join(bytes([len(p)]) + p.encode() for p in n.split('.')) + b'\0'

        def rr(n, typ, body):
            return name(n) + struct.pack('!HHIH', typ, 0x8001, 120, len(body)) + body

        def txt(d):
            return b''.join(bytes([len(x)]) + x for x in ('%s=%s' % kv for kv in d.items()) for x in [x.encode()])
        host = 'Living-Room.local'
        while True:
            try:
                data, addr = self.udp.recvfrom(9000)
            except OSError:
                return
            if not addr or not data:
                return
            self.mdns_asked += 1
            answers = []
            for svc, port, tx in (('_companion-link._tcp.local', self.port, {'rpMd': self.model, 'rpVr': '715.2',
                                                                              'rpFl': '0x36782', 'rpHN': 'cafe11f00d'}),
                                  ('_airplay._tcp.local', 7000, {'model': self.model, 'deviceid': 'F0:B3:EC:12:34:56',
                                                                 'osvers': '18.1'}),
                                  ('_device-info._tcp.local', 0, {'model': self.model})):
                inst = '%s.%s' % (self.name, svc)
                answers.append(rr(svc, 12, name(inst)))
                if port:
                    answers.append(rr(inst, 33, struct.pack('!HHH', 0, 0, port) + name(host)))
                answers.append(rr(inst, 16, txt(tx)))
            answers.append(rr(host, 1, socket.inet_aton(self.host)))
            msg = struct.pack('!HHHHHH', 0, 0x8400, 0, len(answers), 0, 0) + b''.join(answers)
            try:
                self.udp.sendto(msg, addr)
            except OSError:
                pass

    # -- connections --
    def _accept(self):
        while True:
            try:
                raw, _a = self.listener.accept()
            except OSError:
                return
            c = Conn(self, raw)
            with self.lock:
                self.conns.append(c)
                self.connects.append(time.time())
            threading.Thread(target=self._client, args=(c,), daemon=True).start()

    def _client(self, c):
        buf = b''
        try:
            while c.open:
                while len(buf) < 4:
                    chunk = c.sock.recv(65536)
                    if not chunk:
                        raise ConnectionError()
                    buf += chunk
                n = int.from_bytes(buf[1:4], 'big')
                while len(buf) < 4 + n:
                    chunk = c.sock.recv(65536)
                    if not chunk:
                        raise ConnectionError()
                    buf += chunk
                head, payload, buf = buf[:4], buf[4:4 + n], buf[4 + n:]
                if c.enc and n:
                    payload = c.enc[1].decrypt(c.in_n.to_bytes(12, 'little'), payload, head)
                    c.in_n += 1
                self._frame(c, head[0], payload)
        except Exception:                                   # noqa: BLE001 - the connection ends
            pass
        finally:
            c.open = False
            with self.lock:
                if c in self.conns:
                    self.conns.remove(c)
            try:
                c.sock.close()
            except OSError:
                pass

    def _frame(self, c, ftype, payload):
        if ftype == 1:
            return
        msg = unpack(payload)
        if ftype in (3, 4):
            return self._pair_setup(c, untlv(msg.get('_pd') or b''))
        if ftype in (5, 6):
            return self._pair_verify(c, untlv(msg.get('_pd') or b''))
        if ftype == 8 and c.enc:
            return self._request(c, msg)

    # -- pair-setup: the PIN on its screen --
    def _pair_setup(self, c, pd):
        st = pd.get(6)
        if st == b'\x01':
            if self.pair_mode == 'silent':
                return
            if self.pair_mode == 'busy':
                return c.send_opack(4, {'_pd': tlv((6, b'\x02'), (7, b'\x06'))})
            salt = secrets.token_bytes(16)
            x = int.from_bytes(H(salt, H(b'Pair-Setup:' + self.pin.encode())), 'big')
            v = pow(G, x, N)
            b = int.from_bytes(secrets.token_bytes(32), 'big')
            k = int.from_bytes(H(i2b(N), i2b(G, NLEN)), 'big')
            big_b = (k * v + pow(G, b, N)) % N
            c.srp = {'salt': salt, 'v': v, 'b': b, 'B': i2b(big_b, NLEN)}
            self.shown.append(self.pin)
            return c.send_opack(4, {'_pd': tlv((6, b'\x02'), (2, salt), (3, c.srp['B']), (27, b'\x01'))})
        if st == b'\x03':
            big_a = pd.get(3) or b''
            a_num = int.from_bytes(big_a, 'big')
            if not c.srp or a_num % N == 0:
                return c.send_opack(4, {'_pd': tlv((6, b'\x04'), (7, b'\x02'))})
            u = int.from_bytes(H(big_a.rjust(NLEN, b'\0'), c.srp['B']), 'big')
            s = pow(a_num * pow(c.srp['v'], u, N), c.srp['b'], N)
            key = H(i2b(s, NLEN))
            hx = bytes(p ^ q for p, q in zip(H(i2b(N)), H(i2b(G))))
            m1 = H(hx, H(b'Pair-Setup'), c.srp['salt'], big_a, c.srp['B'], key)
            if pd.get(4) != m1:
                self.wrong_pins += 1
                c.srp = {}
                return c.send_opack(4, {'_pd': tlv((6, b'\x04'), (7, b'\x02'))})
            c.srp['K'] = key
            return c.send_opack(4, {'_pd': tlv((6, b'\x04'), (4, H(big_a, m1, key)))})
        if st == b'\x05' and c.srp.get('K'):
            key = c.srp['K']
            ek = hkdf(key, 'Pair-Setup-Encrypt-Salt', 'Pair-Setup-Encrypt-Info')
            sub = untlv(ChaCha20Poly1305(ek).decrypt(nonce('PS-Msg05'), pd.get(5) or b'', None))
            cid, cpub, csig = sub.get(1), sub.get(3), sub.get(10)
            cx = hkdf(key, 'Pair-Setup-Controller-Sign-Salt', 'Pair-Setup-Controller-Sign-Info')
            try:
                Ed25519PublicKey.from_public_bytes(cpub).verify(csig, cx + cid + cpub)
            except Exception:                               # noqa: BLE001
                return c.send_opack(4, {'_pd': tlv((6, b'\x06'), (7, b'\x02'))})
            info = unpack(sub.get(17)) if sub.get(17) else {}
            self.clients[cid] = (cpub, info.get('name'))
            ax = hkdf(key, 'Pair-Setup-Accessory-Sign-Salt', 'Pair-Setup-Accessory-Sign-Info')
            pub = raw_pub(self.ltsk)
            sig = self.ltsk.sign(ax + self.atv_id + pub)
            enc = ChaCha20Poly1305(ek).encrypt(nonce('PS-Msg06'), tlv((1, self.atv_id), (3, pub), (10, sig)), None)
            return c.send_opack(4, {'_pd': tlv((6, b'\x06'), (5, enc))})
        c.send_opack(4, {'_pd': tlv((6, b'\x02'), (7, b'\x01'))})

    # -- pair-verify: every session --
    def _pair_verify(self, c, pd):
        st = pd.get(6)
        if st == b'\x01':
            cpub = pd.get(3) or b''
            mine = X25519PrivateKey.generate()
            my_pub = raw_pub(mine)
            shared = mine.exchange(X25519PublicKey.from_public_bytes(cpub))
            key = hkdf(shared, 'Pair-Verify-Encrypt-Salt', 'Pair-Verify-Encrypt-Info')
            sig = self.ltsk.sign(my_pub + self.atv_id + cpub)
            enc = ChaCha20Poly1305(key).encrypt(nonce('PV-Msg02'), tlv((1, self.atv_id), (10, sig)), None)
            c.verify = {'shared': shared, 'key': key, 'cpub': cpub, 'pub': my_pub}
            return c.send_opack(6, {'_pd': tlv((6, b'\x02'), (3, my_pub), (5, enc))})
        if st == b'\x03' and c.verify:
            v = c.verify
            try:
                sub = untlv(ChaCha20Poly1305(v['key']).decrypt(nonce('PV-Msg03'), pd.get(5) or b'', None))
                cid = sub.get(1)
                Ed25519PublicKey.from_public_bytes(self.clients[cid][0]).verify(sub.get(10), v['cpub'] + cid + v['pub'])
            except Exception:                               # noqa: BLE001 - an unknown client, a bad signature
                self.verifies.append(False)
                return c.send_opack(6, {'_pd': tlv((6, b'\x04'), (7, b'\x02'))})
            self.verifies.append(True)
            c.client_id = cid
            c.send_opack(6, {'_pd': tlv((6, b'\x04'))})
            c.enc = (ChaCha20Poly1305(hkdf(v['shared'], '', 'ServerEncrypt-main')),
                     ChaCha20Poly1305(hkdf(v['shared'], '', 'ClientEncrypt-main')))
            c.out_n = c.in_n = 0
            return
        c.send_opack(6, {'_pd': tlv((6, b'\x02'), (7, b'\x01'))})

    # -- after it --
    def _request(self, c, msg):
        ident, cont, xid = msg.get('_i'), msg.get('_c') or {}, msg.get('_x')
        self.requests.append(ident)
        if msg.get('_t') == 1:
            if ident == '_interest':
                c.interest |= set(cont.get('_regEvents') or [])
            return
        out = {}
        if ident == '_systemInfo':
            out = {'name': self.name, 'model': self.model}
        elif ident == '_sessionStart':
            out = {'_sid': secrets.randbelow(1 << 32)}
        elif ident == 'TVRCSessionStart':
            out = {'ProtocolVersionKey': '1.2'}
        elif ident == 'FetchAttentionState' and self.attention:
            out = {'state': self.state}
        elif ident == '_hidC':
            code, how = cont.get('_hidC'), cont.get('_hBtS')
            self.hid.append((code, how))
            if how == 2 and code == 12:
                threading.Timer(0.1, self.set_state, args=(1,)).start()
            elif how == 2 and code == 13:
                threading.Timer(0.1, self.set_state, args=(3,)).start()
        elif ident == '_mcc':
            self.mcc.append(dict(cont))
        elif ident == 'FetchLaunchableApplicationsEvent':
            out = dict(self.apps)
        elif ident == '_launchApp':
            bid = cont.get('_bundleID')
            if bid not in self.apps:
                return c.send_opack(8, {'_em': 'App not found', '_ec': 1, '_t': 3, '_x': xid})
            self.launched.append(bid)
        else:
            return c.send_opack(8, {'_em': 'No request handler', '_ec': 58822, '_ed': 'RPErrorDomain', '_t': 3, '_x': xid})
        c.send_opack(8, {'_c': out, '_t': 3, '_x': xid})


if __name__ == '__main__':
    atv = FakeAppleTV(int(sys.argv[1]) if len(sys.argv) > 1 else 49153,
                      int(sys.argv[2]) if len(sys.argv) > 2 else None).start()
    print('a fake Apple TV: Companion on :%d, mDNS on %s, PIN %s' % (atv.port, atv.mdns_port, atv.pin))
    while True:
        time.sleep(3600)
