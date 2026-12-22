#!/usr/bin/env python3
"""(1.8.0) A TI CC2652P Z-Stack image (Koenkk's Intel .hex) into the whole-flash binary the gateway installs (352 KB,
gaps 0xFF), with what esp32/ti_images.json pins for it: size, SHA-256 and the fingerprint (the first 64 KB's CRC-32).

    python3 tools/ti-image.py CC1352P2_CC2652P_launchpad_router_20250403.hex esp32/dist/CC1352P2_CC2652P_launchpad_router_20250403.bin

Refused: an image outside the flash, or one whose CCFG would turn the bootloader or its backdoor off (the gateway could
never install another).
"""
import hashlib
import json
import struct
import sys
import zlib

FLASH = 0x58000


def read_hex(path):
    mem, base = bytearray(b'\xff' * FLASH), 0
    with open(path) as f:
        for no, line in enumerate(f, 1):
            line = line.strip()
            if not line:
                continue
            if not line.startswith(':'):
                raise ValueError('line %d: not Intel hex' % no)
            b = bytes.fromhex(line[1:])
            if len(b) < 5 or len(b) != b[0] + 5 or sum(b) & 0xFF:
                raise ValueError('line %d: bad length or checksum' % no)
            n, addr, kind, data = b[0], (b[1] << 8) | b[2], b[3], b[4:4 + b[0]]
            if kind == 0:
                at = base + addr
                if at + n > FLASH:
                    raise ValueError('line %d: outside the flash' % no)
                mem[at:at + n] = data
            elif kind == 1:
                break
            elif kind == 4:
                base = ((data[0] << 8) | data[1]) << 16
            elif kind == 2:
                base = ((data[0] << 8) | data[1]) << 4
    return bytes(mem)


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    img = read_hex(argv[1])
    bl = struct.unpack('<I', img[FLASH - 88 + 0x30:FLASH - 88 + 0x34])[0]
    if bl >> 24 != 0xC5 or bl & 0xFF != 0xC5:
        print('refused: its CCFG turns the bootloader or its backdoor off (BL_CONFIG %08x)' % bl)
        return 1
    with open(argv[2], 'wb') as f:
        f.write(img)
    print(json.dumps({'size': len(img), 'sha256': hashlib.sha256(img).hexdigest(),
                      'fingerprint': '%08x' % (zlib.crc32(img[:0x10000]) & 0xFFFFFFFF)}, indent=1))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
