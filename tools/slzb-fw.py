#!/usr/bin/env python3
"""Pack a TI CC26xx/CC13xx Zigbee image (Intel hex, as Koenkk/Z-Stack-firmware publishes them) into the
SMLIGHT "SLZBv1" format that SLZB OS takes for its Zigbee radio, and check such a file.

    python3 tools/slzb-fw.py pack  router.hex  router_slzb.bin
    python3 tools/slzb-fw.py info  router_slzb.bin

The format, as SMLIGHT's own images on updates.smlight.tech have it (checked byte for byte: unpacking one of
them and packing it again gives the same file):

    byte 0      1 (the format's version)
    byte 1      number of segments, N
    bytes 2-5   "SLZB"
    N x 12      per segment, big-endian: flash address (4), length (4), CRC-32 of its bytes (4)
    then        the segments' bytes, one after another

SMLIGHT's images have two segments - the program from address 0 and the CCFG block at the top of the flash
(0x57FA8, 0x58 bytes on a CC2652P) - so "pack" fills the small gaps inside the program with 0xFF (what an
erased flash reads) and writes the same two. The CCFG comes from the hex as it is: it holds the bootloader's
settings, so an image whose CCFG differs from the radio's is worth a second look before flashing it.
"""
import argparse
import struct
import sys
import zlib

MAGIC = b'SLZB'


def read_hex(path):
    """{address: byte} from an Intel hex file. A line with a wrong checksum stops it."""
    mem = {}
    base = 0
    with open(path) as f:
        for no, line in enumerate(f, 1):
            line = line.strip()
            if not line:
                continue
            if not line.startswith(':'):
                raise ValueError(f'line {no}: not Intel hex')
            rec = bytes.fromhex(line[1:])
            if len(rec) < 5 or len(rec) != rec[0] + 5:
                raise ValueError(f'line {no}: wrong length')
            if sum(rec) & 0xff:
                raise ValueError(f'line {no}: wrong checksum')
            n, addr, kind, data = rec[0], (rec[1] << 8) | rec[2], rec[3], rec[4:4 + rec[0]]
            if kind == 0:
                for i, b in enumerate(data):
                    mem[base + addr + i] = b
            elif kind == 1:
                break
            elif kind == 2:
                base = int.from_bytes(data, 'big') << 4
            elif kind == 4:
                base = int.from_bytes(data, 'big') << 16
    if not mem:
        raise ValueError('no data in the hex file')
    return mem


def segments(mem, ccfg_at=0x57FA8):
    """[(address, bytes)]: the program from 0 with its gaps filled with 0xFF, then what lies from ccfg_at up."""
    low = [a for a in mem if a < ccfg_at]
    high = sorted(a for a in mem if a >= ccfg_at)
    out = []
    if low:
        end = max(low) + 1
        buf = bytearray(b'\xff' * end)
        for a in low:
            buf[a] = mem[a]
        out.append((0, bytes(buf)))
    if high:
        if high[-1] - high[0] + 1 != len(high):
            raise ValueError('the CCFG block has gaps')
        out.append((high[0], bytes(mem[a] for a in high)))
    return out


def pack(segs):
    if not 0 < len(segs) < 256:
        raise ValueError('1 to 255 segments')
    head = bytes([1, len(segs)]) + MAGIC
    for addr, data in segs:
        head += struct.pack('>III', addr, len(data), zlib.crc32(data))
    return head + b''.join(d for _, d in segs)


def unpack(blob):
    """[(address, bytes)] from an SLZBv1 file, every length and CRC checked."""
    if len(blob) < 6 or blob[0] != 1 or blob[2:6] != MAGIC:
        raise ValueError('not an SLZBv1 file')
    n = blob[1]
    p = 6 + 12 * n
    if n == 0 or len(blob) < p:
        raise ValueError('a short header')
    out = []
    for i in range(n):
        addr, length, crc = struct.unpack('>III', blob[6 + 12 * i:18 + 12 * i])
        data = blob[p:p + length]
        if len(data) != length:
            raise ValueError(f'segment {i}: short')
        if zlib.crc32(data) != crc:
            raise ValueError(f'segment {i}: wrong CRC')
        out.append((addr, data))
        p += length
    if p != len(blob):
        raise ValueError('bytes after the last segment')
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('pack', help='Intel hex -> SLZBv1')
    p.add_argument('hex')
    p.add_argument('out')
    i = sub.add_parser('info', help='check an SLZBv1 file and list its segments')
    i.add_argument('file')
    a = ap.parse_args(argv)
    try:
        if a.cmd == 'pack':
            segs = segments(read_hex(a.hex))
            blob = pack(segs)
            if unpack(blob) != segs:
                raise ValueError('the packed file does not read back the same')
            with open(a.out, 'wb') as f:
                f.write(blob)
            print(f'{a.out}: {len(blob)} bytes')
        else:
            with open(a.file, 'rb') as f:
                segs = unpack(f.read())
            print(f'{a.file}: SLZBv1, {len(segs)} segment(s), CRCs ok')
        for addr, data in segs:
            print(f'  0x{addr:05x}  {len(data)} bytes  crc32 {zlib.crc32(data):08x}')
    except (OSError, ValueError) as e:
        print(f'slzb-fw: {e}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
