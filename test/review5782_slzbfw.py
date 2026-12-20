#!/usr/bin/env python3
"""(5.78.2) tools/slzb-fw.py packs an Intel hex image into SMLIGHT's SLZBv1 format (version 1, segment count,
"SLZB", per segment address/length/CRC-32 big-endian, then the bytes), filling gaps in the program with 0xFF and
keeping the CCFG block as its own segment; it refuses a file with a wrong CRC, a bad magic or bytes left over;
and the SLZB-06U router image in firmware/ reads back as two segments with good CRCs and a CCFG block.

    python3 test/review5782_slzbfw.py < /dev/null

The hex here is made up.
"""
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
TOOL = HERE / 'tools' / 'slzb-fw.py'
FW = HERE / 'firmware' / 'slzb-06u' / 'CC1352P2_CC2652P_launchpad_router_20250403_slzb.bin'
bad = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        bad.append(what)


def rec(addr, kind, data):
    b = bytes([len(data), (addr >> 8) & 0xff, addr & 0xff, kind]) + data
    return ':' + (b + bytes([(-sum(b)) & 0xff])).hex().upper()


check(TOOL.is_file(), 'tools/slzb-fw.py is there')
if bad:
    sys.exit(1)
sys.path.insert(0, str(TOOL.parent))
import importlib.util
spec = importlib.util.spec_from_file_location('slzbfw', TOOL)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

prog1 = bytes(range(16))
prog2 = b'\xaa\xbb\xcc\xdd'
ccfg = bytes(range(0x58))
lines = [rec(0, 0, prog1), rec(0x14, 0, prog2),                 # a 4-byte gap at 0x10
         rec(0, 4, b'\x00\x05'), rec(0x7fa8, 0, ccfg[:32]),     # 0x57FA8 through an extended address
         rec(0x7fc8, 0, ccfg[32:64]), rec(0x7fe8, 0, ccfg[64:]),
         rec(0, 1, b'')]
with tempfile.TemporaryDirectory() as d:
    hx = Path(d) / 'a.hex'
    hx.write_text('\n'.join(lines) + '\n')
    out = Path(d) / 'a.bin'
    r = subprocess.run([sys.executable, str(TOOL), 'pack', str(hx), str(out)], capture_output=True, text=True,
                       stdin=subprocess.DEVNULL, timeout=60)
    check(r.returncode == 0 and out.is_file(), 'pack writes the file')
    blob = out.read_bytes() if out.is_file() else b''
    prog = prog1 + b'\xff' * 4 + prog2
    want = (bytes([1, 2]) + b'SLZB'
            + struct.pack('>III', 0, len(prog), zlib.crc32(prog))
            + struct.pack('>III', 0x57FA8, 0x58, zlib.crc32(ccfg)) + prog + ccfg)
    check(blob == want, 'the layout: header, two segments, gap filled with 0xFF, CCFG on its own')
    check(m.unpack(want) == [(0, prog), (0x57FA8, ccfg)], 'unpack reads it back')
    for name, mangled in [('a wrong CRC', want[:-1] + bytes([want[-1] ^ 1])),
                          ('a bad magic', want[:2] + b'SLZC' + want[6:]),
                          ('bytes left over', want + b'\x00'),
                          ('a short file', want[:20])]:
        try:
            m.unpack(mangled)
            check(False, f'{name} is refused')
        except ValueError:
            check(True, f'{name} is refused')
    hx.write_text(lines[0][:-2] + '00\n')
    r = subprocess.run([sys.executable, str(TOOL), 'pack', str(hx), str(out)], capture_output=True, text=True,
                       stdin=subprocess.DEVNULL, timeout=60)
    check(r.returncode == 1 and 'checksum' in r.stderr, 'a hex line with a wrong checksum stops it')

check(FW.is_file(), 'the SLZB-06U router image is in firmware/slzb-06u')
if FW.is_file():
    segs = m.unpack(FW.read_bytes())
    check([a for a, _ in segs] == [0, 0x57FA8] and len(segs[1][1]) == 0x58,
          'it is the program from 0 and the CCFG block, CRCs good')
    check(b'20250403' in segs[0][1], 'it is build 20250403')
    r = subprocess.run([sys.executable, str(TOOL), 'info', str(FW)], capture_output=True, text=True,
                       stdin=subprocess.DEVNULL, timeout=60)
    check(r.returncode == 0 and 'CRCs ok' in r.stdout, 'info says so')

print('FAILED: %d' % len(bad) if bad else 'all ok')
sys.exit(1 if bad else 0)
