#!/usr/bin/env python3
"""A simulator of the EFR32 running ZIGMon radio (esp32/PROTOCOL.md section 14), and of its Gecko
bootloader: what the gateway's core_efr32 talks to over the UART, in Python. Every address and
reading here is made up.

    python3 test/mockefr32.py --selftest [<esp32 test binary>]
        the simulator against a client written here from PROTOCOL.md (independently of the C code),
        and - given the native test binary of esp32/tests (built by run.sh) - against the ESP32's
        own protocol code: the binary's --drive mode talks to it over a pipe.
    python3 test/mockefr32.py --modes-selftest <esp32 radio-modes test binary>
        (radio modes, PROTOCOL.md 14.8) the EFR32's other personalities - MockNcp (an EmberZNet NCP: ASH), MockRcp (an
        OpenThread RCP: Spinel/HDLC), MockRouter (a router's console) - against the gateway's detection.

As a module: MockEfr32().feed(bytes) -> the bytes it answers; .tick(ms) -> its events (adverts heard,
sweeps, TX done). GeckoBootloader() is the bootloader's menu and XMODEM-CRC receiver. The web mock
(esp32/tests/webmock.py, state "efr32") draws its spectrum with spectrum_sweep().
"""
import math
import os
import random
import struct
import subprocess
import sys

PING, INFO, SET_RADIO, STOP, UART = 0x01, 0x02, 0x03, 0x04, 0x05
BLE_SCAN, BLE_ADV, BLE_ADV_STOP = 0x10, 0x11, 0x12
GFSK_CFG, GFSK_RX, GFSK_TX, ENERGY, SELFTEST = 0x20, 0x21, 0x22, 0x30, 0x31
EV_BOOT, EV_ADV, EV_TXDONE, EV_GFSK, EV_ENERGY, EV_LOG = 0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5
ST_OK, ST_BAD_LEN, ST_BAD_ARG, ST_UNSUPPORTED, ST_BUSY, ST_RADIO, ST_UNKNOWN = range(7)
VERSION = (1, 0, 2)
TX_UNSET = 0x7FFF            # (1.0.1) tx_ddbm before a power the radio took
CAPS = 0x00FF & ~0x0040      # everything but flow control (the pins of RTS/CTS unknown here)
PHYS = [(1, 250000), (1, 200000), (2, 400000), (0, 160000)]   # efr32/radio/zigmon.radioconf


def crc16(data, crc=0xFFFF):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def cobs_encode(data):
    out = bytearray([0])
    at, code = 0, 1
    for b in data:
        if b == 0:
            out[at] = code
            at, code = len(out), 1
            out.append(0)
        else:
            out.append(b)
            code += 1
            if code == 0xFF:
                out[at] = code
                at, code = len(out), 1
                out.append(0)
    out[at] = code
    return bytes(out)


def cobs_decode(data):
    out = bytearray()
    i = 0
    while i < len(data):
        code = data[i]
        i += 1
        if code == 0 or i + code - 1 > len(data):
            raise ValueError('bad COBS')
        out += data[i:i + code - 1]
        i += code - 1
        if code != 0xFF and i < len(data):
            out.append(0)
    return bytes(out)


def frame(t, seq, payload=b''):
    raw = bytes([t, seq & 0xFF]) + payload
    return cobs_encode(raw + struct.pack('<H', crc16(raw))) + b'\0'


class Deframer:
    def __init__(self):
        self.buf = bytearray()
        self.bad = 0

    def feed(self, data):
        out = []
        for b in data:
            if b:
                self.buf.append(b)
                continue
            if self.buf:
                try:
                    raw = cobs_decode(bytes(self.buf))
                    if len(raw) >= 4 and struct.unpack('<H', raw[-2:])[0] == crc16(raw[:-2]):
                        out.append((raw[0], raw[1], raw[2:-2]))
                    else:
                        self.bad += 1
                except ValueError:
                    self.bad += 1
            self.buf = bytearray()
        return out


def spectrum_sweep(start=0, stop=83, step=1, wifi=(1, 6, 11), zigbee=(15,), rnd=None):
    """A believable sweep (dBm average, peak) per channel: Wi-Fi networks, a Zigbee network, a microwave oven."""
    rnd = rnd or random.Random(1)
    out = []
    for ch in range(start, stop + 1, step):
        mhz = 2400 + ch
        p = -97 + rnd.uniform(-2, 2)
        for w, lvl in zip(wifi, (-58, -71, -64)):
            d = abs(mhz - (2412 + 5 * (w - 1)))
            if d <= 10:
                p = max(p, lvl - d * 0.6 + rnd.uniform(-3, 3))
        for z in zigbee:
            if abs(mhz - (2405 + 5 * (z - 11))) <= 1:
                p = max(p, -80 + rnd.uniform(-2, 2))
        if 2440 <= mhz <= 2470 and rnd.random() < 0.15:   # the oven, now and then
            p = max(p, -50 + rnd.uniform(-5, 5))
        out.append((int(round(p)), int(round(p + rnd.uniform(4, 12)))))
    return out


class MockEfr32:
    """ZIGMon radio: requests in, answers and events out (bytes)."""

    def __init__(self, seed=1):
        self.rx = Deframer()
        self.ev_seq = 0
        self.last = None          # (seq, type, answer payload) for a repeated request
        self.t = 0                # ms
        self.rnd = random.Random(seed)
        self.ble = None
        self.gfsk_cfg = None
        self.gfsk_rx = []
        self.energy = None
        self.adv = {}
        self.tx_ddbm = TX_UNSET      # (1.0.1) "not set" until a SET_RADIO
        self.rf_path, self.rx_starts, self.rssi_valid, self.rail_events, self.selftests = 0, 0, 0, 0, 0
        self.counters = dict(rx_adv=0, rx_gfsk=0, tx=0, dropped=0)
        self.out = bytearray(frame(EV_BOOT, self._ev(), bytes([1]) + bytes(VERSION) + bytes([1, 0x06, 0x05, 0xFF, 0xFF])))

    def _ev(self):
        s = self.ev_seq
        self.ev_seq = (self.ev_seq + 1) & 0xFF
        return s

    def _event(self, t, payload):
        self.out += frame(t, self._ev(), payload)

    def _answer(self, t, seq, payload):
        self.last = (seq, t, payload)
        self.out += frame(t | 0x80, seq, payload)

    def feed(self, data):
        for t, seq, p in self.rx.feed(data):
            if t >= 0x80:
                continue
            if self.last and self.last[0] == seq and self.last[1] == t:
                self.out += frame(t | 0x80, seq, self.last[2])
                continue
            self._answer(t, seq, self.request(t, p))
        return self.take()

    def take(self):
        b = bytes(self.out)
        self.out = bytearray()
        return b

    def request(self, t, p):
        st = lambda s: bytes([s])
        if t == PING:
            return st(ST_OK) + p if len(p) <= 64 else st(ST_BAD_LEN)
        if t == INFO:
            active = (1 if self.ble else 0) | (2 if self.gfsk_rx else 0) | (4 if self.energy else 0) | (8 if self.adv else 0)
            c = self.counters
            return (st(ST_OK) + bytes([1]) + bytes(VERSION) + struct.pack('<HIhhBB', CAPS, self.t // 1000, 318, self.tx_ddbm, 0, active)
                    + struct.pack('<5I', c['rx_adv'], c['rx_gfsk'], c['tx'], c['dropped'], self.rx.bad)
                    + bytes([0, 0x06, 0x05, 0xFF, 0xFF, 0, 1]) + struct.pack('<IH', 0x1A0004, 3200)
                    # (1.0.1) the extension: RAIL up, PA configured, RF path, RX state, HFXO, the counters
                    + bytes([1, 0, 0, 0, 0, 0, self.rf_path, 0, 2 if (self.ble or self.gfsk_rx) else 1, 3, 39, 0, 0])
                    + struct.pack('<10I', self.rx_starts, c['rx_adv'], 0, 0, self.rssi_valid, self.rail_events,
                                  c.get('filtered', 0), 0, 0, 0)
                    + struct.pack('<h', self.tx_ddbm))
        if t == SET_RADIO:
            if len(p) < 3:
                return st(ST_BAD_LEN)
            want, ant = struct.unpack_from('<hB', p)
            if ant > 1:
                return st(ST_BAD_ARG)
            self.rf_path = ant
            self.tx_ddbm = max(-300, min(200, want))
            return st(ST_OK) + struct.pack('<h', self.tx_ddbm)
        if t == SELFTEST:
            if len(p) < 3:
                return st(ST_BAD_LEN)
            ch, ms = struct.unpack_from('<BH', p)
            if ch > 83 or not 10 <= ms <= 1500:
                return st(ST_BAD_ARG)
            self.selftests += 1
            self.rssi_valid += 4000
            self.rail_events += 3
            # (1.0.2) then rx_step, tx_step: 0, nothing kept RX or TX from starting
            return st(ST_OK) + struct.pack('<BBHHbbbBBHIIBBB', 0, 2, 4000, 2, -97, -38, -86, 0, 1, 1, 3, 0, self.rf_path, 0, 0)
        if t == STOP:
            self.ble, self.gfsk_rx, self.energy, self.adv = None, [], None, {}
            return st(ST_OK)
        if t == UART:
            return st(ST_OK) if p and p[0] <= 1 else st(ST_BAD_ARG)
        if t == BLE_SCAN:
            if len(p) < 8:
                return st(ST_BAD_LEN)
            on, mask, dwell, rmin, dedup, nf = struct.unpack_from('<BBHbHB', p)
            if nf > 8 or mask & ~7:
                return st(ST_BAD_ARG)
            o, flt = 8, []
            for _ in range(nf):
                if o >= len(p) or not 1 <= p[o] <= 6 or o + 1 + p[o] > len(p):
                    return st(ST_BAD_ARG)
                flt.append(p[o + 1:o + 1 + p[o]])
                o += 1 + p[o]
            self.ble = dict(mask=mask, rssi_min=rmin, dedup=dedup, filters=flt) if on and mask else None
            return st(ST_OK)
        if t == BLE_ADV:
            if len(p) < 15:
                return st(ST_BAD_LEN)
            slot, mask, interval, count = struct.unpack_from('<BBHH', p)
            n = p[14]
            if slot > 1 or not mask or mask & ~7 or n > 31 or p[13] not in (0, 2, 6):
                return st(ST_BAD_ARG)
            if 15 + n > len(p):
                return st(ST_BAD_LEN)
            self.adv[slot] = dict(mask=mask, interval=max(20, interval), count=count, sent=0, next=self.t)
            return st(ST_OK)
        if t == BLE_ADV_STOP:
            for k in list(self.adv):
                if p and (p[0] == 0xFF or p[0] == k):
                    del self.adv[k]
            return st(ST_OK)
        if t == GFSK_CFG:
            if len(p) < 14:
                return st(ST_BAD_LEN)
            rate, dev, sbits, sync, ln, flags, pre = struct.unpack_from('<BIBIBBH', p)
            if rate > 2 or not 8 <= sbits <= 32 or not 1 <= ln <= 64:
                return st(ST_BAD_ARG)
            cand = [i for i, (r, _) in enumerate(PHYS) if r == rate]
            phy = min(cand, key=lambda i: abs(PHYS[i][1] - dev))
            self.gfsk_cfg = dict(rate=rate, sync=sync, bits=sbits, len=ln, flags=flags)
            return st(ST_OK) + bytes([phy]) + struct.pack('<I', PHYS[phy][1])
        if t == GFSK_RX:
            if len(p) < 3 or 3 + p[2] > len(p):
                return st(ST_BAD_LEN)
            chs = list(p[3:3 + p[2]])
            if len(chs) > 16 or any(c > 83 for c in chs):
                return st(ST_BAD_ARG)
            if chs and not self.gfsk_cfg:
                return st(ST_BUSY)
            self.gfsk_rx = chs
            return st(ST_OK)
        if t == GFSK_TX:
            if len(p) < 6:
                return st(ST_BAD_LEN)
            reps, gap, nch = struct.unpack_from('<HHB', p)
            if 5 + nch + 1 > len(p):
                return st(ST_BAD_LEN)
            n = p[5 + nch]
            if not self.gfsk_cfg:
                return st(ST_BUSY)
            if not nch or not n:
                return st(ST_BAD_ARG)
            reps = reps or 1
            self.counters['tx'] += reps
            self._pending_txdone = struct.pack('<BHB', 3, reps, 0)
            return st(ST_OK)
        if t == ENERGY:
            if len(p) < 8:
                return st(ST_BAD_LEN)
            on, a, b, step, us, period = struct.unpack_from('<BBBBHH', p)
            if on and (a > b or b > 83 or not step or not 50 <= us <= 5000):
                return st(ST_BAD_ARG)
            self.energy = dict(start=a, stop=b, step=step, period=period, next=self.t) if on else None
            return st(ST_OK)
        return st(ST_UNKNOWN)

    def hear_adv(self, ch, rssi, mac, data, pdu=0, random_addr=True):
        """An advertisement on the air: the filters, then the event."""
        if not self.ble or rssi < self.ble['rssi_min']:
            return False
        if self.ble['filters'] and not any(mac[:len(f)] == f for f in self.ble['filters']):
            return False
        self.counters['rx_adv'] += 1
        self._event(EV_ADV, bytes([ch, rssi & 0xFF, pdu | (0x40 if random_addr else 0)]) + mac + bytes([len(data)]) + data)
        return True

    def hear_gfsk(self, ch, rssi, data):
        if not self.gfsk_rx or ch not in self.gfsk_rx:
            return False
        self.counters['rx_gfsk'] += 1
        self._event(EV_GFSK, bytes([ch, rssi & 0xFF, len(data)]) + data)
        return True

    def tick(self, ms):
        """Time passes: sweeps, adverts sent, TX done."""
        self.t += ms
        if getattr(self, '_pending_txdone', None):
            self._event(EV_TXDONE, self._pending_txdone)
            self._pending_txdone = None
        e = self.energy
        if e and self.t >= e['next']:
            bins = spectrum_sweep(e['start'], e['stop'], e['step'], rnd=self.rnd)
            self._event(EV_ENERGY, bytes([e['start'], e['step'], len(bins)]) + b''.join(struct.pack('<bb', a, pk) for a, pk in bins))
            if e['period']:
                e['next'] = self.t + e['period']
            else:
                self.energy = None
        for slot, a in list(self.adv.items()):
            while self.t >= a['next']:
                a['sent'] += 1
                self.counters['tx'] += 1
                a['next'] += a['interval']
                if a['count'] and a['sent'] >= a['count']:
                    self._event(EV_TXDONE, struct.pack('<BHB', 1 + slot, a['sent'], 0))
                    del self.adv[slot]
                    break
        return self.take()


class GeckoBootloader:
    """The Gecko bootloader's UART XMODEM interface: the menu, '1' and an XMODEM-CRC receive, '2'."""

    MENU = b'\r\nGecko Bootloader v2.04.02\r\n1. upload gbl\r\n2. run\r\n3. ebl info\r\nBL > '

    def __init__(self):
        self.state = 'menu'
        self.buf = bytearray()
        self.image = bytearray()
        self.expect = 1
        self.ran = False

    def feed(self, data):
        out = bytearray()
        for b in data:
            if self.state == 'menu':
                if b in (0x0D, 0x0A):
                    out += self.MENU
                elif b == ord('1'):
                    out += b'1\r\nbegin upload\r\nC'
                    self.state, self.image, self.expect, self.buf = 'rx', bytearray(), 1, bytearray()
                elif b == ord('2'):
                    self.ran = True
                continue
            if not self.buf and b == 0x04:      # EOT
                out += b'\x06'
                ok = gbl_ok(bytes(self.image))
                out += b'\r\nSerial upload complete\r\n' if ok else b'\r\nSerial upload aborted\r\nError 0x0F\r\n'
                out += self.MENU
                self.state = 'menu'
                continue
            self.buf.append(b)
            if len(self.buf) < 133:
                continue
            pk, self.buf = bytes(self.buf), bytearray()
            good = pk[0] == 1 and (pk[1] + pk[2]) == 0xFF and struct.unpack('>H', pk[131:133])[0] == crc_xmodem(pk[3:131])
            if not good:
                out += b'\x15'
            elif pk[1] == (self.expect - 1) & 0xFF:
                out += b'\x06'
            elif pk[1] == self.expect & 0xFF:
                self.image += pk[3:131]
                self.expect += 1
                out += b'\x06'
            else:
                out += b'\x18\x18'
                self.state = 'menu'
        return bytes(out)


def crc_xmodem(data):
    c = 0
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def gbl_ok(data):
    """The GBL parser's view, as efr32/tools/gbl.py has it (the padding after END ignored)."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'efr32', 'tools'))
    import gbl
    o = 0
    while o + 8 <= len(data):
        tid, ln = struct.unpack_from('<II', data, o)
        if tid == gbl.TAG_END:
            try:
                gbl.parse(data[:o + 12])
                return True
            except gbl.GblError:
                return False
        o += 8 + ln
    return False


# ---- (radio modes, esp32/PROTOCOL.md 14.8) the EFR32 running another firmware: personalities ---------------
def crc_ccitt(data, crc=0xFFFF):
    return crc16(data, crc)


def fcs16(data):
    c = 0xFFFF
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0x8408 if c & 1 else c >> 1
    return c ^ 0xFFFF


def ash_frame(body):
    """An ASH frame as an EmberZNet NCP sends it (CRC, byte stuffing, the flag)."""
    raw = bytes(body) + struct.pack('>H', crc_ccitt(bytes(body)))
    out = bytearray()
    for b in raw:
        if b in (0x7E, 0x7D, 0x11, 0x13, 0x18, 0x1A):
            out += bytes([0x7D, b ^ 0x20])
        else:
            out.append(b)
    return bytes(out) + b'\x7e'


def hdlc_frame(body):
    """An HDLC-lite frame as an OpenThread RCP sends it (FCS-16 little-endian, escapes)."""
    raw = bytes(body) + struct.pack('<H', fcs16(bytes(body)))
    out = bytearray(b'\x7e')
    for b in raw:
        if b in (0x7E, 0x7D, 0x11, 0x13, 0xF8):
            out += bytes([0x7D, b ^ 0x20])
        else:
            out.append(b)
    return bytes(out) + b'\x7e'


def hdlc_frames(data):
    """The good frames' bodies in data."""
    out, cur, esc, open_ = [], bytearray(), False, False
    for b in data:
        if b == 0x7E:
            if open_ and len(cur) >= 3 and struct.unpack('<H', bytes(cur[-2:]))[0] == fcs16(bytes(cur[:-2])):
                out.append(bytes(cur[:-2]))
            open_, cur, esc = True, bytearray(), False
        elif open_:
            if b == 0x7D:
                esc = True
            else:
                cur.append(b ^ 0x20 if esc else b)
                esc = False
    return out


def ash_random(n):
    """ASH's data randomization: the LFSR bytes XORed into a DATA frame's payload (seed 0x42)."""
    out, r = bytearray(), 0x42
    for _ in range(n):
        out.append(r)
        r = (r >> 1) ^ 0xB8 if r & 1 else r >> 1
    return bytes(out)


def ash_xor(data):
    return bytes(a ^ b for a, b in zip(data, ash_random(len(data))))


class MockNcp:
    """An EmberZNet NCP (Zigbee coordinator) at 115200 with software flow control - the personality of the shipped image
    slzb06Mg26_zigbee_ncp_8.0.3.0_sw_flow_115200.gbl (EmberZNet 8.0.3): an ASH reset (CANCEL, RST) is answered with RSTACK
    (ASH version 2, reset code 0x0B: power on); data frames are taken and acknowledged (ACK); EZSP's version command (the
    legacy frame a host sends first: seq, 0x00, frame id 0x00, the protocol version it wants) is answered with EZSP
    protocol 16, stack type 2 and the stack version 8.0.3.0 (0x8030); any other frame with one of the same length (an echo
    of sorts) - enough for the bridge's tests. It sends XOFF when more than `window` bytes are waiting for it and XON once
    they are taken (tick)."""

    name = 'zigbee_ncp'
    BAUD = 115200
    SW_FLOW = True
    EMBERZNET = '8.0.3.0'
    EZSP_PROTOCOL = 16

    def __init__(self, window=None):
        self.buf = bytearray()
        self.frames = 0
        self.window = window
        self.waiting = 0
        self.xoff = False

    def boot(self):
        return ash_frame([0xC1, 0x02, 0x0B])     # an NCP says RSTACK after its own reset too

    def feed(self, data):
        out = bytearray()
        for b in data:
            if b == 0x1A:
                self.buf = bytearray()
                continue
            if b in (0x11, 0x13):
                continue
            if b != 0x7E:
                self.buf.append(b)
                continue
            raw, esc = bytearray(), False
            for c in self.buf:
                if c == 0x7D:
                    esc = True
                    continue
                raw.append(c ^ 0x20 if esc else c)
                esc = False
            self.buf = bytearray()
            if len(raw) < 3 or struct.unpack('>H', bytes(raw[-2:]))[0] != crc_ccitt(bytes(raw[:-2])):
                out += ash_frame([0xC2, 0x02, 0x51])  # ERROR: a bad frame
                continue
            ctl = raw[0]
            self.frames += 1
            if ctl == 0xC0:                         # RST
                out += self.boot()
            elif ctl & 0x80 == 0:                   # DATA: ACK it, answer
                out += ash_frame([0x80 | ((((ctl >> 4) & 7) + 1) & 7)])
                ezsp = ash_xor(bytes(raw[1:-2]))
                if len(ezsp) == 4 and ezsp[1] == 0x00 and ezsp[2] == 0x00:   # EZSP version (legacy frame)
                    v = [int(x) for x in self.EMBERZNET.split('.')]
                    stack = (v[0] << 12) | (v[1] << 8) | (v[2] << 4) | v[3]
                    out += ash_frame(bytes([0x01]) + ash_xor(bytes([ezsp[0], 0x80, 0x00, self.EZSP_PROTOCOL, 0x02,
                                                                                 stack & 0xFF, stack >> 8])))
                else:
                    out += ash_frame(bytes([0x00]) + bytes(raw[1:-2]))
        if self.window is not None:
            self.waiting += len(data)
            if self.waiting > self.window and not self.xoff:
                self.xoff = True
                out += b'\x13'
        return bytes(out)

    def tick(self, ms):
        if self.xoff and self.window is not None:
            self.waiting = 0
            self.xoff = False
            return b'\x11'
        return b''


class MockRcp:
    """An OpenThread RCP at 460800: a boot notice (LAST_STATUS, RESET_POWER_ON) when it starts, and Spinel
    PROP_VALUE_GET answered: NCP_VERSION, PROTOCOL_VERSION, CAPS."""

    name = 'thread_rcp'
    BAUD = 460800
    SW_FLOW = False
    # the shipped image slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-1fceb225b_gsdk_2024.6.3_460800.gbl says this (its build)
    VERSION = 'SL-OPENTHREAD/2.5.3.0_GitHub-1fceb225b; EFR32; Jan  1 2025 00:00:00'

    def boot(self):
        return hdlc_frame([0x80, 0x06, 0x00, 0x70])

    def feed(self, data):
        out = bytearray()
        for f in hdlc_frames(data):
            if len(f) < 3 or f[0] & 0xC0 != 0x80:
                continue
            tid = f[0] & 0x0F
            if f[1] == 0x02 and f[2] == 0x02:      # GET NCP_VERSION
                out += hdlc_frame(bytes([0x80 | tid, 0x06, 0x02]) + self.VERSION.encode() + b'\0')
            elif f[1] == 0x02 and f[2] == 0x01:    # GET PROTOCOL_VERSION: 4.3
                out += hdlc_frame([0x80 | tid, 0x06, 0x01, 0x04, 0x03])
            elif f[1] == 0x01:                     # RESET
                out += self.boot()
        return bytes(out)

    def tick(self, ms):
        return b''


class MockRouter:
    """An EmberZNet standalone router (SoC) at 115200, as darkxst/silabs-firmware-builder's src/zigbee_router builds it: a CLI
    WITHOUT local echo (SL_CLI_LOCAL_ECHO 0). An empty line runs nothing and gets no answer at all - not even the prompt, which
    the CLI prints only after a command ran (platform/service/cli/src/sl_cli.c) - so the gateway's old probe ("\\r\\n") heard
    nothing. A command's answer is in the formats of the SDK's printf strings (core-cli.c, stack-diagnostics.c, counters-cli.c,
    network-steering-cli.c), then the prompt "> "."""

    name = 'zigbee_router'
    BAUD = 115200
    SW_FLOW = False
    EMBERZNET = '8.0.3.0'
    EUI = '8C65A3FFFE0A1B2C'

    def __init__(self, joined=True, children=2):
        self.buf = b''
        self.joined = joined
        self.state = 2 if joined else 0
        self.identify = 0
        self.lines = []          # every command it ran (the tests look at them)
        self.children = [('Sleepy ', 0x7A31 + i, '00124B00123456%02X' % i) for i in range(children)]
        self.neighbors = [(0x0000, 255, 1, 1, 3, '8C65A3FFFE000001'), (0xB1C4, 212, 3, 5, 7, '00158D0001020304')]
        self.counters = [('Mac Rx Bcast', 1203), ('Mac Tx Bcast', 77), ('Mac Rx Ucast', 9914), ('Mac Tx Ucast Success', 9871),
                         ('APS Decrypt Failure', 0)]

    def boot(self):
        return b''

    def feed(self, data):
        out = b''
        for c in data:
            ch = bytes([c])
            if ch in (b'\r', b'\n'):
                line, self.buf = self.buf.decode('latin-1').strip(), b''
                if line:                       # an empty line: nothing at all
                    self.lines.append(line)
                    out += self.run(line).encode() + b'> '
            elif len(self.buf) < 127:
                self.buf += ch
        return out

    def run(self, line):
        w = line.split()
        if line == 'version':
            return 'stack ver. [%s GA build 413]\r\n' % self.EMBERZNET
        if line == 'info':
            node = 0x4F21 if self.joined else 0xFFFE
            pan = 0x1A62 if self.joined else 0
            return ('MFG String: SMLIGHT\r\nAppBuilder MFG Code: 0x1002\r\nnode [(>)%s] chan [%d] pwr [3]\r\n'
                    'panID [0x%04X] nodeID [0x%04X] xpan [0x(>)%s]\r\nparentID [0x%04X] parentRssi [%d]\r\n'
                    'stack ver. [%s GA build 413]\r\nnodeType [0x%02X]\r\nSecurity level [05]\r\n'
                    'network state [%02X] Buffer bytes: 3818 / 4096\r\nEp cnt: 1\r\n'
                    'ep 1 [endpoint enabled, device enabled] nwk [0] profile [0x0104] devId [0x0100] ver [0x01]\r\n'
                    '    in (server) cluster: 0x0000 (Basic)\r\n    in (server) cluster: 0x0003 (Identify)\r\n'
                    'Nwk cnt: 1\r\nnwk 0 [Primary (pro)]\r\n  nodeType [0x02]\r\n  securityProfile [0x05]\r\n'
                    % (self.EUI, 15 if self.joined else 11, pan, node, 'DD11223344556677' if self.joined else '0' * 16,
                       0 if self.joined else 0xFFFF, -48 if self.joined else 0, self.EMBERZNET, 2 if self.joined else 0, self.state))
        if line == 'plugin stack-diagnostics child-table':
            rows = ''.join('%d: %s 0x%04X (>)%s 4 min         3 min 0x00000010 \r\n' % (i, t, n, e) for i, (t, n, e) in enumerate(self.children))
            return '\r\n#  type    id     eui64               timeout         remaining         framecounter\r\n%s\r\n%d of 32 entries used.\r\n' % (rows, len(self.children))
        if line == 'plugin stack-diagnostics neighbor-table':
            nb = self.neighbors if self.joined else []
            rows = ''.join('%d: 0x%04X %d  %d   %d    %d    0x00001234  (>)%s\r\n' % (i, n, q, a, b, g, e) for i, (n, q, a, b, g, e) in enumerate(nb))
            return '\r\n#  id     lqi  in  out  age  framecounter eui\r\n%s\r\n%d of 26 entries used.\r\n' % (rows, len(nb))
        if line == 'plugin counters simple-print':
            return ''.join('%d) %s: %d\r\n' % (i, n, v) for i, (n, v) in enumerate(self.counters))
        if line == 'plugin network-steering start 0':
            if not self.joined:
                self.state = 1
            return 'NWK Steering: Start: 0x00\r\n'
        if line == 'network leave':
            self.joined, self.state = False, 0
            self.children = []
            return 'leave 0x00\r\n'
        if w[:1] == ['write'] and w[1:6] == ['1', '0x0003', '0x0000', '1', '0x21']:
            self.identify = 10
            return 'Identify start: endpoint=1, time=10\r\nIdentify run: endpoint=1, time=10\r\n'
        if line == 'bootloader info':
            return 'Gecko Bootloader v2.05.03\n'
        if line == 'keys print':
            return 'NWK Key: 00112233445566778899AABBCCDDEEFF\r\n'   # made up; the gateway never logs this answer
        return 'No command found\n'

    def tick(self, ms):
        if self.state == 1:          # joining: done after a while; its end devices find it again
            self.joined, self.state = True, 2
            if not self.children:
                self.children = [('Sleepy ', 0x7A31 + i, '00124B00123456%02X' % i) for i in range(2)]
            return b'Join network complete: 0x00\r\n'
        return b''


def personality(mode):
    return {'zigbee_ncp': MockNcp, 'thread_rcp': MockRcp, 'zigbee_router': MockRouter}[mode]()


def personality_for_image(pin):
    """The personality the EFR32 takes once a shipped image (an entry of efr32/third_party_images.json) runs, after a
    check that it is that image's: its mode, the UART speed and flow control its file name says (..._sw_flow_115200.gbl,
    ..._460800.gbl), the stack version. ValueError when they disagree."""
    import re as _re
    p = personality(pin['mode'])
    name = pin['file']
    baud = int(_re.search(r'_([0-9]{5,7})\.gbl$', name).group(1))
    if baud != p.BAUD or ('_sw_flow_' in name) != p.SW_FLOW:
        raise ValueError('%s: %d baud%s, the %s personality is %d%s' % (name, baud, ' with software flow control' if '_sw_flow_' in name else '',
                                                                      pin['mode'], p.BAUD, ' with software flow control' if p.SW_FLOW else ''))
    have = getattr(p, 'EMBERZNET', None) or p.VERSION.split('/')[1].split('_')[0]
    if have != pin['version']:
        raise ValueError('%s is %s %s, the personality says %s' % (name, pin['product'], pin['version'], have))
    return p


def modes_selftest(binary):
    """The personalities against the gateway's own detection (the native test binary's --classify mode)."""
    fails = 0

    def check(c, what):
        nonlocal fails
        if not c:
            fails += 1
        print('  %s %s' % ('ok  ' if c else 'FAIL', what))

    # first, on their own (written from PROTOCOL.md 14.8, independently of the C code)
    ncp, rcp = MockNcp(), MockRcp()
    back = ncp.feed(bytes.fromhex('1ac038bc7e'))
    check(back == ash_frame([0xC1, 0x02, 0x0B]), 'the NCP answers the ASH reset with RSTACK')
    check(any(f[:3] == bytes([0x81, 0x06, 0x02]) for f in hdlc_frames(rcp.feed(hdlc_frame([0x81, 0x02, 0x02])))),
          'the RCP answers PROP_VALUE_GET(NCP_VERSION)')
    flow = MockNcp(window=100)
    check(flow.feed(ash_frame([0x00, 0x42] + [0x55] * 120)).endswith(b'\x13') and flow.tick(10) == b'\x11',
          'the NCP with a small window says XOFF, then XON')
    # (shipped) the personalities are those of the images the release ships (efr32/third_party_images.json)
    import json as _json
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'efr32', 'third_party_images.json')) as fh:
        raw = _json.load(fh)
    pins = raw['images'] + raw.get('variants', [])   # (variants) ZIGMon's own builds run as their mode's personality too
    for pin in pins:
        try:
            per = personality_for_image(pin)
            check(True, '%s: %s %s at %d%s' % (pin['file'], pin['product'], pin['version'], per.BAUD,
                                               ', software flow control' if per.SW_FLOW else ''))
        except ValueError as x:
            check(False, str(x))
    ver = ash_xor(bytes([0x00, 0x00, 0x00, 0x0D]))       # EZSP version, the legacy frame (seq 0, wants 13)
    body = ash_frame(bytes([0x00]) + ver)
    got = [f for f in MockNcp().feed(body).split(b'\x7e') if f]
    dec = None
    for f in got:
        raw, esc = bytearray(), False
        for c in f:
            if c == 0x7D:
                esc = True
                continue
            raw.append(c ^ 0x20 if esc else c)
            esc = False
        if raw and raw[0] & 0x80 == 0:
            dec = ash_xor(bytes(raw[1:-2]))
    check(dec is not None and dec[3] == MockNcp.EZSP_PROTOCOL and dec[4] == 2 and dec[5:7] == bytes([0x30, 0x80]),
          'the NCP answers EZSP version: protocol 16, EmberZNet 8.0.3.0 (%r)' % (dec,))
    print('mockefr32: the NCP, RCP and router personalities against the gateway\'s detection (%s --classify)' % os.path.basename(binary))
    p = subprocess.Popen([binary, '--classify'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    spinel_req = ash_rst = router_probe = None
    for _ in range(3):
        k, v = p.stdout.readline().decode().split()
        if k == 'SPINEL_REQ':
            spinel_req = bytes.fromhex(v)
        elif k == 'ROUTER_PROBE':
            router_probe = bytes.fromhex(v)
        else:
            ash_rst = bytes.fromhex(v)
    check(ash_rst == bytes.fromhex('1ac038bc7e'), 'the gateway sends the ASH reset of PROTOCOL.md 14.6')
    check(hdlc_frames(spinel_req) == [bytes([0x81, 0x02, 0x02])], 'the gateway sends Spinel GET(NCP_VERSION), its FCS good')

    def ask(data):
        p.stdin.write((data.hex() + '\n').encode())
        p.stdin.flush()
        return dict(kv.split('=', 1) for kv in p.stdout.readline().decode().strip().split(' ', 5))

    r = ask(MockNcp().feed(ash_rst))
    check(r['fw'] == 'ezsp' and r['ash_reset'] == '11', 'an NCP is detected (EZSP/ASH, reset code 0x0B): %r' % r)
    r = ask(MockRcp().boot() + MockRcp().feed(spinel_req))
    check(r['fw'] == 'spinel' and r['spinel'] == '1' and MockRcp.VERSION.startswith(r['version']) and '2.5.3.0' in r['version'],
          'an RCP is detected, its version read (OpenThread 2.5.3.0; the gateway keeps 63 characters): %r' % r)
    # (radio modes) the router's CLI has no echo: an empty line (the old probe) gets nothing at all - it was only "assumed"
    check(MockRouter().feed(b'\r\n') == b'', 'a router says nothing to an empty line (no echo, no prompt)')
    rt = MockRouter()
    r = ask(rt.feed(router_probe))
    check(r['router'] == '1' and r['version'] == '8.0.3.0 GA build 413' and rt.lines == ['version'],
          'the gateway asks the router "version": its console answers, the stack version read: %r' % r)
    r = ask(GeckoBootloader().feed(b'\r\n'))
    check(r['fw'] == 'bootloader' and r['cli'] == '0' and r['router'] == '0', 'the bootloader is not taken for a router\'s console: %r' % r)
    r = ask(GeckoBootloader().feed(router_probe))
    check(r['router'] == '0', 'nor its answer to the router probe: %r' % r)
    r = ask(MockNcp().feed(router_probe))
    check(r['router'] == '0', 'an NCP is no router: %r' % r)
    r = ask(MockEfr32().feed(ash_rst))
    check(r['fw'] in ('none', 'other') and r['spinel'] == '0' and r['ash_reset'] == '-1', 'ZIGMon radio says nothing to an ASH reset: %r' % r)
    r = ask(MockNcp().feed(spinel_req))
    check(r['spinel'] == '0', 'an NCP is no RCP: %r' % r)
    p.stdin.close()
    p.wait(timeout=10)
    print('mockefr32 (radio modes): %s' % ('OK' if not fails else '%d failure(s)' % fails))
    return fails


# ---- the self-test -------------------------------------------------------------------------------------
class Client:
    """The gateway's side, written from PROTOCOL.md 14."""

    def __init__(self, dev):
        self.dev, self.seq, self.rx, self.events = dev, 0, Deframer(), []

    def call(self, t, payload=b''):
        seq = self.seq
        self.seq = (self.seq + 1) & 0xFF
        for f in self.rx.feed(self.dev.feed(frame(t, seq, payload))):
            if f[0] == t | 0x80 and f[1] == seq:
                return f[2]
            self.events.append(f)
        return None

    def tick(self, ms):
        self.events += self.rx.feed(self.dev.tick(ms))


def selftest(binary=None):
    fails = 0

    def check(c, what):
        nonlocal fails
        if not c:
            fails += 1
            print('  FAIL', what)

    print('mockefr32: the simulator against a client from PROTOCOL.md 14')
    d = MockEfr32()
    c = Client(d)
    c.events += c.rx.feed(d.take())
    check(c.events and c.events[0][0] == EV_BOOT, 'boot event')
    a = c.call(PING, b'ZGMN')
    check(a == b'\x00ZGMN', 'ping')
    a = c.call(INFO)
    check(a and a[0] == 0 and len(a) == 1 + 49 + 55 and a[2:5] == bytes(VERSION) and struct.unpack_from('<h', a, 13)[0] == TX_UNSET, 'info: %r' % a)
    a = c.call(SELFTEST, struct.pack('<BH', 40, 1000))
    check(a and a[0] == 0 and len(a) == 1 + 22 + 2 and struct.unpack_from('<H', a, 3)[0] == 4000, 'selftest: %r' % a)
    check(c.call(BLE_SCAN, struct.pack('<BBHbHB', 1, 7, 30, -90, 0, 1) + bytes([2, 0xA4, 0xC1])) == b'\x00', 'ble scan')
    check(d.hear_adv(37, -60, bytes.fromhex('a4c138123456'), bytes.fromhex('020106')), 'advert passed')
    check(not d.hear_adv(37, -60, bytes.fromhex('112233445566'), b'\x02\x01\x06'), 'filtered')
    check(not d.hear_adv(37, -95, bytes.fromhex('a4c138123456'), b'\x02\x01\x06'), 'too weak')
    c.tick(1)
    advs = [e for e in c.events if e[0] == EV_ADV]
    check(len(advs) == 1 and advs[0][2][3:9] == bytes.fromhex('a4c138123456'), 'ADV event')
    a = c.call(GFSK_CFG, struct.pack('<BIBIBBH', 1, 160000, 32, 0x147A258C, 9, 0, 8))
    check(a and a[0] == 0 and a[1] == 1 and struct.unpack('<I', a[2:6])[0] == 200000, 'gfsk cfg: nearest PHY %r' % a)
    check(c.call(GFSK_RX, struct.pack('<HB', 50, 2) + bytes([9, 40])) == b'\x00', 'gfsk rx')
    check(d.hear_gfsk(40, -70, bytes(range(9))) and not d.hear_gfsk(41, -70, b'x'), 'gfsk heard')
    check(c.call(ENERGY, struct.pack('<BBBBHH', 1, 0, 83, 1, 400, 500)) == b'\x00', 'energy on')
    c.events = []
    c.tick(1)
    en = [e for e in c.events if e[0] == EV_ENERGY]
    check(en and en[0][2][2] == 84 and len(en[0][2]) == 3 + 168, 'a sweep of 84 bins')
    check(c.call(BLE_ADV, struct.pack('<BBHHB', 0, 7, 20, 5, 1) + bytes(6) + bytes([2, 3]) + b'\x02\x01\x06') == b'\x00', 'adv')
    c.events = []
    for _ in range(10):
        c.tick(20)
    td = [e for e in c.events if e[0] == EV_TXDONE]
    check(td and struct.unpack('<BHB', td[0][2]) == (1, 5, 0), 'tx done after 5 events')
    check(c.call(0x7E) == bytes([ST_UNKNOWN]), 'unknown request')
    seqs = [e[1] for e in c.events]
    check(all((b - a) & 0xFF == 1 for a, b in zip(seqs, seqs[1:])), 'event seqs count up')

    print('mockefr32: the Gecko bootloader: menu, XMODEM-CRC, a good and a damaged .gbl')
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'efr32', 'tools'))
    import gbl
    img = gbl.create(os.urandom(3000), 0x08006000, version=1)
    for damaged in (False, True):
        bl = GeckoBootloader()
        check(b'Gecko Bootloader' in bl.feed(b'\r\n'), 'menu')
        out = bl.feed(b'1')
        check(out.endswith(b'C'), 'C handshake')
        data = bytearray(img)
        if damaged:
            data[500] ^= 1
        blocks = [bytes(data[i:i + 128]).ljust(128, b'\xff') for i in range(0, len(data), 128)]
        for n, blk in enumerate(blocks, 1):
            pk = bytes([1, n & 0xFF, 255 - (n & 0xFF)]) + blk + struct.pack('>H', crc_xmodem(blk))
            check(bl.feed(pk) == b'\x06', 'block %d acked' % n)
        res = bl.feed(b'\x04')
        check((b'upload complete' in res) != damaged, 'upload %s' % ('refused' if damaged else 'complete'))

    if binary:
        print('mockefr32: the ESP32\'s own protocol code (%s --drive) against the simulator' % os.path.basename(binary))
        # line protocol: the binary says "TX <hex>" (bytes for the EFR32) or "TICK <ms> [adv]" (time passes, an
        # advert is heard) and gets "RX <hex>" (what the EFR32 sent back); it ends with "RESULT <words>"
        d = MockEfr32(seed=3)
        p = subprocess.Popen([binary, '--drive'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        boot = d.take()
        done = None
        for _ in range(5000):
            line = p.stdout.readline().decode().strip()
            if not line:
                break
            if line.startswith('RESULT '):
                done = line[7:]
                break
            if line.startswith('TX '):
                back = d.feed(bytes.fromhex(line[3:]))
            elif line.startswith('TICK '):
                parts = line.split()
                if 'adv' in parts:
                    d.hear_adv(38, -55, bytes.fromhex('a4c138aabbcc'), bytes.fromhex('0201060a16d2fc4002c409'))
                back = boot + d.tick(int(parts[1]))
                boot = b''
            else:
                continue
            p.stdin.write(('RX %s\n' % back.hex()).encode())
            p.stdin.flush()
        p.stdin.close()
        p.wait(timeout=10)
        check(done == 'OK', 'the driver says %r' % done)

    print('mockefr32: %s' % ('OK' if not fails else '%d failure(s)' % fails))
    return fails


if __name__ == '__main__':
    if len(sys.argv) >= 3 and sys.argv[1] == '--modes-selftest':
        sys.exit(1 if modes_selftest(sys.argv[2]) else 0)
    if len(sys.argv) >= 2 and sys.argv[1] == '--selftest':
        sys.exit(1 if selftest(sys.argv[2] if len(sys.argv) > 2 else None) else 0)
    print(__doc__)
