#!/usr/bin/env python3
"""ZIGMon radio - a writer and reader of Silicon Labs GBL (Gecko Bootloader) files, without
Simplicity Commander.

The format (GBL v3, as the Simplicity SDK's platform/bootloader/parser/gbl/btl_gbl_format.h and
btl_gbl_parser.c define it, and Silicon Labs AN1188 describes): a sequence of tags, each
    u32 tag id, u32 length (of what follows), length bytes        (little-endian)
    HEADER      0x03A617EB  u32 version 0x03000000, u32 type (0: neither encrypted nor signed)
    APPLICATION 0xF40A0AF4  ApplicationData_t: u32 type, u32 version, u32 capabilities, u8 productId[16]
    PROG        0xFE0101FE  u32 flash address, then the bytes to write there
    END         0xFC0404FC  u32 CRC-32 of the whole file before this field
The END CRC is the usual CRC-32 (zlib's): the bootloader runs it over the file including the
CRC field and expects the residue 0xDEBB20E3. Unsigned and unencrypted: a bootloader that enforces
signed or encrypted upgrades refuses such a file (efr32/README.md, "Unsigned images").

    gbl.py create --bin app.bin --address 0x08006000 --out app.gbl [--type flex] [--version 0x10000]
    gbl.py info app.gbl            the tags, the CRC, the application properties found in PROG
    gbl.py check app.gbl           exit status 0 when the file parses and its CRC is right
"""
import argparse
import struct
import sys
import zlib

TAG_HEADER = 0x03A617EB
TAG_BOOTLOADER = 0xF50909F5
TAG_APPLICATION = 0xF40A0AF4
TAG_METADATA = 0xF60808F6
TAG_PROG = 0xFE0101FE
TAG_PROG_LZ4 = 0xFD0505FD
TAG_PROG_LZMA = 0xFD0707FD
TAG_ERASEPROG = 0xFD0303FD
TAG_SE_UPGRADE = 0x5EA617EB
TAG_VERSION_DEP = 0x76A617EB
TAG_ENC_HEADER = 0xFB0505FB
TAG_ENC_INIT = 0xFA0606FA
TAG_ENC_DATA = 0xF90707F9
TAG_SIGNATURE = 0xF70A0AF7
TAG_CERTIFICATE = 0xF30B0BF3
TAG_END = 0xFC0404FC
NAMES = {TAG_HEADER: 'HEADER', TAG_BOOTLOADER: 'BOOTLOADER', TAG_APPLICATION: 'APPLICATION', TAG_METADATA: 'METADATA',
         TAG_PROG: 'PROG', TAG_PROG_LZ4: 'PROG_LZ4', TAG_PROG_LZMA: 'PROG_LZMA', TAG_ERASEPROG: 'ERASEPROG',
         TAG_SE_UPGRADE: 'SE_UPGRADE', TAG_VERSION_DEP: 'VERSION_DEPENDENCY', TAG_ENC_HEADER: 'ENC_HEADER',
         TAG_ENC_INIT: 'ENC_INIT', TAG_ENC_DATA: 'ENC_GBL_DATA', TAG_SIGNATURE: 'SIGNATURE_ECDSA_P256',
         TAG_CERTIFICATE: 'CERTIFICATE_ECDSA_P256', TAG_END: 'END'}
GBL_VERSION = 0x03000000
APP_TYPES = {'zigbee': 1 << 0, 'thread': 1 << 1, 'flex': 1 << 2, 'bluetooth': 1 << 3, 'mcu': 1 << 4,
             'bluetooth_app': 1 << 5, 'bootloader': 1 << 6, 'zwave': 1 << 7}
APP_PROPS_MAGIC = bytes([0x13, 0xb7, 0x79, 0xfa, 0xc9, 0x25, 0xdd, 0xb7, 0xad, 0xf3, 0xcf, 0xe0, 0xf1, 0xb6, 0x14, 0xb8])
PROG_CHUNK = 0x8000          # PROG tags of 32 KB, as Commander writes them


def tag(tid, body):
    return struct.pack('<II', tid, len(body)) + body


def app_props(image, base):
    """The ApplicationProperties_t the image's vector table word 13 points to, or None."""
    if len(image) < 14 * 4:
        return None
    ptr = struct.unpack_from('<I', image, 13 * 4)[0]
    off = ptr - base
    if off < 0 or off + 16 + 12 + 28 > len(image) or image[off:off + 16] != APP_PROPS_MAGIC:
        return None
    struct_ver, sig_type, sig_loc = struct.unpack_from('<III', image, off + 16)
    a_type, a_ver, a_caps = struct.unpack_from('<III', image, off + 28)
    pid = image[off + 40:off + 56]
    return {'struct_version': struct_ver, 'signature_type': sig_type, 'signature_location': sig_loc,
            'type': a_type, 'version': a_ver, 'capabilities': a_caps, 'product_id': pid}


def create(image, address, app_type=None, version=None, capabilities=0, product_id=b''):
    """A GBL for `image` written at `address`. The application data defaults to what the image's own
    application properties say."""
    props = app_props(image, address)
    if app_type is None:
        app_type = props['type'] if props else APP_TYPES['mcu']
    if version is None:
        version = props['version'] if props else 0
    if not product_id and props:
        product_id = props['product_id']
    product_id = (product_id + bytes(16))[:16]
    out = tag(TAG_HEADER, struct.pack('<II', GBL_VERSION, 0))
    out += tag(TAG_APPLICATION, struct.pack('<III', app_type, version, capabilities) + product_id)
    pad = (-len(image)) % 4
    image = image + b'\xff' * pad          # the bootloader writes words
    for o in range(0, len(image), PROG_CHUNK):
        out += tag(TAG_PROG, struct.pack('<I', address + o) + image[o:o + PROG_CHUNK])
    out += struct.pack('<II', TAG_END, 4)
    out += struct.pack('<I', zlib.crc32(out) & 0xFFFFFFFF)
    return out


class GblError(Exception):
    pass


def parse(data):
    """The tags of a GBL file: [(id, name, body)]. Raises GblError on a malformed file or a wrong CRC."""
    tags = []
    o = 0
    while True:
        if o + 8 > len(data):
            raise GblError('truncated at offset %d (no END tag)' % o)
        tid, ln = struct.unpack_from('<II', data, o)
        if o + 8 + ln > len(data):
            raise GblError('tag 0x%08X at offset %d runs past the end' % (tid, o))
        body = data[o + 8:o + 8 + ln]
        if not tags and tid != TAG_HEADER:
            raise GblError('the first tag is not HEADER (0x%08X)' % tid)
        tags.append((tid, NAMES.get(tid, 'UNKNOWN'), body))
        if tid == TAG_END:
            if ln != 4:
                raise GblError('END tag length %d' % ln)
            want = struct.unpack('<I', body)[0]
            got = zlib.crc32(data[:o + 8]) & 0xFFFFFFFF
            if want != got:
                raise GblError('CRC mismatch: file says 0x%08X, computed 0x%08X' % (want, got))
            if zlib.crc32(data[:o + 12]) & 0xFFFFFFFF != 0x2144DF1C:
                raise GblError('residue check failed')
            break
        o += 8 + ln
    return tags


def summary(data):
    tags = parse(data)
    hdr = tags[0][2]
    version, gtype = struct.unpack_from('<II', hdr)
    s = {'gbl_version': version, 'encrypted': bool(gtype & 1), 'signed': bool(gtype & 0x100), 'tags': [],
         'app': None, 'prog_bytes': 0, 'bootloader_upgrade': False, 'se_upgrade': False, 'start': None}
    for tid, name, body in tags:
        s['tags'].append((name, len(body)))
        if tid == TAG_APPLICATION and len(body) >= 28:
            a_type, a_ver, a_caps = struct.unpack_from('<III', body)
            s['app'] = {'type': a_type, 'version': a_ver, 'capabilities': a_caps, 'product_id': body[12:28]}
        elif tid in (TAG_PROG, TAG_ERASEPROG, TAG_PROG_LZ4, TAG_PROG_LZMA):
            addr = struct.unpack_from('<I', body)[0]
            s['start'] = addr if s['start'] is None else min(s['start'], addr)
            s['prog_bytes'] += len(body) - 4
        elif tid == TAG_BOOTLOADER:
            s['bootloader_upgrade'] = True
        elif tid == TAG_SE_UPGRADE:
            s['se_upgrade'] = True
    return s


def type_names(t):
    return '|'.join(k for k, v in APP_TYPES.items() if t & v) or '0x%X' % t


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    c = sub.add_parser('create')
    c.add_argument('--bin', required=True)
    c.add_argument('--address', required=True, type=lambda x: int(x, 0))
    c.add_argument('--out', required=True)
    c.add_argument('--type', choices=sorted(APP_TYPES))
    c.add_argument('--version', type=lambda x: int(x, 0))
    for name in ('info', 'check'):
        p = sub.add_parser(name)
        p.add_argument('file')
    a = ap.parse_args(argv)
    if a.cmd == 'create':
        image = open(a.bin, 'rb').read()
        out = create(image, a.address, APP_TYPES[a.type] if a.type else None, a.version)
        open(a.out, 'wb').write(out)
        parse(out)
        print('%s: %d bytes (image %d bytes at 0x%08X)' % (a.out, len(out), len(image), a.address))
        return 0
    data = open(a.file, 'rb').read()
    try:
        s = summary(data)
    except GblError as e:
        print('%s: not a valid GBL: %s' % (a.file, e))
        return 1
    if a.cmd == 'check':
        print('%s: OK' % a.file)
        return 0
    print('%s: %d bytes, GBL 0x%08X, %s%s' % (a.file, len(data), s['gbl_version'],
                                             'encrypted ' if s['encrypted'] else '', 'signed' if s['signed'] else 'unsigned'))
    for name, ln in s['tags']:
        print('  %-22s %7d bytes' % (name, ln))
    if s['app']:
        pid = s['app']['product_id'].rstrip(b'\0')
        print('  application: type %s, version 0x%08X, product id %r' % (type_names(s['app']['type']), s['app']['version'], pid))
    if s['start'] is not None:
        print('  writes %d bytes from 0x%08X' % (s['prog_bytes'], s['start']))
    if s['bootloader_upgrade']:
        print('  WARNING: carries a bootloader upgrade')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
