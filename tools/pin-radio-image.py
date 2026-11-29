#!/usr/bin/env python3
"""(radio modes, esp32/PROTOCOL.md 14.8) Pin a third-party EFR32 image for one of the gateway's radio modes into
efr32/third_party_images.json: its URL, size, SHA-256 and version, checked as the gateway checks it. The binary itself is
never stored in the repository; the gateway (or ZIGMon) fetches it from the URL and refuses it unless it is exactly this.

    tools/pin-radio-image.py <mode> <url> <downloaded .gbl> --version 8.0.2.0 [--product "EmberZNet NCP"]
                             [--source darkxst/silabs-firmware-builder] [--license "..."] [--check]

    mode: zigbee_ncp | zigbee_router | thread_rcp. The file is the one you downloaded from the URL yourself (on a machine
    that reaches it); it is checked (a .gbl the gateway takes: no bootloader or Secure Engine upgrade, nothing below
    0x08006000, the END CRC; an application type of the mode's stack when it names one) and pinned, replacing the pin of
    that mode. --check only checks the file against the existing pin. Then run tools/build-firmware.sh: the pins go into
    the signed esp32/dist/firmware.json as "radio_third_party".
"""
import argparse
import hashlib
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import esp32_fw_dist as dist  # noqa: E402

PRODUCTS = {'zigbee_ncp': 'EmberZNet NCP', 'zigbee_router': 'EmberZNet router', 'thread_rcp': 'OpenThread RCP'}
LICENSE = 'Silicon Labs MSLA (binary redistribution on Silicon Labs devices)'   # at most 79 characters


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('mode', choices=sorted(PRODUCTS))
    ap.add_argument('url')
    ap.add_argument('file')
    ap.add_argument('--version', required=False, default='')
    ap.add_argument('--product', default='')
    ap.add_argument('--source', default='darkxst/silabs-firmware-builder')
    ap.add_argument('--license', default=LICENSE)
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args(argv)
    path = HERE.parent / 'efr32' / 'third_party_images.json'
    m = json.loads(path.read_text())
    data = Path(a.file).read_bytes()
    if a.check:
        pin = next((e for e in m.get('images') or [] if e.get('mode') == a.mode), None)
        if not pin:
            print('no pin for %s' % a.mode)
            return 1
        dist.third_party_check(pin, data)
        print('%s matches its pin (%d bytes, %s)' % (a.file, len(data), pin['sha256']))
        return 0
    if not a.version:
        ap.error('--version: the stack\'s version (8.0.2.0, 2.4.4.0, ...)')
    e = {'mode': a.mode, 'target': dist.RADIO_TARGET, 'board': dist.RADIO_BOARD, 'product': a.product or PRODUCTS[a.mode],
         'version': a.version, 'file': a.url.rsplit('/', 1)[-1].split('?')[0], 'url': a.url, 'size': len(data),
         'sha256': hashlib.sha256(data).hexdigest(), 'source': a.source, 'license': a.license}
    why = dist.third_party_problem(e)
    if why:
        print('refused: %s' % why)
        return 1
    app = dist.third_party_check(e, data)
    m['images'] = [x for x in m.get('images') or [] if x.get('mode') != a.mode] + [e]
    path.write_text(json.dumps(m, indent=2, ensure_ascii=False) + '\n')
    print('pinned %s for %s: %d bytes, sha256 %s%s' % (e['file'], a.mode, e['size'], e['sha256'],
                                                       ', application type 0x%x' % app[0] if app else ''))
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except ValueError as x:
        print('refused: %s' % x)
        sys.exit(1)
