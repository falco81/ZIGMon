#!/usr/bin/env python3
"""ZIGMon radio - tests of tools/gbl.py: the writer's output parsed back, its CRCs, the tags the
Gecko bootloader's parser (platform/bootloader/parser/gbl/btl_gbl_parser.c) expects in that order,
and every damaged file refused. Also checks the built image (build/ or dist/) when there is one."""
import glob
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import gbl  # noqa: E402

fails = 0


def check(cond, what):
    global fails
    if not cond:
        fails += 1
        print('  FAIL', what)


def fake_image(n, props_at=None, version=0x00010203):
    """An image whose vector table word 13 points to application properties (as ours does)."""
    img = bytearray(os.urandom(n))
    if props_at is not None:
        struct.pack_into('<I', img, 13 * 4, 0x08006000 + props_at)
        img[props_at:props_at + 16] = gbl.APP_PROPS_MAGIC
        struct.pack_into('<III', img, props_at + 16, 0x0201, 0, 0)
        struct.pack_into('<III', img, props_at + 28, gbl.APP_TYPES['flex'], version, 0)
        img[props_at + 40:props_at + 56] = b'ZIGMon radio'.ljust(16, b'\0')
    return bytes(img)


print('GBL writer: round trip, CRC, tags')
for n in (1, 3, 4, 128, 0x8000 - 1, 0x8000, 0x8000 + 5, 100_000):
    img = fake_image(max(n, 64), props_at=32 if n >= 64 else None)[:n] if n >= 64 else os.urandom(n)
    out = gbl.create(img, 0x08006000)
    tags = gbl.parse(out)
    names = [t[1] for t in tags]
    check(names[0] == 'HEADER' and names[1] == 'APPLICATION' and names[-1] == 'END', 'tag order %r' % names)
    check(all(x == 'PROG' for x in names[2:-1]), 'only PROG between')
    # the PROG tags are contiguous from the address and hold the image (padded to words with 0xFF)
    data = b''
    addr = 0x08006000
    for tid, name, body in tags:
        if tid == gbl.TAG_PROG:
            check(struct.unpack_from('<I', body)[0] == addr + len(data), 'PROG address')
            data += body[4:]
    check(data[:n] == img and set(data[n:]) <= {0xFF} and len(data) % 4 == 0, 'PROG holds the image (n=%d)' % n)
    # the END CRC: zlib's CRC-32 over the file before it; with it, the residue the bootloader checks
    end = out[-4:]
    check(struct.unpack('<I', end)[0] == zlib.crc32(out[:-4]) & 0xFFFFFFFF, 'END CRC')
    check(zlib.crc32(out) & 0xFFFFFFFF == 0x2144DF1C, 'residue (0xDEBB20E3 before the final xor)')
    hdr = tags[0][2]
    check(struct.unpack('<II', hdr) == (0x03000000, 0), 'HEADER v3, unsigned, unencrypted')

print('GBL writer: the application data comes from the image\'s application properties')
img = fake_image(4096, props_at=512, version=0x00010000)
s = gbl.summary(gbl.create(img, 0x08006000))
check(s['app']['type'] == gbl.APP_TYPES['flex'] and s['app']['version'] == 0x00010000, 'app data %r' % s['app'])
check(s['app']['product_id'].rstrip(b'\0') == b'ZIGMon radio', 'product id')
check(s['start'] == 0x08006000 and s['prog_bytes'] == 4096 and not s['signed'] and not s['encrypted'], 'summary')
s = gbl.summary(gbl.create(os.urandom(256), 0x08006000, version=7))
check(s['app']['type'] == gbl.APP_TYPES['mcu'] and s['app']['version'] == 7, 'no properties: mcu, the version given')

print('GBL reader: damaged files are refused')
good = gbl.create(fake_image(5000, props_at=100), 0x08006000)
for pos in (0, 3, 9, 20, 60, 2000, len(good) - 9, len(good) - 1):
    bad = bytearray(good)
    bad[pos] ^= 0x01
    try:
        gbl.parse(bytes(bad))
        check(False, 'a flipped bit at %d was accepted' % pos)
    except gbl.GblError:
        pass
for cut in (0, 7, 8, 100, len(good) - 4, len(good) - 1):
    try:
        gbl.parse(good[:cut])
        check(False, 'truncated at %d accepted' % cut)
    except gbl.GblError:
        pass
try:
    gbl.parse(struct.pack('<II', gbl.TAG_PROG, 4) + b'\0' * 4)
    check(False, 'no HEADER first accepted')
except gbl.GblError:
    pass

print('the built image')
root = os.path.join(HERE, '..')
for f in sorted(glob.glob(os.path.join(root, 'build', '*.gbl')) + glob.glob(os.path.join(root, 'dist', '*.gbl'))):
    d = open(f, 'rb').read()
    s = gbl.summary(d)
    check(s['start'] == 0x08006000, '%s starts at 0x08006000 (behind the 24 KB bootloader)' % f)
    check(not s['bootloader_upgrade'] and not s['se_upgrade'], '%s carries no bootloader or SE upgrade' % f)
    check(s['app'] and s['app']['product_id'].startswith(b'ZIGMon radio'), '%s is ZIGMon radio' % f)
    check(s['prog_bytes'] < 0x80000, '%s fits 512 KB' % f)
    print('  %s: %d bytes, version 0x%08X' % (os.path.relpath(f, root), len(d), s['app']['version']))

print('GBL: %s' % ('OK' if not fails else '%d failure(s)' % fails))
sys.exit(1 if fails else 0)
