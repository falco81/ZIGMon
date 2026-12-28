"""(1.15.5) A clean flash starts with every module off; a gateway that ran before keeps its modules' old defaults.
The gateway built for Linux (esp32/linux, the same sketch) as a real program, three boots on one data folder:
  1. an empty data folder (a clean flash): `modules` lists every module [off]; `led enable` switches one on;
  2. the same folder again: the LED stays on, Yeelock stays off (the first boot's decision is kept);
  3. the folder an older firmware left (its health record, no "modfresh" key: that key dropped from nvs.bin): the
     modules an update keeps on by default (Yeelock, the status LED) are on, as before 1.15.5.
    python3 test/review5940_gw_fresh.py < /dev/null
Port 20395. Every name and number here is made up.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-fresh-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def until(fn, secs=10.0):
    end = time.time() + secs
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.1)
    return False


print('the Linux build')
env = dict(os.environ, OUT=str(Path(os.environ.get('TMPDIR', '/tmp')) / 'zigmon-gw-linux-test'))
r = subprocess.run(['bash', str(HERE / 'esp32' / 'linux' / 'build.sh')], capture_output=True, text=True, env=env)
if not check(r.returncode == 0, 'esp32/linux/build.sh: %s' % (r.stdout[-2000:] + r.stderr[-2000:])):
    sys.exit(1)
BIN = r.stdout.strip().splitlines()[-1]
DATA = W / 'gw'
DATA.mkdir()
ACT = W / 'act'
ACT.mkdir()
(ACT / 'trigger').write_text('[mmc0] none\n')
(ACT / 'brightness').write_text('0\n')


class Gw:
    def __init__(self):
        genv = dict(os.environ, ZGW_DATA=str(DATA), ZGW_HTTPS_PORT='20395', ZGW_HTTP_PORT='0', ZGW_ACT_LED=str(ACT),
                    ZGW_MAC_SALT='review5940')
        self.p = subprocess.Popen([BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=genv)
        self.lines = []
        threading.Thread(target=self._read, daemon=True).start()
        check(until(lambda: 'ZIGMon Gateway CLI' in self.out(), 20), 'the CLI never came: %s' % self.out()[-800:])

    def _read(self):
        for line in self.p.stdout:
            self.lines.append(line.decode(errors='replace'))

    def out(self):
        return ''.join(self.lines)

    def cli(self, line):
        self.p.stdin.write((line + '\n').encode())
        self.p.stdin.flush()

    def modules(self):
        n0 = len(self.out())
        self.cli('modules')
        until(lambda: 'localrules' in self.out()[n0:], 5)
        time.sleep(0.4)
        got = {}
        for l in self.out()[n0:].splitlines():
            m = re.match(r'^([a-z0-9]+) \d+\.\d+\.\d+ - ', l)
            if m:
                got[m.group(1)] = not l.rstrip().endswith('[off]')
        return got

    def stop(self):
        self.p.terminate()
        try:
            self.p.wait(8)
        except subprocess.TimeoutExpired:
            self.p.kill()
            self.p.wait(5)


def drop_key(ns, key):
    """nvs.bin (esp32/linux/src/nvs.cpp): magic, then [ns][key][type u32][len u32][bytes] records; one dropped."""
    f = DATA / 'nvs.bin'
    b = f.read_bytes()
    out, p = bytearray(b[:4]), 4

    def s():
        nonlocal p
        n = struct.unpack_from('<I', b, p)[0]
        v = b[p + 4:p + 4 + n]
        p += 4 + n
        return v
    found = False
    while p < len(b):
        start = p
        a, k = s(), s()
        p += 4
        ln = struct.unpack_from('<I', b, p)[0]
        p += 4 + ln
        if a == ns.encode() and k == key.encode():
            found = True
            continue
        out += b[start:p]
    f.write_bytes(bytes(out))
    return found


try:
    print('1. a clean flash')
    g = Gw()
    m1 = g.modules()
    check(len(m1) >= 8, 'the modules list: %r' % m1)
    check(not any(m1.values()), 'a clean flash: modules on: %r' % [k for k, v in m1.items() if v])
    g.cli('led enable')
    check(until(lambda: 'led is on' in g.out(), 5), 'led enable: %s' % g.out()[-300:])
    time.sleep(0.5)
    g.stop()

    print('2. the same folder again')
    g = Gw()
    m2 = g.modules()
    check(m2.get('led') is True, 'the LED switched on stays on: %r' % m2)
    check(m2.get('yeelock') is False and not any(v for k, v in m2.items() if k != 'led'),
          'the first boot\'s decision is kept: on %r' % [k for k, v in m2.items() if v])
    g.stop()

    print('3. a gateway an older firmware left')
    check(drop_key('zgw', 'modfresh'), 'nvs.bin had no "modfresh" key')
    g = Gw()
    m3 = g.modules()
    check(m3.get('yeelock') is True and m3.get('led') is True, 'an update keeps the old defaults: %r' % m3)
    g.stop()
finally:
    try:
        g.stop()
    except Exception:                                       # noqa: BLE001
        pass

if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review5940_gw_fresh: all good')
