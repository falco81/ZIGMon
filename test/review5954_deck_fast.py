#!/usr/bin/env python3
"""5.95.4: a pressed tile on a Core2 is drawn again at once, and its picture goes in as few calls as fit.

  * the states go to the gateway as soon as anything in the house changed, not after the ticker's 3 s;
  * a tile's picture: as many packed rows per call as fit into the piece (a flat tile: one call, it was six), still
    under the piece, the pixels the same as drawn (unpacked as the gateway does: deck_image.h rleDecode); a picture
    that does not pack goes raw, in pieces as before.

    python3 test/review5954_deck_fast.py

Fails before 5.95.4 (six calls for a flat tile; the states after 3 s).
"""
import base64
import random
import struct
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
import zigmon  # noqa: E402

bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


def unrle(data, px):
    out, i = [], 0
    while i < len(data):
        c = data[i]; i += 1
        if c < 128:
            for _ in range(c + 1):
                out.append(data[i] | data[i + 1] << 8); i += 2
        else:
            v = data[i] | data[i + 1] << 8; i += 2
            out += [v] * (c - 126)
    assert len(out) == px, (len(out), px)
    return out


class Fake(object):
    ESP_DECK_IMG_GAP_S = 0.0
    ESP_DECK_TICK_S = 3.0
    ESP_DECK_TICK_MIN_S = 0.1

    def __init__(self):
        self.calls = []
        self._stop = threading.Event()

    def _esp_call(self, row, method, path, body):
        self.calls.append(body)


def send(pic, piece=5200):
    f = Fake()
    n = zigmon.EspGateways._esp_deck_img_send(f, {'id': 'x'}, 3, {'page': 0, 'tile': 1, 'id': 'light:a'}, pic, 7, piece)
    got = [0] * (pic['w'] * pic['h'])
    for b in f.calls:
        data = base64.b64decode(b['data'])
        assert len(data) <= piece, len(data)
        rows = unrle(data, b['rows'] * pic['w']) if b['fmt'] == 'rgb565le-rle' else \
            list(struct.unpack('<%dH' % (b['rows'] * pic['w']), data))
        got[b['y'] * pic['w']:(b['y'] + b['rows']) * pic['w']] = rows
    return n, f.calls, got


def pic_of(vals, w, h):
    return {'w': w, 'h': h, 'px': struct.pack('<%dH' % (w * h), *vals)}


w, h = 151, 101                                    # a 2 x 2 tile on the Core2's screen
flat = [0x2104] * (w * h)
for y in range(30, 60):                            # a label and an icon: a few colours
    for x in range(20, 120):
        flat[y * w + x] = 0xFFFF if (x // 7 + y // 5) % 2 else 0x07E0
n, calls, got = send(pic_of(flat, w, h))
check(n == 1 and len(calls) == 1, 'a tile of flat colours goes in one call: %d' % n)
check(got == flat, 'its pixels as drawn')
check(calls[0]['fmt'] == 'rgb565le-rle' and calls[0]['y'] == 0 and calls[0]['rows'] == h, 'packed, every row')

random.seed(5)
noise = [random.randrange(65536) for _ in range(w * h)]
n, calls, got = send(pic_of(noise, w, h))
check(got == noise, 'a picture that does not pack: its pixels as drawn')
check(all(c['fmt'] == 'rgb565le' for c in calls) and n == -(-h // (5200 // (w * 2))), 'raw, in pieces as before: %d' % n)

half = flat[:w * 50] + noise[w * 50:]
n, calls, got = send(pic_of(half, w, h))
check(got == half and n < 1 + -(-51 // (5200 // (w * 2))) + 1, 'half packs, half not: the pixels, %d calls' % n)

# the states: at once after a change in the house
class Tick(Fake):
    def __init__(self):
        Fake.__init__(self)
        self.seq = 0
        self._change = threading.Condition()
        self.pushed = []

    def esp_rows(self):
        return [{'id': 'g', 'deck_pages': [{}]}]

    def _esp_rt_of(self, gid):
        return {'online': True, 'deck_sent': 1}

    def esp_deck_board(self, r, rt):
        return True

    def _esp_deck_push_safe(self, r, rt):
        self.pushed.append(time.monotonic())

    wait_for_change = zigmon.Daemon.wait_for_change if hasattr(zigmon, 'Daemon') else None


import inspect  # noqa: E402
cls = next(c for _n, c in inspect.getmembers(zigmon, inspect.isclass) if 'wait_for_change' in c.__dict__)
Tick.wait_for_change = cls.wait_for_change
t = Tick()
th = threading.Thread(target=zigmon.EspGateways._esp_deck_ticker, args=(t,), daemon=True)
th.start()
time.sleep(0.5)
before = len(t.pushed)
t0 = time.monotonic()
with t._change:
    t.seq += 1
    t._change.notify_all()
time.sleep(0.6)
after = [x for x in t.pushed[before:] if x >= t0]
check(after and after[0] - t0 < 0.4, 'a change in the house: the states sent at once (%s)' % (
    '%.2f s' % (after[0] - t0) if after else 'not within 0.6 s'))
t._stop.set()
with t._change:
    t._change.notify_all()

# the deck / screens a gateway lost (a restart ZIGMon's hello missed): seen within ESP_HOLDS_CHECK_S, sent again
class Holds(Fake):
    ESP_HOLDS_CHECK_S = 30.0

    def __init__(self, answer):
        Fake.__init__(self)
        self.answer = answer

    def _esp_call(self, row, method, path):
        self.calls.append(path)
        if isinstance(self.answer, Exception):
            raise self.answer
        return 200, self.answer


hold = zigmon.EspGateways._esp_still_holds
h1 = Holds({'have': False, 'rev': 0}); rt = {}
check(hold(h1, {'name': 'g'}, rt, 'deck', '/m/deck/status', 2) is False, 'a gateway that lost its deck: sent again')
check(hold(h1, {'name': 'g'}, rt, 'deck', '/m/deck/status', 2) is True and len(h1.calls) == 1, 'asked at most every 30 s')
check(hold(Holds({'have': True, 'rev': 2}), {'name': 'g'}, {}, 'deck', '/m/deck/status', 2) is True, 'one that holds it: nothing')
check(hold(Holds({'have': True, 'rev': 1}), {'name': 'g'}, {}, 'screens', '/m/screen/status', 2) is False, 'an older rev: sent again')
check(hold(Holds(zigmon.EspError('http', 'not found', 404)), {'name': 'g'}, {}, 'deck', '/m/deck/status', 2) is True, 'no answer: left as it is')
check(hold(Holds({'ok': True}), {'name': 'g'}, {}, 'screens', '/m/x/status', 2) is True, 'an answer without "have": left')

print('review5954 deck tiles at once: ' + ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
