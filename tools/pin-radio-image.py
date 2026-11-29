#!/usr/bin/env python3
"""(radio modes, esp32/PROTOCOL.md 14.8) Ship a third-party EFR32 image for one of the gateway's radio modes: the file is
checked as the gateway checks it, copied into esp32/dist/ (beside the ZIGMon radio image) and pinned in
efr32/third_party_images.json (mode, kind, version, size, SHA-256, source, licence) - the one list of them, in place of
the image of that mode shipped before (its file removed from esp32/dist/).

    tools/pin-radio-image.py <mode> <file.gbl> --version 8.0.3.0 [--product "EmberZNet NCP"]
                             [--source "darkxst/silabs-firmware-builder SiSDK, Simplicity SDK 2024.6.3"] [--license "..."]
    tools/pin-radio-image.py --check

    mode: zigbee_ncp | zigbee_router | thread_rcp. The file is checked: a .gbl the gateway takes (no bootloader or Secure
    Engine upgrade, nothing below 0x08006000, the END CRC), its GBL application type of the mode's kind (Zigbee for the
    NCP and the router, Thread for the RCP), not ZIGMon radio. --check checks every pin against its file in esp32/dist/.
    Then tools/build-firmware.sh: the pins go into the signed esp32/dist/firmware.json as "radio_third_party"; the licence
    note esp32/dist/efr32-third-party-NOTICE.txt is kept by hand.
"""
import argparse
import hashlib
import json
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import esp32_fw_dist as dist  # noqa: E402

PRODUCTS = {'zigbee_ncp': 'EmberZNet NCP', 'zigbee_router': 'EmberZNet router', 'thread_rcp': 'OpenThread RCP'}
SOURCE = 'darkxst/silabs-firmware-builder SiSDK, Simplicity SDK 2024.6.3'
LICENSES = {'zigbee_ncp': 'Silicon Labs MSLA (binary redistribution on Silicon Labs devices)',
            'zigbee_router': 'Silicon Labs MSLA (binary redistribution on Silicon Labs devices)',
            'thread_rcp': 'OpenThread BSD-3-Clause; Silicon Labs platform and RAIL: Silicon Labs MSLA'}   # 79 characters at most
LICENSE = LICENSES['zigbee_ncp']   # the Silicon Labs one (tools/radio-images-update.py's pins)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('mode', nargs='?', choices=sorted(PRODUCTS))
    ap.add_argument('file', nargs='?')
    ap.add_argument('--version', default='')
    ap.add_argument('--product', default='')
    ap.add_argument('--source', default=SOURCE)
    ap.add_argument('--license', default='')
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args(argv)
    path = dist.EFR / 'third_party_images.json'
    if a.check:
        pins = dist.third_party_pins()
        bad = dist.third_party_dist_problems() + dist.third_party_notice_problems()
        for b in bad:
            print(b)
        for e in pins:
            print('%s: %s %s for %s, %d bytes, %s' % (e['file'], e['product'], e['version'], e['mode'], e['size'], e['sha256']))
        return 1 if bad else 0
    if not a.mode or not a.file:
        ap.error('<mode> <file.gbl>, or --check')
    if not a.version:
        ap.error('--version: the stack\'s version (8.0.3.0, 2.5.3.0, ...)')
    src = Path(a.file)
    data = src.read_bytes()
    e = {'mode': a.mode, 'kind': dist.THIRD_PARTY_KIND[a.mode], 'target': dist.RADIO_TARGET, 'board': dist.RADIO_BOARD,
         'product': a.product or PRODUCTS[a.mode], 'version': a.version, 'file': src.name, 'size': len(data),
         'sha256': hashlib.sha256(data).hexdigest(), 'source': a.source, 'license': a.license or LICENSES[a.mode]}
    why = dist.third_party_problem(e)
    if why:
        print('refused: %s' % why)
        return 1
    app = dist.third_party_check(e, data)
    m = json.loads(path.read_text())
    old = [x for x in m.get('images') or [] if x.get('mode') == a.mode]
    m['images'] = [x for x in m.get('images') or [] if x.get('mode') != a.mode] + [e]
    m['images'].sort(key=lambda x: list(PRODUCTS).index(x['mode']) if x.get('mode') in PRODUCTS else 9)
    if src.resolve() != (dist.DIST / src.name).resolve():
        shutil.copyfile(str(src), str(dist.DIST / src.name))
    for x in old:
        if x.get('file') and x['file'] != src.name:
            try:
                (dist.DIST / x['file']).unlink()
            except OSError:
                pass
    path.write_text(json.dumps(m, indent=2, ensure_ascii=False) + '\n')
    print('shipped %s for %s: %d bytes, sha256 %s, application type 0x%x; now tools/build-firmware.sh'
          % (e['file'], a.mode, e['size'], e['sha256'], app[0]))
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except ValueError as x:
        print('refused: %s' % x)
        sys.exit(1)
