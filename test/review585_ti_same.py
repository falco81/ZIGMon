#!/usr/bin/env python3
"""5.85 (gateway 1.10.0): the SLZB-06U's CC2652P as the SLZB-06Mg26U's EFR32 - ZIGMon's side.

  * the Zigbee names ZIGMon sends a gateway carry each device's parent and link (the network map's "parent", "lqi",
    "rel": a child, or a router's strongest router neighbour; the coordinator's own IEEE for gw:coordinator): the
    gateway's "Around it" map of a coordinator - which Zigbee2MQTT owns through the bridge - is drawn from them;
  * the CC2652P's modes' images in ZIGMon's repository: firmware.json's radio_ti pins under the EFR32's mode names
    (zigbee_ncp, zigbee_router, the 64-children variant), whole-flash .bin checked as the gateway checks them (a CC26xx
    program whose CCFG keeps the ROM bootloader on) - never SMLIGHT's RCP (a pin with a url: its licence allows no
    redistribution) and never ZIGMon radio (built into the gateway firmware);
  * the SLZB-06U is a board with a radio ZIGMon serves (target cc2652p).
Fails before: no parent in the names, no CC2652P in the radio boards, radio_ti ignored.

    python3 test/review585_ti_same.py < /dev/null

Every IEEE address here is made up.
"""
import hashlib
import struct
import sys
import types
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
sys.argv = ['zigmon']
import zigmon                                               # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


print('the names carry the network map\'s parent and link')
COORD = '0x00124b00000000a1'
devs = [
    {'id': '0x00124b00000000b1', 'source': 'zigbee', 'name': 'Router-Hall', 'kind': 'Router'},
    {'id': '0xa4c13800000000c1', 'source': 'zigbee', 'name': 'PIR-Test', 'kind': 'EndDevice'},
    {'id': '0xa4c13800000000c2', 'source': 'zigbee', 'name': 'Door-Test', 'kind': 'EndDevice'},
    {'id': '0xa4c13800000000c3', 'source': 'zigbee', 'name': 'Lonely', 'kind': 'EndDevice'},
]
fake = types.SimpleNamespace(
    store=types.SimpleNamespace(devices=lambda: devs, device=lambda _i: {'name': 'Coordinator'}),
    bridge={'coordinator_ieee': COORD},
    parents={'0x00124b00000000b1': {'parent': 'gw:coordinator', 'lqi': 201, 'relation': 'neighbour'},
             '0xa4c13800000000c1': {'parent': 'gw:coordinator', 'lqi': 120},
             '0xa4c13800000000c2': {'parent': '0x00124b00000000b1', 'lqi': '77'},
             '0xa4c13800000000c3': {'parent': 'nonsense', 'lqi': 999}},
    ESP_ZBNAMES_MOST=zigmon.Daemon.ESP_ZBNAMES_MOST,
    _esp_zbnames_parent=zigmon.Daemon._esp_zbnames_parent)
out = {x['ieee']: x for x in zigmon.Daemon.esp_zbnames_payload(fake)}
r, c1, c2, lone = out['0x00124b00000000b1'], out['0xa4c13800000000c1'], out['0xa4c13800000000c2'], out['0xa4c13800000000c3']
check(r.get('parent') == COORD and r.get('lqi') == 201 and r.get('rel') == 'neighbour', 'a router reaching the coordinator: %r' % r)
check(c1.get('parent') == COORD and c1.get('lqi') == 120 and c1.get('rel') == 'child', 'the coordinator\'s child: %r' % c1)
check(c2.get('parent') == '0x00124b00000000b1' and c2.get('lqi') == 77 and c2.get('rel') == 'child', 'the router\'s child: %r' % c2)
check('parent' not in lone and 'lqi' not in lone, 'a parent that is no IEEE sends nothing: %r' % lone)
check(out[COORD]['type'] == 'coordinator' and 'parent' not in out[COORD], 'the coordinator itself: %r' % out[COORD])
fake.parents = {}
check(all('parent' not in x for x in zigmon.Daemon.esp_zbnames_payload(fake)), 'no network map: no parents')

print('the CC2652P\'s images: radio_ti as mode images, never SMLIGHT\'s RCP, never ZIGMon radio')
check(zigmon.ESP_RADIO_TARGETS.get('slzb-06u') == 'cc2652p' and zigmon.ESP_RADIO_NAMES.get('cc2652p') == 'CC2652P',
      'the SLZB-06U is a board with a radio ZIGMon serves')
FL = zigmon.ESP_TI_FLASH


def ti_image(bl=0xC5FE0FC5):
    b = bytearray(b'\xff' * FL)
    b[0:8] = struct.pack('<II', 0x20004000, 0x1235)
    b[FL - 88 + 0x30:FL - 88 + 0x34] = struct.pack('<I', bl)
    return bytes(b)


good, locked = ti_image(), ti_image(0x00FE0FC5)
pin = lambda mode, data, **kw: dict({'mode': mode, 'target': 'cc2652p', 'board': 'slzb-06u', 'product': 'Z-Stack', 'version': '20250403',
                                     'file': 'CC1352P2_CC2652P_launchpad_%s_20250403.bin' % mode, 'size': len(data),
                                     'sha256': hashlib.sha256(data).hexdigest()}, **kw)
man = {'radio_ti': [pin('coordinator', good), pin('router', good), pin('router', good, variant='64children', variant_label='64 children'),
                    pin('thread_rcp', good, url='https://updates.example/ot-rcp.hex', file='ot-rcp.hex'),
                    pin('zigmon', good, file='zigmon-radio-cc2652p-1.1.4.bin', version='1.1.4')]}
got = zigmon.esp_gh_ti_images(man)
modes = sorted((x['mode'], x['variant']) for x in got)
check(modes == [('zigbee_ncp', ''), ('zigbee_router', ''), ('zigbee_router', '64children')], 'radio_ti read as mode images: %r' % modes)
check(all(x['target'] == 'cc2652p' and x['board'] == 'slzb-06u' and x['kind'] in ('zigbee_ncp', 'zigbee_router') for x in got), 'their target and kind')
check(not any(x['mode'] == 'thread_rcp' for x in got), 'SMLIGHT\'s RCP (a pin with a url) is never ZIGMon\'s to hold')
try:
    zigmon.esp_rimg_check(good, got[0])
    check(True, '')
except ValueError as e:
    check(False, 'a good CC2652P image refused: %s' % e)
e_locked = dict(got[0], size=len(locked), sha256=hashlib.sha256(locked).hexdigest())
try:
    zigmon.esp_rimg_check(locked, e_locked)
    check(False, 'an image that turns the ROM bootloader off was taken')
except ValueError as e:
    check('bootloader' in str(e), 'the refusal says why: %s' % e)
try:
    zigmon.esp_rimg_check(good[:-4096], dict(got[0], size=FL - 4096, sha256=hashlib.sha256(good[:-4096]).hexdigest()))
    check(False, 'a part of the flash was taken')
except ValueError:
    pass
check(zigmon.ESP_RIMG_FILE_RE.match('zgr-cc2652p-zigbee_router-20250403-0123456789ab.bin') is not None, 'its stored name')
check(zigmon.ESP_RIMG_VERSION_RE.match('20250403') and zigmon.ESP_RIMG_VERSION_RE.match('8.0.3.0'), 'its version')
try:
    zigmon.esp_gh_ti_images({'radio_ti': [pin('router', good), pin('router', good)]})
    check(False, 'two standard routers taken')
except ValueError:
    pass

if bad:
    print('\n%d FAILED' % len(bad))
    sys.exit(1)
print('\nall good')
