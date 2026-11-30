#!/usr/bin/env python3
"""The watts after a switch (for ZIGMon for Stream Deck 1.3.5): a socket switched on shows what it
draws within about two seconds, not a poll round (plug_poll_interval, 15 s) later.

A Shelly's meter measures over about a second, so the confirming read a third of a second after the
switch has the relay right and the watts not: a lamp switched on still read 0 W, one switched off its
old watts, until the next round of polls. Now one more read goes PLUG_SETTLE_S after the switch -
only when the watts read do not fit the relay, and never more than that one:

  * on at 0 W -> read again ~2 s after the switch, and the real watts are there before 3 s;
  * the watts already fit the relay -> no read beyond the confirming one;
  * switched again meanwhile -> that switch's own reads, not this one;
  * a socket that says no watts -> no extra read.

    PYTHONPATH=. python3 test/plug_settle.py < /dev/null

No broker, socket or web server is needed: the box is a stand-in whose meter lags its relay by a second.
"""
import os
import sys
import time
import types
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.argv = ['zigmon']
import zigmon                                            # noqa: E402

zigmon.load_config()
DB = '/tmp/zigmon-plug-settle-check.db'
for ext in ('', '-wal', '-shm'):
    try:
        os.remove(DB + ext)
    except OSError:
        pass
zigmon.CONFIG.update({'db_file': DB, 'api_port': 19762, 'token_file': '/tmp/zigmon-plug-settle-token',
                      'plugs': [], 'sensors': [], 'pin': '1234'})
bad = []


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        bad.append(what)


d = zigmon.Daemon()


class Box:
    """A socket's box: its relay obeys at once, its meter says the new load a second later."""
    def __init__(self, watts, meters=True):
        self.watts, self.meters = watts, meters
        self.reads = []

    def read(self, p):
        now = time.time()
        self.reads.append(now)
        settled = now - p.output_at >= 1.0
        on = p.output == 1
        flat = {'switch.output': on}
        if self.meters:
            flat['switch.apower'] = (self.watts if on else 0.0) if settled else (0.0 if on else self.watts)
        p.flat = flat
        return p


def socket(box):
    p = types.SimpleNamespace(name='W-Lampicka', cfg={'host': '127.0.0.%d' % (len(d.plugs) + 2)}, output=0,
                              output_at=0.0, flat={'switch.output': False, 'switch.apower': 0.0})
    d.plugs[p.name + p.cfg['host']] = p
    return p


def switch_on(p, box):
    d.poll_plug = lambda q, force=False: box.read(q)
    p.output, p.output_at = 1, time.time()
    t0 = p.output_at
    d._confirm_poll(p)               # as _plug_switched starts it, here on this thread
    return t0


print('switched on: the watts within about two seconds')
box = Box(41.7)
p = socket(box)
t0 = switch_on(p, box)
watts = (p.flat or {}).get('switch.apower')
check(watts == 41.7, 'the lamp draws 41.7 W after its switch, not the 0 W of before: %r' % watts)
check(len(box.reads) == 2, 'the confirming read and one more: %d' % len(box.reads))
check(box.reads and box.reads[-1] - t0 < 3.0, 'the real watts by 3 s after the switch: %.2f s' % (box.reads[-1] - t0))
check(len(box.reads) == 2 and box.reads[1] - t0 >= d.PLUG_SETTLE_S - 0.05, 'the second read once the meter has caught up')

print('the watts already fit: nothing more')
box = Box(41.7)
p = socket(box)
p.output, p.output_at = 1, time.time() - 5           # switched long ago: the confirming read has the watts
d.poll_plug = lambda q, force=False: box.read(q)
d._confirm_poll(p)
check(len(box.reads) == 1 and p.flat['switch.apower'] == 41.7, 'one read: %d' % len(box.reads))

print('switched off: its old watts go within about two seconds')
box = Box(41.7)
p = socket(box)
p.output, p.output_at = 0, time.time()
d.poll_plug = lambda q, force=False: box.read(q)
d._confirm_poll(p)
check(p.flat['switch.apower'] == 0.0 and len(box.reads) == 2, 'off at 0 W: %r after %d reads' % (p.flat, len(box.reads)))

print('switched again meanwhile: its own reads')
box = Box(41.7)
p = socket(box)
d.poll_plug = lambda q, force=False: box.read(q)
p.output, p.output_at = 1, time.time()
real_sleep = time.sleep


def sleep_and_switch(s):
    real_sleep(s)
    if s >= 1.0:
        p.output_at = time.time()                     # pressed again while the settling read waited


zigmon.time.sleep = sleep_and_switch
try:
    d._confirm_poll(p)
finally:
    zigmon.time.sleep = real_sleep
check(len(box.reads) == 1, 'no read for the switch before: %d' % len(box.reads))

print('a socket without a meter: no extra read')
box = Box(41.7, meters=False)
p = socket(box)
switch_on(p, box)
check(len(box.reads) == 1, 'one read: %d' % len(box.reads))

print()
print('%d failed' % len(bad) if bad else 'all passed')
sys.exit(1 if bad else 0)
