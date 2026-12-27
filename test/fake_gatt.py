"""(Pi) A fake Bluetooth LE device for the Raspberry Pi gateway's GATT client (esp32/linux/src/att_client.cpp,
ZGW_GATT_FAKE=<unix socket>): a GATT database answered over ATT exactly as on the air, the connecting gateway's address
first ("ok" back). on_write(handle, data, notify) lets a test play the device: notify(handle, bytes) sends a
notification. Used by review593_pizero_ble.py (a Yeelock)."""
import os
import socket
import struct
import threading
import uuid as _uuid


def u128(s):
    return _uuid.UUID(s).bytes[::-1]   # ATT's little endian


def u16(v):
    return struct.pack('<H', v)


class Attr:
    def __init__(self, handle, type_, value=b'', group_end=None):
        self.h, self.type, self.value, self.end = handle, type_, value, group_end


class FakeDevice:
    """services: [(uuid_bytes, [(char_uuid_bytes, props, value, has_cccd)])]"""

    def __init__(self, path, services, on_write=None, backwards=False):
        # backwards: a misbehaving device answering a discovery with handles below the start it was asked for
        self.path, self.on_write, self.backwards = path, on_write, backwards
        self.attrs, self.writes, self.connects, self.cccd = [], [], [], {}
        self.value_of = {}
        h = 1
        for su, chars in services:
            start = h
            svc = Attr(h, u16(0x2800), su)
            self.attrs.append(svc)
            h += 1
            for cu, props, value, cccd in chars:
                vh = h + 1
                self.attrs.append(Attr(h, u16(0x2803), bytes([props]) + u16(vh) + cu))
                self.attrs.append(Attr(vh, cu, value))
                self.value_of[vh] = value
                h += 2
                if cccd:
                    self.attrs.append(Attr(h, u16(0x2902), b'\x00\x00'))
                    h += 1
            svc.end = h - 1
            del start
        self.sock = None
        if os.path.exists(path):
            os.unlink(path)
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.srv.bind(path)
        self.srv.listen(4)
        threading.Thread(target=self._accept, daemon=True).start()

    def handle_of(self, uuid_bytes):
        for a in self.attrs:
            if a.type == uuid_bytes:
                return a.h
        return None

    def notify(self, handle, data):
        if self.sock:
            try:
                self.sock.send(b'\x1b' + u16(handle) + bytes(data))
            except OSError:
                pass

    def _accept(self):
        while True:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            mac = c.recv(64).decode(errors='replace')
            self.connects.append(mac)
            c.send(b'ok')
            self.sock = c
            threading.Thread(target=self._serve, args=(c,), daemon=True).start()

    def _err(self, c, req, h, code):
        c.send(bytes([0x01, req]) + u16(h) + bytes([code]))

    def _serve(self, c):
        while True:
            try:
                p = c.recv(600)
            except OSError:
                return
            if not p:
                return
            op = p[0]
            if op == 0x02:
                c.send(b'\x03' + u16(185))
            elif op in (0x10, 0x08):   # read by group type / read by type
                start, end = struct.unpack('<HH', p[1:5])
                want = p[5:]
                hits = [a for a in self.attrs if (self.backwards and op == 0x08 or start <= a.h) and a.h <= end and a.type == want]
                if not hits:
                    self._err(c, op, start, 0x0A)
                    continue
                out, size = b'', None
                for a in hits:
                    item = u16(a.h) + (u16(a.end) if op == 0x10 else b'') + a.value
                    if size is None:
                        size = len(item)
                    if len(item) != size or len(out) + size > 180:
                        break
                    out += item
                c.send(bytes([op + 1, size]) + out)
            elif op == 0x04:   # find information
                start, end = struct.unpack('<HH', p[1:5])
                hits = [a for a in self.attrs if start <= a.h <= end]
                if not hits:
                    self._err(c, op, start, 0x0A)
                    continue
                fmt = 1 if len(hits[0].type) == 2 else 2
                out = b''
                for a in hits:
                    if (len(a.type) == 2) != (fmt == 1):
                        break
                    out += u16(a.h) + a.type
                c.send(bytes([0x05, fmt]) + out)
            elif op == 0x0A:
                h = struct.unpack('<H', p[1:3])[0]
                a = next((x for x in self.attrs if x.h == h), None)
                if not a:
                    self._err(c, op, h, 0x01)
                else:
                    c.send(b'\x0b' + a.value[:184])
            elif op in (0x12, 0x52):
                h = struct.unpack('<H', p[1:3])[0]
                data = p[3:]
                self.writes.append((h, bytes(data)))
                a = next((x for x in self.attrs if x.h == h), None)
                if a and a.type == u16(0x2902):
                    self.cccd[h] = data
                if op == 0x12:
                    c.send(b'\x13')
                if self.on_write and not (a and a.type == u16(0x2902)):
                    threading.Thread(target=self.on_write, args=(h, bytes(data), self), daemon=True).start()
            elif op == 0x1E:
                pass
            else:
                self._err(c, op, 0, 0x06)

    def close(self):
        try:
            self.srv.close()
        except OSError:
            pass
