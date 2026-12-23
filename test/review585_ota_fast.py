#!/usr/bin/env python3
"""(5.85.0) Updates from ZIGMon are faster and nothing else changes.

1. One kept HTTPS connection for a run of chunks (EspKeep): 30 signed requests on one connection instead of 30 TLS
   handshakes; a connection the gateway closes without a word (its server's LRU purge for a browser's session) is
   followed by the next request on a new one, every request answered; without keep every request still has its own.
2. The pace: firmware 1.1.0 and newer (their limit is 4 MB a minute after 1 MB at once) are sent 3.5 times the
   contract's 1 MB a minute; older ones, or a version not known, stay at 1 MB a minute; 0 still means no pause.
(test/review5596_esp32_fw.py counts the connections of a whole update through the daemon: the chunks on one.)

Against test/mockesp.py (a real TLS server, signed). Port 21640. Every name and key is made up.

    python3 test/review585_ota_fast.py < /dev/null
"""
import os
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / 'test'))
sys.argv = ['zigmon']
import zigmon                                               # noqa: E402
import mockesp                                              # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


gw = mockesp.FakeGateway(21640, fw='1.7.4').start()
gw.key = os.urandom(32)
pin = zigmon.esp_fingerprint('127.0.0.1', 21640)
key = gw.key.hex()


def hello(keep=None):
    _s, d = zigmon.esp_signed('127.0.0.1', 21640, pin, key, 'GET', '/zigmon/v1/hello', keep=keep, timeout=10.0)
    return d.get('fw')

print('one kept connection')
time.sleep(0.5)                                             # the fingerprint's connection counted first
c0 = gw.conns
oks = sum(1 for _ in range(30) if hello() == '1.7.4')
check(oks == 30 and gw.conns - c0 == 30, 'without keep: %d answers, %d connections (30 and 30 expected)' % (oks, gw.conns - c0))
c0 = gw.conns
keep = zigmon.EspKeep()
oks = sum(1 for _ in range(30) if hello(keep) == '1.7.4')
check(oks == 30 and gw.conns - c0 == 1 and keep.made == 1,
      'with keep: %d answers, %d connections, %d made (30, 1, 1 expected)' % (oks, gw.conns - c0, keep.made))
print('  30 requests: %d connection(s)' % (gw.conns - c0))
keep.close()
check(keep.conn is None, 'closed: the connection still held')

print('the gateway closes it without a word')
gw.close_quiet_every = 5
c0, keep = gw.conns, zigmon.EspKeep()
oks = 0
for _ in range(30):
    try:
        oks += hello(keep) == '1.7.4'
    except zigmon.EspError as e:
        check(False, 'a request failed after a quiet close: %s' % e.words)
        break
check(oks == 30, 'answered %d of 30 with quiet closes' % oks)
check(5 <= keep.made <= 8 and gw.conns - c0 == keep.made, 'quiet closes: %d made, %d connections (about 6 expected)'
      % (keep.made, gw.conns - c0))
print('  30 requests, closed every 5th: %d connections' % keep.made)
keep.close()
gw.close_quiet_every = 0

print('a wrong certificate on a kept connection: refused as before')
keep = zigmon.EspKeep()
try:
    zigmon.esp_signed('127.0.0.1', 21640, '0' * 64, key, 'GET', '/zigmon/v1/hello', keep=keep)
    check(False, 'a wrong pin was accepted on a kept connection')
except zigmon.EspError as e:
    check(e.kind == 'cert' and keep.conn is None, 'a wrong pin: %s %s, kept %r' % (e.kind, e.words, keep.conn))

print('the pace by the firmware it runs')


class Fake:
    ESP_FW_RATE_BPS = zigmon.Daemon.ESP_FW_RATE_BPS
    ESP_FW_RATE_FAST_X = zigmon.Daemon.ESP_FW_RATE_FAST_X
    ESP_FW_RATE_FAST_FROM = zigmon.Daemon.ESP_FW_RATE_FAST_FROM

    def __init__(self, fw):
        self.fw = fw

    def _esp_rt_of(self, _gid):
        return {'hello': {'fw': self.fw}} if self.fw is not None else {}


row = {'id': 'gw-x', 'hello': {}}
base = 1048576 / 60.0
for fw, want in (('1.7.4', 3.5 * base), ('1.1.0', 3.5 * base), ('1.0.5', base), ('1.0.3', base), (None, base), ('bogus', base)):
    got = zigmon.Daemon._esp_fw_rate(Fake(fw), row)
    check(abs(got - want) < 1e-6, 'the pace for %r: %r, %r expected' % (fw, got, want))
f = Fake('1.7.4')
f.ESP_FW_RATE_BPS = 0
check(zigmon.Daemon._esp_fw_rate(f, row) == 0, 'a pace switched off (0) is no pause, whatever it runs')
check(3.5 * base * 60 < 4 * 1048576, 'the faster pace is under the gateway firmware\'s 4 MB a minute')

gw.stop()
if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall good')
