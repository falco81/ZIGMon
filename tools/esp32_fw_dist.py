#!/usr/bin/env python3
"""The ESP32 gateway firmware's release files in esp32/dist/ - shared by tools/build-firmware.sh
(which writes them), tools/make-release.sh (which refuses a stale or damaged build) and the tests.

    python3 tools/esp32_fw_dist.py sources-sha256 [SKETCH-DIR]
    python3 tools/esp32_fw_dist.py src-zip SKETCH-DIR OUT.zip
    python3 tools/esp32_fw_dist.py manifest DIST-DIR SKETCH-DIR VERSION BUILT-WITH.json BUILD...
          (BUILD = "chip|board|file.bin|factory.bin or empty|fqbn|{Arduino IDE settings as JSON}")
    python3 tools/esp32_fw_dist.py factory MERGED.bin APP.bin OUT.bin
    python3 tools/esp32_fw_dist.py app-size APP.bin...   (fails when an image is over OTA_MAX, 6 MB; says so,
          without failing, when it is over OLD_SLOT, 3 MB)
    python3 tools/esp32_fw_dist.py check [DIST-DIR [SKETCH-DIR]]
    python3 tools/esp32_fw_dist.py radio-inspect FILE.gbl
    python3 tools/esp32_fw_dist.py pico-ota PROGRAM.bin OUT.bin     (Pico) the Pico 2 W's update image (gzip, marker)
    python3 tools/esp32_fw_dist.py pico-check UPDATE.bin PROGRAM.uf2 (Pico) both are one Pico 2 W program
          (1.3.0) manifest also takes "radio|<dist>/zigmon-radio-<ver>.gbl": the radio_builds entry

esp32/dist/ holds only the latest build:

  ZigmonGateway-<ver>-<chip>.bin   the OTA app image (Arduino IDE's "Export Compiled Binary")
  ZigmonGateway-<ver>-<chip>-<board>.bin          the same for a board profile (the SLZB-06Mg26U)
  ZigmonGateway-<ver>-<chip>[-<board>]-factory.bin  ... (every build, 1.7.2) its first flash over USB at 0x0: the bootloader,
                                   the partition table, boot_app0 and the app (esp32/README.md 16)
  ZigmonGateway-<ver>-rp2350-pico2w.bin / .uf2   (Pico) the Raspberry Pi Pico 2 W: its update (gzip with the marker as
                                   the header's comment; large_builds, "uf2" beside it) and its first install (UF2)
  ZigmonGateway-<ver>.zip          the source package for Arduino IDE: (1.7.0) README.txt and a folder per board
                                   (VARIANTS), each with ARDUINO-IDE.txt and the sketch folder ZigmonGateway/ (exactly
                                   the files of esp32/ZigmonGateway/, gw_config.h naming that board)
  firmware.json                    what they are (signed by make-release.sh into firmware.json.sig)
  zigmon-radio-<ver>.gbl           (1.3.0) the EFR32's ZIGMon radio (radio_builds)
  slzb06Mg26_*.gbl, efr32-third-party-NOTICE.txt   (radio modes) the third-party images of the EFR32's radio modes
                                   (not built here: shipped as they are, listed in efr32/third_party_images.json and
                                   firmware.json's radio_third_party; check() refuses one that is not exactly its pin)

Every build names its board ("board": "generic" or a profile's id, esp32/ZigmonGateway/core_board.h;
the Arduino IDE settings are in "ide"). "builds" holds the generic builds, one per chip, as every
reader has always taken them; the other boards' builds are in "board_builds", which older readers (a
ZIGMon before 5.61, a gateway before the board profiles) skip, so they never pick them. (1.14.0) A build over
4 MB (OLD_MOST, the M5Stack Core2's) is in "large_builds": a ZIGMon before 5.92 refuses the whole manifest for a
build of a chip it knows that is larger than 4 MB, and it skips a list it does not know.

(1.3.0) The board's second radio: "radio_builds" lists the ZIGMon radio images for the EFR32 (efr32/, built by
tools/build-efr32.sh into efr32/dist/ and copied into esp32/dist/ by build-firmware.sh), one per radio chip
("target") and board, each with its own version (efr32/src/zr_app.h ZR_VER_*) and the sources_sha256 of efr32/
(efr32_sources_sha256: every file of efr32/ but dist/, build/, tests/, manifests/, the pins and the .md files,
and tools/build-efr32.sh, which pins the SDK and the compiler). Readers before 1.3.0 (ZIGMon 5.60/5.61, firmware
1.1-1.2) skip the key.
check() refuses a radio image older than efr32/ or other than efr32/dist's, and an ESP image whose embedded
fallback (esp32/ZigmonGateway/efr32_fw.h) is not that image.
The partition table is the sketch's own partitions.csv (esp32/ZigmonGateway/partitions.csv: two 6 MB
app slots; Arduino core 3.x takes a partitions.csv in the sketch folder over the Partition Scheme menu),
so a factory image must carry exactly it at 0x8000. An app image may not be over OTA_MAX (6 MB: the
smallest app slot of the layouts in use - the sketch's 2 x 6 MB, SMLIGHT's 6.3 MB on the SLZB-06Mg26U).
An image over OLD_SLOT (3 MB) is allowed but warned about: an update over the air writes only the app, so a
gateway still on the old layout "16M Flash (3MB APP/9.9MB FATFS)" keeps its 3 MB slots and refuses such an
image by itself (core_ota.cpp, installProblem's partition check); it is moved once over USB (esp32/README.md).

sources_sha256 is the SHA-256 of the lines "<sha256 of the file>  <path>\\n" of every file of
esp32/ZigmonGateway/ (paths relative to it, sorted bytewise, '/' separated): it says which
sources a build was made from, so a build older than the sources is caught.
"""
import hashlib
import json
import os
import re
import struct
import sys
import time
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKETCH = ROOT / 'esp32' / 'ZigmonGateway'
DIST = ROOT / 'esp32' / 'dist'
PRODUCT = 'ZIGMon Gateway'
NAME = 'ZigmonGateway'
CHIPS = ('esp32', 'esp32s3', 'esp32c3', 'esp32c5', 'linux', 'rp2350')   # (Pi) "linux": the Raspberry Pi build, an arm64
# program; (Pico) "rp2350": the Raspberry Pi Pico 2 W (arduino-pico), its update a gzip, its first install a UF2
MARKER_RE = re.compile(rb'ZGWFW1\|([^|\x00]{1,24})\|([^|\x00]{1,16})\|([^|\x00]{1,8})\|([^|\x00]{1,16})\|'
                       rb'(?:([a-z][a-z0-9-]{2,15})\|)?')
GENERIC = 'generic'
BOARD_RE = re.compile(r'^[a-z][a-z0-9-]{2,15}$')
APP_AT = 0x10000                 # the app's offset in the factory image (the core's partition table)
PT_AT = 0x8000                   # the partition table's offset
OLD_MOST = 4 * 1024 * 1024         # (1.14.0) the largest build a ZIGMon before 5.92 takes (larger: large_builds)
OTA_MAX = 0x600000               # the largest app image: the smallest app slot in use (2 x 6 MB, partitions.csv)
OLD_SLOT = 0x300000              # the app slot of the old layout (app3M_fat9M_16MB): over it, only a warning
VERSION_RE = re.compile(r'^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}$')
EFR = ROOT / 'efr32'
RADIO_TARGET = 'efr32mg26'          # the SLZB-06Mg26U's EFR32MG26
RADIO_BOARD = 'slzb-06mg26u'
RADIO_PRODUCT = 'ZIGMon radio'
RADIO_MAX = 1024 * 1024
DIST_URL = 'https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/'   # core_ghlogic.h DEFAULT_URL
# (Pico) the Raspberry Pi Pico 2 W: its board id, the flash its program may take (the build's "4MB (Sketch: 2MB, FS: 2MB)"),
# the UF2 family of an RP2350 ARM (secure) image, and where its program starts in the flash
PICO_CHIP = 'rp2350'
PICO_BOARD = 'rpi-pico2w'
PICO_FOLDER = 'Raspberry-Pi-Pico-2-W'
PICO_APP_MAX = 2088960   # "4MB (Sketch: 2MB, FS: 2MB)": the sketch's maximum as arduino-cli says it (2 MB less 8 KB)
UF2_MAGIC = (0x0A324655, 0x9E5D5157, 0x0AB16F30)
UF2_FAMILY_RP2350_ARM_S = 0xE48BFF59
UF2_FAMILY_ABSOLUTE = 0xE48BFF57        # (picotool's RP2350-E10 workaround blocks before the program)
UF2_FLAG_FAMILY = 0x00002000
PICO_FLASH_AT = 0x10000000


def sketch_files(sketch=SKETCH):
    """The sketch's files, relative paths with '/', sorted bytewise (directories not listed)."""
    sketch = Path(sketch)
    out = []
    for dirpath, dirnames, filenames in os.walk(sketch):
        dirnames.sort()
        for f in filenames:
            p = Path(dirpath) / f
            if p.is_file() and not p.is_symlink():
                out.append(p.relative_to(sketch).as_posix())
    return sorted(out, key=lambda s: s.encode('utf-8'))


def sources_sha256(sketch=SKETCH):
    sketch = Path(sketch)
    lines = ''.join('%s  %s\n' % (hashlib.sha256((sketch / f).read_bytes()).hexdigest(), f)
                    for f in sketch_files(sketch))
    return hashlib.sha256(lines.encode('utf-8')).hexdigest()


def gw_version(sketch=SKETCH):
    m = re.search(r'^#define\s+GW_FW_VERSION\s+"([^"]+)"', (Path(sketch) / 'gw_config.h').read_text(), re.M)
    return m.group(1) if m else None


def gw_protocol(sketch=SKETCH):
    m = re.search(r'^#define\s+GW_PROTOCOL_VERSION\s+([0-9]+)', (Path(sketch) / 'gw_config.h').read_text(), re.M)
    return int(m.group(1)) if m else None


def efr32_files(efr=EFR):
    """The files of efr32/ a radio image is built from (relative, '/', sorted): not dist/, build/, tests/, the .md, nor
    (radio modes) third_party_images.json and manifests/ - the pins of images that are not built here and the community
    builder's manifests of ZIGMon's variants of them."""
    efr = Path(efr)
    out = []
    for dirpath, dirnames, filenames in os.walk(efr):
        rel = Path(dirpath).relative_to(efr).as_posix()
        if rel.split('/')[0] in ('dist', 'build', 'tests', '__pycache__', 'manifests'):
            dirnames[:] = []
            continue
        dirnames.sort()
        for f in filenames:
            q = Path(dirpath) / f
            if q.is_file() and not q.is_symlink() and not f.endswith('.md') and not f.endswith('.pyc') and \
                    q.relative_to(efr).as_posix() != 'third_party_images.json':
                out.append(q.relative_to(efr).as_posix())
    return sorted(out, key=lambda x: x.encode('utf-8'))


def efr32_sources_sha256(efr=EFR):
    """The radio image's sources: efr32/ as efr32_files lists it, and tools/build-efr32.sh (the pins)."""
    efr = Path(efr)
    lines = ''.join('%s  %s\n' % (hashlib.sha256((efr / f).read_bytes()).hexdigest(), f) for f in efr32_files(efr))
    bs = efr.parent / 'tools' / 'build-efr32.sh'
    if bs.is_file():
        lines += '%s  ../tools/build-efr32.sh\n' % hashlib.sha256(bs.read_bytes()).hexdigest()
    return hashlib.sha256(lines.encode('utf-8')).hexdigest()


def efr32_version(efr=EFR):
    t = (Path(efr) / 'src' / 'zr_app.h').read_text()
    got = [re.search(r'^#define\s+ZR_VER_%s\s+([0-9]+)' % k, t, re.M) for k in ('MAJOR', 'MINOR', 'PATCH')]
    return '.'.join(m.group(1) for m in got) if all(got) else None


def radio_inspect(data):
    """What a .gbl says it is: {version, product, kind, size, sha256} of a ZIGMon radio image, or ValueError. The checks
    of the gateway (esp32/ZigmonGateway/efr_boot.cpp gblCheck): the tags, the END CRC-32, no bootloader or Secure Engine
    upgrade, nothing below the application at 0x08006000; then the application tag's product ZIGMon radio."""
    app = gbl_walk(data)
    if not app or not app[2].startswith(RADIO_PRODUCT):
        raise ValueError('not a ZIGMon radio image (its application is %r)' % (app[2] if app else 'not named'))
    v = app[1]
    return {'version': '%d.%d.%d' % ((v >> 16) & 0xFFFF, (v >> 8) & 0xFF, v & 0xFF), 'product': RADIO_PRODUCT,
            'size': len(data), 'sha256': hashlib.sha256(bytes(data)).hexdigest()}


def gbl_walk(data):
    """The gateway's checks of any .gbl (efr_boot.cpp gblCheck): its application tag (type, version, product) or None;
    ValueError when it would be refused."""
    import struct
    import zlib
    data = bytes(data)
    if not 64 <= len(data) <= RADIO_MAX:
        raise ValueError('a radio image is 64 bytes to 1 MB')
    at, first, app, start, prog = 0, True, None, None, 0
    while True:
        if at + 8 > len(data):
            raise ValueError('not a .gbl: it ends before its END tag')
        tid, ln = struct.unpack_from('<II', data, at)
        if ln > len(data) - at - 8:
            raise ValueError('not a .gbl: a tag runs past the end of the file')
        body = data[at + 8:at + 8 + ln]
        if first:
            if tid != 0x03A617EB or ln < 8 or (struct.unpack_from('<I', body)[0] & 0xFF000000) != 0x03000000:
                raise ValueError('not a .gbl (no GBL v3 header)')
            first = False
        if tid == 0xFC0404FC:
            if ln != 4 or zlib.crc32(data[:at + 8]) & 0xFFFFFFFF != struct.unpack_from('<I', body)[0]:
                raise ValueError('the .gbl is damaged: its CRC does not match')
            break
        if tid == 0xF40A0AF4 and ln >= 28:
            atype, aver = struct.unpack_from('<II', body)
            app = (atype, aver, body[12:28].split(b'\x00')[0].decode('ascii', 'replace'))
        elif tid in (0xFE0101FE, 0xFD0303FD, 0xFD0505FD, 0xFD0707FD):
            addr = struct.unpack_from('<I', body)[0]
            start = addr if start is None else min(start, addr)
            prog += ln - 4
        elif tid == 0xF50909F5:
            raise ValueError('it carries a bootloader upgrade: refused (the bootloader is never written)')
        elif tid == 0x5EA617EB:
            raise ValueError('it carries a Secure Engine upgrade: refused')
        at += 8 + ln
    if start is not None and start < 0x08006000:
        raise ValueError('it writes below the application area (into the bootloader): refused')
    if not prog:
        raise ValueError('it holds no application')
    return app


# (radio modes, PROTOCOL.md 14.8) third-party images for the EFR32's other modes: built elsewhere (the community builder),
# shipped in esp32/dist/ beside the ZIGMon radio image (the bytes) and pinned in efr32/third_party_images.json (what each
# is: mode, kind, version, size, SHA-256, source, licence - the one list of them; 'images' one per mode, 'variants'
# ZIGMon's own builds of efr32/manifests), copied into firmware.json as "radio_third_party" (a key of its own:
# radio_builds keeps one build per target and board, which firmware 1.3.0 requires). A pin without a URL is fetched from
# the folder of firmware.json; one with a URL from there (the weekly workflow pins esp32/dist's raw URL, DIST_URL). They
# are never rebuilt by tools/build-firmware.sh.
THIRD_PARTY_MODES = {'zigbee_ncp': 1, 'zigbee_router': 1, 'thread_rcp': 2}   # the GBL application type bit each carries
THIRD_PARTY_KIND = {'zigbee_ncp': 'zigbee_ncp', 'zigbee_router': 'zigbee_router', 'thread_rcp': 'openthread_rcp'}
THIRD_PARTY_KEYS = ('mode', 'variant', 'variant_label', 'kind', 'target', 'board', 'product', 'version', 'file', 'url', 'size',
                    'sha256', 'source', 'license')
# (variants) ZIGMon's own builds of a mode ('variants' of third_party_images.json) go into radio_third_party too, with their
# "variant" (the gateway's gh::variantOk) and "variant_label" (its words; the gateway's ThirdParty::label holds 31): several
# pins per mode, one per (mode, variant), at most THIRD_PARTY_MAX for a board (the gateway's efr::MAX_THIRD_PARTY)
VARIANT_RE = re.compile(r'^[a-z0-9][a-z0-9_-]{0,22}$')
VARIANT_LABEL_RE = re.compile(r'^[^"\\<>\x00-\x1f\x7f-\uffff]{1,31}$')
VARIANT_LABELS = {'64children': '64 children'}
THIRD_PARTY_MAX = 8
THIRD_PARTY_NOTICE = 'efr32-third-party-NOTICE.txt'   # the licence note beside them in esp32/dist
TEXT_RE = re.compile(r'^[^"\\<>\x00-\x1f\x7f-\uffff]{1,79}$')


def third_party_problem(e):
    """None when a pin is complete and plausible, else why. Its kind, when named, must be its mode's; its URL, when it
    has one, https."""
    if not isinstance(e, dict):
        return 'not an object'
    if e.get('mode') not in THIRD_PARTY_MODES:
        return 'its mode is none of %s' % ', '.join(THIRD_PARTY_MODES)
    if e.get('kind', THIRD_PARTY_KIND[e['mode']]) != THIRD_PARTY_KIND[e['mode']]:
        return 'its kind is not %s (the mode %s)' % (THIRD_PARTY_KIND[e['mode']], e['mode'])
    if e.get('target') != RADIO_TARGET or e.get('board') != RADIO_BOARD:
        return 'not for %s / %s' % (RADIO_TARGET, RADIO_BOARD)
    if not re.match(r'^[A-Za-z0-9][A-Za-z0-9._-]{0,75}\.gbl$', str(e.get('file') or '')) or \
            str(e.get('file')).startswith('zigmon-radio-'):
        return 'its file name'
    if 'url' in e and not re.match(r'^https://[^\s"<>\\]{4,190}$', str(e.get('url') or '')):
        return 'its URL (https only)'
    if not isinstance(e.get('size'), int) or isinstance(e.get('size'), bool) or not 64 <= e['size'] <= RADIO_MAX:
        return 'its size'
    if not re.match(r'^[0-9a-f]{64}$', str(e.get('sha256') or '')):
        return 'its sha256'
    for k in ('product', 'version', 'source', 'license'):
        if not isinstance(e.get(k), str) or not TEXT_RE.match(e[k]):
            return 'its %s' % k
    return None


def variant_pin(e):
    """(variants) a pin of 'variants' as firmware.json carries it: its variant checked, its label (from the pin, or
    VARIANT_LABELS, or the variant itself), its product without the " (<variant>)" the pin tool adds to it, no URL when it
    is esp32/dist's own (the gateway then fetches it from its source, beside firmware.json). ValueError."""
    v = e.get('variant')
    if not isinstance(v, str) or not VARIANT_RE.match(v):
        raise ValueError('its variant (1-23 of a-z 0-9 _ -)')
    label = e.get('variant_label') or VARIANT_LABELS.get(v) or v
    if not isinstance(label, str) or not VARIANT_LABEL_RE.match(label):
        raise ValueError('its variant_label (at most 31 plain characters)')
    product = e['product']
    if product.endswith(' (%s)' % v):
        product = product[:-len(' (%s)' % v)]
    e = dict(e, variant=v, variant_label=label, product=product)
    if e.get('url') == DIST_URL + str(e.get('file')):   # esp32/dist's own: fetched beside firmware.json, as the standard ones
        del e['url']
    return e


def third_party_pins(efr=EFR):
    """The pins of efr32/third_party_images.json: 'images' (one per mode) and (variants) 'variants' (ZIGMon's own builds,
    one per mode and variant), checked (ValueError for a bad one, two for one mode and variant, or more than THIRD_PARTY_MAX),
    each with its kind; the standard ones first."""
    try:
        m = json.loads((Path(efr) / 'third_party_images.json').read_text())
    except OSError:
        return []
    out = []
    for key in ('images', 'variants'):
        for e in m.get(key) or []:
            why = third_party_problem(e)
            if not why and key == 'images' and e.get('variant'):
                why = 'a variant belongs under variants'
            if not why and key == 'variants':
                try:
                    e = variant_pin(e)
                except ValueError as x:
                    why = str(x)
            if why:
                raise ValueError('efr32/third_party_images.json: %s: %s' % (e.get('file') if isinstance(e, dict) else e, why))
            if any(x['mode'] == e['mode'] and x.get('variant', '') == e.get('variant', '') for x in out):
                raise ValueError('efr32/third_party_images.json pins two images for %s%s'
                                 % (e['mode'], ', variant ' + e['variant'] if e.get('variant') else ''))
            e = dict(e, kind=THIRD_PARTY_KIND[e['mode']])
            out.append({k: e[k] for k in THIRD_PARTY_KEYS if k in e})
    if len(out) > THIRD_PARTY_MAX:
        raise ValueError('efr32/third_party_images.json pins %d images: the gateway keeps %d' % (len(out), THIRD_PARTY_MAX))
    return out


def third_party_images(efr=EFR):
    """The pins as firmware.json carries them."""
    return [dict(e, third_party=True) for e in third_party_pins(efr)]


def third_party_check(entry, data):
    """An image for its pin: exactly its size and SHA-256, a .gbl the gateway takes, of its mode's kind."""
    data = bytes(data)
    if len(data) != entry['size']:
        raise ValueError('it is %d bytes, its pin says %d' % (len(data), entry['size']))
    if hashlib.sha256(data).hexdigest() != entry['sha256']:
        raise ValueError('its SHA-256 is not the pinned one (a changed byte)')
    app = gbl_walk(data)
    if app and app[2].startswith(RADIO_PRODUCT):
        raise ValueError('a ZIGMon radio image is no third-party image')
    if not app or not app[0] & THIRD_PARTY_MODES[entry['mode']]:
        raise ValueError('its application type %s is not of the mode %s (%s)'
                         % ('0x%x' % app[0] if app else '(none)', entry['mode'],
                            entry.get('kind') or THIRD_PARTY_KIND[entry['mode']]))
    return app


# (1.8.0) the SLZB-06U's TI CC2652P: Z-Stack images (Koenkk's builds, whole-flash binaries made from his .hex) shipped in
# esp32/dist and pinned in esp32/ti_images.json - copied into firmware.json as "radio_ti" (a key of its own: gateways before
# 1.8.0 skip it). Each one is checked as the gateway checks it (ti::imageCheck: a CC26xx program, the whole 352 KB flash,
# its CCFG keeping the bootloader and its backdoor on) and its "fingerprint" (the first 64 KB's CRC-32, how the gateway
# tells a silent router) must be what the pin says and what mod_tiradio.cpp's BUILTIN_KNOWN names.
TI_PINS = 'ti_images.json'
TI_MODES = {'coordinator': 'zstack_coordinator', 'router': 'zstack_router', 'thread_rcp': 'openthread_rcp', 'zigmon': 'zigmon_radio'}
TI_FLASH = 0x58000
TI_KEYS = ('mode', 'variant', 'variant_label', 'kind', 'target', 'board', 'product', 'version', 'file', 'url', 'size', 'sha256',
           'source', 'license')


def ti_image_problem(data):
    """None when data is a whole-flash CC2652P image the gateway installs, else why (as ti::imageCheck)."""
    if len(data) != TI_FLASH:
        return 'not the whole 352 KB flash (%d bytes)' % len(data)
    sp, rv = struct.unpack('<II', data[:8])
    if sp & 0xFFF00000 != 0x20000000 or not rv & 1 or (rv & ~1) >= TI_FLASH:
        return 'not a CC26xx program (its stack pointer or reset vector)'
    bl = struct.unpack('<I', data[TI_FLASH - 88 + 0x30:TI_FLASH - 88 + 0x34])[0]
    if bl >> 24 != 0xC5 or bl & 0xFF != 0xC5:
        return 'its CCFG disables the bootloader or its backdoor'
    return None


def ti_fingerprint(data):
    return '%08x' % (zlib.crc32(data[:0x10000]) & 0xFFFFFFFF)


def ti_pins(root=None):
    """The pins of esp32/ti_images.json, checked (ValueError), each with its kind; the standard ones first."""
    root = Path(root) if root else Path(SKETCH).resolve().parent
    try:
        m = json.loads((root / TI_PINS).read_text())
    except OSError:
        return []
    out = []
    for e in list(m.get('images') or []):
        if not isinstance(e, dict) or e.get('mode') not in TI_MODES:
            raise ValueError('esp32/%s: an image for no mode (coordinator, router)' % TI_PINS)
        if e.get('target') != 'cc2652p' or e.get('board') != 'slzb-06u':
            raise ValueError('esp32/%s: %s is not for cc2652p / slzb-06u' % (TI_PINS, e.get('file')))
        # shipped here: a whole-flash .bin; or (url) fetched by the gateway from its maker - a .bin or Intel .hex
        if not re.match(r'^[A-Za-z0-9][A-Za-z0-9._-]{0,75}\.%s$' % ('(?:bin|hex)' if e.get('url') else 'bin'), str(e.get('file') or '')):
            raise ValueError('esp32/%s: %s: its file name (a .bin)' % (TI_PINS, e.get('file')))
        if 'url' in e and not re.match(r'^https://[^\s"<>\\]{4,190}$', str(e.get('url') or '')):
            raise ValueError('esp32/%s: %s: its URL (https only)' % (TI_PINS, e.get('file')))
        if e.get('variant') and not VARIANT_RE.match(e['variant']):
            raise ValueError('esp32/%s: %s: its variant' % (TI_PINS, e.get('file')))
        if not re.match(r'^[0-9a-f]{64}$', str(e.get('sha256') or '')) or not isinstance(e.get('size'), int) or \
                not 64 <= e['size'] <= 1024 * 1024 or (not e.get('url') and e['size'] != TI_FLASH):
            raise ValueError('esp32/%s: %s: its size or sha256' % (TI_PINS, e.get('file')))
        if not re.match(r'^[0-9a-f]{8}$', str(e.get('fingerprint') or '')):
            raise ValueError('esp32/%s: %s: its fingerprint' % (TI_PINS, e.get('file')))
        for k in ('product', 'version', 'source', 'license'):
            if not isinstance(e.get(k), str) or not TEXT_RE.match(e[k]):
                raise ValueError('esp32/%s: %s: its %s' % (TI_PINS, e.get('file'), k))
        if any(x['mode'] == e['mode'] and x.get('variant', '') == e.get('variant', '') for x in out):
            raise ValueError('esp32/%s pins two images for %s' % (TI_PINS, e['mode']))
        e = dict(e, kind=TI_MODES[e['mode']])
        out.append(e)
    out.sort(key=lambda x: (x['mode'], 1 if x.get('variant') else 0))
    return out


def ti_entry(e):
    """A pin as firmware.json's radio_ti carries it (the fingerprint stays in the pins file: the gateway computes it)."""
    return {k: e[k] for k in TI_KEYS if k in e}


def ti_problems(dist=DIST, sketch=SKETCH, m=None):
    """(1.8.0) the TI images: each pin's file in esp32/dist exactly as pinned (size, SHA-256, the gateway's checks, the
    fingerprint), firmware.json's radio_ti exactly the pins, mod_tiradio.cpp knowing each fingerprint, no stray image."""
    dist, bad = Path(dist), []
    try:
        pins = ti_pins(Path(sketch).resolve().parent)
    except ValueError as x:
        return [str(x)]
    names = set()
    try:
        known = (Path(sketch) / 'mod_tiradio.cpp').read_text()
    except OSError:
        known = ''
    for e in pins:
        if e.get('url'):            # fetched by the gateway from its maker (not shipped here): its pin is what is checked
            if (known and ('0x%su' % e['fingerprint']) not in known):
                bad.append('mod_tiradio.cpp\'s BUILTIN_KNOWN does not name %s (%s)' % (e['file'], e['fingerprint']))
            continue
        names.add(e['file'])
        f = dist / e['file']
        if not f.is_file():
            bad.append('esp32/dist/%s (the pinned %s image) is missing' % (e['file'], e['mode']))
            continue
        data = f.read_bytes()
        why = ti_image_problem(data)
        if why:
            bad.append('esp32/dist/%s: %s' % (e['file'], why))
        if len(data) != e['size'] or hashlib.sha256(data).hexdigest() != e['sha256']:
            bad.append('esp32/dist/%s is not what esp32/%s pins (size, SHA-256)' % (e['file'], TI_PINS))
        if ti_fingerprint(data) != e['fingerprint']:
            bad.append('esp32/dist/%s: its fingerprint is %s, the pin says %s' % (e['file'], ti_fingerprint(data), e['fingerprint']))
        if known and ('0x%su' % e['fingerprint']) not in known:
            bad.append('mod_tiradio.cpp\'s BUILTIN_KNOWN does not name %s (%s)' % (e['file'], e['fingerprint']))
    stale = sorted(x.name for x in dist.glob('CC1352P2_CC2652P_*.bin') if x.name not in names)
    if stale:
        bad.append('esp32/dist holds TI images no pin names: %s' % ', '.join(stale))
    if m is not None and list(m.get('radio_ti') or []) != [ti_entry(e) for e in pins]:
        bad.append('firmware.json\'s radio_ti is not esp32/%s\'s images (run tools/build-firmware.sh)' % TI_PINS)
    if pins and not (dist / TI_NOTICE).is_file():
        bad.append('esp32/dist/%s (the licence note of the TI radio images) is missing' % TI_NOTICE)
    return bad


TI_NOTICE = 'zstack-NOTICE.txt'


def third_party_dist_problems(dist=DIST, efr=EFR):
    """(radio modes) the third-party images shipped in esp32/dist: each one a pin of efr32/third_party_images.json
    ('images' or 'variants') names, exactly as pinned (size, SHA-256, the gateway's GBL checks, the GBL application type
    of its kind); a pin without a URL, or whose URL is esp32/dist's, has its file there; no other slzb06Mg26_*.gbl there.
    The licence note beside them is check()'s."""
    dist, bad = Path(dist), []
    try:
        m = json.loads((Path(efr) / 'third_party_images.json').read_text())
    except (OSError, ValueError):
        m = {}
    pins = [e for e in list(m.get('images') or []) + list(m.get('variants') or []) if isinstance(e, dict)]
    names = set()
    for e in pins:
        name = str(e.get('file') or '')
        why = third_party_problem(e)
        if why:
            bad.append('efr32/third_party_images.json: %s: %s' % (name or e, why))
            continue
        names.add(name)
        f = dist / name
        if not f.is_file():
            if 'url' not in e or str(e.get('url')) == DIST_URL + name:
                bad.append('esp32/dist/%s (the pinned %s image) is missing (its pin points there)' % (name, e['mode']))
            continue
        try:
            third_party_check(e, f.read_bytes())
        except ValueError as x:
            bad.append('esp32/dist/%s: %s' % (name, x))
    stale = sorted(x.name for x in dist.glob('slzb06Mg26_*.gbl') if x.name not in names)
    if stale:
        bad.append('esp32/dist holds third-party images no pin names: %s' % ', '.join(stale))
    return bad


def third_party_notice_problems(dist=DIST):
    """The licence note beside shipped third-party images ([] when there is none to note, or it is there)."""
    dist = Path(dist)
    if any(dist.glob('slzb06Mg26_*.gbl')) and not (dist / THIRD_PARTY_NOTICE).is_file():
        return ['esp32/dist/%s (the licence note of the third-party radio images) is missing' % THIRD_PARTY_NOTICE]
    return []


def radio_entry(path, efr=EFR):
    data = Path(path).read_bytes()
    info = radio_inspect(data)
    want = efr32_version(efr)
    if info['version'] != want:
        raise ValueError('%s is ZIGMon radio %s, efr32/src/zr_app.h says %s' % (path, info['version'], want))
    return {'target': RADIO_TARGET, 'board': RADIO_BOARD, 'product': RADIO_PRODUCT, 'file': Path(path).name,
            'version': info['version'], 'size': info['size'], 'sha256': info['sha256'],
            'sources_sha256': efr32_sources_sha256(efr)}


def embedded_radio(sketch=SKETCH):
    """(version, sha256) of the radio image the ESP image embeds (efr32_fw.h), or None."""
    try:
        t = (Path(sketch) / 'efr32_fw.h').read_text()
    except OSError:
        return None
    v = re.search(r'^#define\s+EFR32_FW_VERSION\s+"([^"]+)"', t, re.M)
    h = re.search(r'^#define\s+EFR32_FW_SHA256\s+"([0-9a-f]{64})"', t, re.M)
    return (v.group(1), h.group(1)) if v and h else None


# (1.7.0) The source package holds one Arduino IDE project per board this release is built for: a folder per
# variant, the sketch folder ZigmonGateway/ in it (Arduino IDE opens a sketch from a folder named like its .ino)
# with gw_config.h already naming the board, and ARDUINO-IDE.txt with the Tools menu to set. (folder, chip, board
# id, the GW_BOARD line of gw_config.h to uncomment or None, the Tools menu as build-firmware.sh's "ide" JSON says it.)
_CUSTOM = "Custom (the sketch's partitions.csv: 2 x 6 MB app slots)"
VARIANTS = (
    ('ESP32-S3-N16R8', 'esp32s3', GENERIC, None,
     {"board": "ESP32S3 Dev Module", "flash_mode": "QIO 80MHz", "flash_size": "16MB (128Mb)", "partition_scheme": _CUSTOM,
      "psram": "OPI PSRAM", "usb_cdc_on_boot": "Disabled", "usb_mode": "Hardware CDC and JTAG", "cpu_frequency": "240MHz (WiFi)",
      "core_debug_level": "None"}),
    ('SMLIGHT-SLZB-06Mg26U', 'esp32s3', 'slzb-06mg26u', 'GW_BOARD_SLZB06MG26U',
     {"board": "ESP32S3 Dev Module", "flash_mode": "DIO 80MHz", "flash_size": "16MB (128Mb)", "partition_scheme": _CUSTOM,
      "psram": "QSPI PSRAM", "usb_cdc_on_boot": "Enabled", "usb_mode": "Hardware CDC and JTAG", "cpu_frequency": "240MHz (WiFi)",
      "core_debug_level": "None", "defines": "GW_BOARD=GW_BOARD_SLZB06MG26U (or in gw_config.h)"}),
    ('SMLIGHT-SLZB-06U', 'esp32s3', 'slzb-06u', 'GW_BOARD_SLZB06U',
     {"board": "ESP32S3 Dev Module", "flash_mode": "DIO 80MHz", "flash_size": "16MB (128Mb)", "partition_scheme": _CUSTOM,
      "psram": "QSPI PSRAM", "usb_cdc_on_boot": "Enabled", "usb_mode": "Hardware CDC and JTAG", "cpu_frequency": "240MHz (WiFi)",
      "core_debug_level": "None", "defines": "GW_BOARD=GW_BOARD_SLZB06U (or in gw_config.h)"}),
    ('Waveshare-ESP32-C5-WIFI6-KIT', 'esp32c5', 'ws-c5-wifi6-kit', 'GW_BOARD_WS_C5KIT',
     {"board": "ESP32C5 Dev Module", "flash_mode": "QIO", "flash_freq": "80MHz", "flash_size": "16MB (128Mb)",
      "partition_scheme": _CUSTOM, "psram": "Enabled", "usb_cdc_on_boot": "Disabled", "cpu_frequency": "240MHz (WiFi)",
      "core_debug_level": "None", "defines": "GW_BOARD=GW_BOARD_WS_C5KIT (or in gw_config.h)"}),
    ('M5Stack-Core2', 'esp32', 'm5stack-core2', 'GW_BOARD_M5CORE2',
     {"board": "ESP32 Dev Module", "flash_mode": "QIO", "flash_freq": "80MHz", "flash_size": "16MB (128Mb)",
      "partition_scheme": _CUSTOM, "psram": "Enabled", "cpu_frequency": "240MHz (WiFi/BT)", "core_debug_level": "None",
      "defines": "GW_BOARD=GW_BOARD_M5CORE2 (or in gw_config.h)",
      "sections_ld": "tools/esp32_iram_ld.py: the core's sections.ld with libc's optional groups in flash (README_ARDUINO.txt)"}),
    ('ESP32-C5-N16R8', 'esp32c5', GENERIC, None,
     {"board": "ESP32C5 Dev Module", "flash_mode": "QIO", "flash_freq": "80MHz", "flash_size": "16MB (128Mb)",
      "partition_scheme": _CUSTOM, "psram": "Enabled", "usb_cdc_on_boot": "Disabled", "cpu_frequency": "240MHz (WiFi)",
      "core_debug_level": "None"}),
    # (Pico) the Raspberry Pi Pico 2 W on Earle Philhower's arduino-pico core, with the platform library beside it
    ('Raspberry-Pi-Pico-2-W', 'rp2350', 'rpi-pico2w', 'GW_BOARD_PICO2W',
     {"board": "Raspberry Pi Pico 2W", "flash_size": "4MB (Sketch: 2MB, FS: 2MB)", "cpu_frequency": "150 MHz",
      "cpu_arch": "ARM", "os": "FreeRTOS SMP", "ip_bt_stack": "IPv4 + Bluetooth", "usb_stack": "Pico SDK",
      "optimize": "Small (-Os) (standard)", "defines": "GW_BOARD=GW_BOARD_PICO2W (or in gw_config.h)",
      "library": "libraries/ZigmonPico (copy into your Arduino libraries folder)"}),
)
_IDE_WORDS = (('board', 'Board'), ('flash_mode', 'Flash Mode'), ('flash_freq', 'Flash Frequency'), ('flash_size', 'Flash Size'),
              ('partition_scheme', 'Partition Scheme'), ('psram', 'PSRAM'), ('usb_cdc_on_boot', 'USB CDC On Boot'),
              ('usb_mode', 'USB Mode'), ('cpu_frequency', 'CPU Frequency'), ('core_debug_level', 'Core Debug Level'),
              ('cpu_arch', 'CPU Architecture'), ('os', 'Operating System'), ('ip_bt_stack', 'IP/Bluetooth Stack'),
              ('usb_stack', 'USB Stack'), ('optimize', 'Optimize'))
_TITLES = {'ESP32-S3-N16R8': 'an ESP32-S3 board (ESP32-S3-N16R8, DevKitC-1 and clones)',
           'SMLIGHT-SLZB-06Mg26U': 'the SMLIGHT SLZB-06Mg26U',
           'SMLIGHT-SLZB-06U': 'the SMLIGHT SLZB-06U (the same board with a TI CC2652P radio)',
           'Waveshare-ESP32-C5-WIFI6-KIT': 'the Waveshare ESP32-C5-WIFI6-KIT (N16R8, N16R4, ...)',
           'ESP32-C5-N16R8': 'another ESP32-C5 board (ESP32-C5-DevKitC-1 and clones)',
           'M5Stack-Core2': 'the M5Stack Core2 (v1.0 AXP192 and v1.1 AXP2101)',
           'Raspberry-Pi-Pico-2-W': 'the Raspberry Pi Pico 2 W (RP2350 + CYW43439, arduino-pico)'}


def variant_sources(sketch, define):
    """{relative path: bytes} of one variant's sketch: the sketch, gw_config.h naming the board."""
    sketch = Path(sketch)
    out = {f: (sketch / f).read_bytes() for f in sketch_files(sketch)}
    if define:
        line = ('// #define GW_BOARD %s' % define).encode()
        cfg = out['gw_config.h']
        if cfg.count(line) != 1:
            raise ValueError('gw_config.h has no line "%s"' % line.decode())
        out['gw_config.h'] = cfg.replace(line, line[3:] + b'   // this folder\'s board (the source package)', 1)
    return out


BUILD_SH = Path(__file__).resolve().parent / 'build-firmware.sh'
_LIB_WHY = {'NimBLE-Arduino': 'Bluetooth LE (locks, sensors, tags, the BLE proxy)',
            'ArduinoJson': 'JSON (the web UI, ZIGMon, settings)',
            'IRremoteESP8266': 'infrared (air conditioners, remotes)',
            'rc-switch': '433 MHz remotes and sockets',
            'SmartRC-CC1101-Driver-Lib': 'the CC1101 433 MHz radio',
            'RF24': 'the nRF24L01+ of the Light remotes module',
            'M5GFX': 'the M5Stack Core2\'s display and touch panel (only its build uses it)'}


def build_pins(path=None):
    """(5.81) What tools/build-firmware.sh builds with: {core, core_version, core_index, libs: [(name, version)]} - read
    from its own lines, so the source package's install guide can never name other versions than the release has."""
    text = Path(path or BUILD_SH).read_text()
    get = lambda k: re.search(r'^%s="([^"]+)"' % k, text, re.M).group(1)
    libs = re.search(r'^LIBS=\((.*?)^\)', text, re.M | re.S).group(1)
    return {'core': get('CORE'), 'core_version': get('CORE_VERSION'), 'core_index': get('CORE_INDEX'),
            'libs': [tuple(x.split('@', 1)) for x in re.findall(r'"([^"@]+@[^"]+)"', libs)]}


PICO_BUILD_SH = ROOT / 'esp32' / 'pico' / 'build.sh'
PICO_LIB = ROOT / 'esp32' / 'pico' / 'ZigmonPico'
PICO_CORE_INDEX = 'https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json'


def pico_pins(path=None):
    """(Pico) What esp32/pico/build.sh builds with: the rp2040 core's version, Mbed TLS's, the libraries."""
    text = Path(path or PICO_BUILD_SH).read_text()
    core = re.search(r'PICO_CORE_VERSION="\$\{PICO_CORE_VERSION:-([0-9.]+)\}"', text).group(1)
    mb = re.search(r'^MBEDTLS_VER=([0-9.]+)', text, re.M).group(1)
    aj = [v for n, v in build_pins()['libs'] if n == 'ArduinoJson']
    return {'core': 'rp2040:rp2040', 'core_version': core, 'core_index': PICO_CORE_INDEX, 'mbedtls': mb,
            'libs': [('ArduinoJson', aj[0] if aj else '7')]}


def pico_mbedtls_dir():
    """(Pico) Mbed TLS's sources for the source package's ZigmonPico (as esp32/pico/build.sh fetches them), or None."""
    d = os.environ.get('ZIGMON_MBEDTLS_DIR') or os.path.join(os.environ.get('TMPDIR', '/tmp'), 'zigmon-gw-linux-deps',
                                                             'mbedtls-' + pico_pins()['mbedtls'])
    return Path(d) if (Path(d) / 'include' / 'mbedtls' / 'version.h').is_file() else None


def is_pico_mbedtls(name):
    """(Pico) a source package entry that is Mbed TLS's own (not compared byte for byte: fetched, not in the tree)."""
    return '/libraries/ZigmonPico/' in name and any(
        x in name for x in ('/src/mbedtls/', '/src/psa/', '/src/mbedtls_lib/', 'MBEDTLS-LICENSE'))


def pico_lib_entries(prefix):
    """(Pico) [(name, bytes or None)] of the ZigmonPico library in the source package: esp32/pico/ZigmonPico and,
    when its sources are here, Mbed TLS staged as esp32/pico/stage.py stages it for the build."""
    out = []
    files = sorted(str(p.relative_to(PICO_LIB)).replace(os.sep, '/') for p in PICO_LIB.rglob('*') if p.is_file())
    dirs = sorted({'/'.join(f.split('/')[:i]) for f in files for i in range(1, f.count('/') + 1)})
    base = prefix + 'libraries/ZigmonPico/'
    out += [(prefix + 'libraries/', None), (base, None)] + [(base + d + '/', None) for d in dirs]
    out += [(base + f, (PICO_LIB / f).read_bytes()) for f in files]
    mb = pico_mbedtls_dir()
    if mb:
        out.append((base + 'MBEDTLS-LICENSE', (mb / 'LICENSE').read_bytes()))
        for sub in ('mbedtls', 'psa'):
            out.append((base + 'src/%s/' % sub, None))
            for f in sorted((mb / 'include' / sub).iterdir()):
                data = f.read_bytes()
                if sub == 'mbedtls' and f.name == 'mbedtls_config.h':
                    data += b'\n/* ZIGMon (Pico): the platform\'s additions */\n#include "zgw_pico_mbedtls.h"\n'
                out.append((base + 'src/%s/%s' % (sub, f.name), data))
        out.append((base + 'src/mbedtls_lib/', None))
        for f in sorted((mb / 'library').iterdir()):
            if f.suffix in ('.c', '.h'):
                out.append((base + 'src/mbedtls_lib/' + f.name, f.read_bytes()))
    return out


def install_text():
    """(5.81) The install guide of the source package: Arduino IDE, the board package, every library at the version
    the release was built with, and the same with arduino-cli."""
    p = build_pins()
    w = max(len(n) for n, _v in p['libs']) + 2
    lines = ['WHAT TO INSTALL (once)', '',
             '1. Arduino IDE 2.3 or newer (https://www.arduino.cc/en/software).', '',
             '2. The board package - "esp32 by Espressif Systems", version %s exactly:' % p['core_version'],
             '   File > Preferences > Additional boards manager URLs, add:',
             '     %s' % p['core_index'],
             '   Tools > Board > Boards Manager, search "esp32", pick "esp32 by Espressif Systems", version %s, Install.'
             % p['core_version'],
             '   (Not "Arduino ESP32 Boards" by Arduino - that is another package.)', '',
             '3. The libraries - Tools > Manage Libraries (Sketch > Include Library > Manage Libraries), each by its name,',
             '   at exactly this version (the version list beside Install):']
    for n, v in p['libs']:
        lines.append('     %s%s %s' % (n.ljust(w), v.ljust(8), _LIB_WHY.get(n, '')))
    lines += ['   Nothing else is needed: Wi-Fi, Ethernet (W5500), HTTPS, mbedTLS, Preferences and the USB come with the',
              '   board package. If the IDE offers to install dependencies of a library, "Install all" is fine.', '',
              '4. Open the folder of your board below, its ZigmonGateway/ZigmonGateway.ino, and set Tools as its',
              '   ARDUINO-IDE.txt says - the Partition Scheme "Custom" takes the sketch\'s partitions.csv (16 MB flash).', '',
              'The same with arduino-cli:',
              '  arduino-cli config add board_manager.additional_urls %s' % p['core_index'],
              '  arduino-cli core update-index',
              '  arduino-cli core install %s@%s' % (p['core'], p['core_version'])]
    lines.append('  arduino-cli lib install ' + ' '.join('"%s@%s"' % (n, v) for n, v in p['libs']))
    lines += ['',
              'The first flash of a new ESP is easiest from ZIGMon itself: Settings > Devices > Flash a new ESP (Chrome or',
              'Edge, over USB). Later updates go over the air: Sketch > Export Compiled Binary, then drop',
              'ZigmonGateway.ino.bin on the Firmware card in ZIGMon.', '']
    return lines


def ide_text(folder, chip, board, define, ide, version=None):
    lines = ['ZIGMon ESP32 Gateway%s for %s' % (' ' + version if version else '', _TITLES.get(folder, folder)), '',
             'Arduino IDE: File > Open > %s/%s/%s.ino, then Tools:' % (folder, NAME, NAME)]
    for k, w in _IDE_WORDS:
        if ide.get(k):
            lines.append('  %-18s %s' % (w + ':', ide[k]))
    lines.append('')
    if define:
        lines.append('gw_config.h already sets #define GW_BOARD %s (board id "%s").' % (define, board))
    else:
        lines.append('gw_config.h sets no board: the generic profile of the %s.' % chip.upper().replace('ESP32', 'ESP32-'))
    if board == 'm5stack-core2':
        # (1.14.0) its IRAM does not hold Wi-Fi, Bluetooth Classic and the display with the core's own sections.ld
        lines += ['The Core2 needs one more step before it links (else: "region iram0_0_seg overflowed"): the core\'s',
                  'sections.ld with libc\'s optional groups in flash. With Python 3, in this folder:',
                  '  python3 esp32_iram_ld.py <the core>/tools/esp32-libs/<version>/ld/sections.ld patched-ld',
                  'then copy patched-ld/sections.ld over the core\'s (keep a copy of the original). Only classic-ESP32',
                  'builds read that file (the S3 and C5 have their own); they work with it too, a little slower. The core:',
                  '  Linux ~/.arduino15/packages/esp32, Windows %LOCALAPPDATA%\\Arduino15\\packages\\esp32,',
                  '  macOS ~/Library/Arduino15/packages/esp32. tools/build-firmware.sh does it by itself.', '']
    if chip == PICO_CHIP:
        pp = pico_pins()
        lines += ['Board package: "Raspberry Pi Pico/RP2040/RP2350" by Earle F. Philhower, III, version %s' % pp['core_version'],
                  '  (File > Preferences > Additional boards manager URLs: %s)' % pp['core_index'],
                  'Libraries: %s, and libraries/ZigmonPico from this folder (the platform layer with Mbed TLS):' % ', '.join(
                      '%s %s' % x for x in pp['libs']),
                  '  copy libraries/ZigmonPico into your Arduino libraries folder (Documents/Arduino/libraries).',
                  'Then Sketch > Export Compiled Binary. The first install: hold BOOTSEL, plug the Pico in, copy',
                  'ZigmonGateway.ino.uf2 to the RP2350 drive (ZIGMon\'s "Flash a new device" guides it). The update over the',
                  'air is the gzip image tools/esp32_fw_dist.py pico-ota makes of ZigmonGateway.ino.bin (the release has it).', '']
        return '\n'.join(lines).encode()
    p = build_pins()
    lines += ['Board package: esp32 by Espressif Systems %s; libraries: %s' % (p['core_version'], ', '.join('%s %s' % x for x in p['libs'])),
              '(README.txt beside this folder: how to install them.)',
              'Then Sketch > Export Compiled Binary: ZigmonGateway.ino.bin is the image ZIGMon installs over the air.', '']
    return '\n'.join(lines).encode()


def readme_text():
    lines = ['ZIGMon ESP32 Gateway - the sources for Arduino IDE, one folder per board:', '']
    for folder, chip, board, define, ide in VARIANTS:
        lines.append('  %-30s %s' % (folder + '/', _TITLES.get(folder, folder)))
    lines += ['', 'Each folder holds the sketch folder ZigmonGateway/ (open ZigmonGateway.ino in it) with gw_config.h set for',
              'that board, and ARDUINO-IDE.txt with the settings of the Tools menu. The sketches differ only in that line.',
              'The web pages are built into the sketch (web_assets.h); their sources are once in web-sources/ - to change a',
              'page, edit them there and run tools/esp32-embed-web.py from the ZIGMon repository.', '']
    lines += install_text()
    pp = pico_pins()
    lines += ['THE RASPBERRY PI PICO 2 W (folder %s/)' % PICO_FOLDER, '',
              'Another board package and one more library, instead of the esp32 ones:',
              '1. Additional boards manager URLs: %s' % pp['core_index'],
              '   Boards Manager: "Raspberry Pi Pico/RP2040/RP2350" by Earle F. Philhower, III, version %s exactly.' % pp['core_version'],
              '2. Libraries: ArduinoJson %s (Manage Libraries), and %s/libraries/ZigmonPico copied into your Arduino' % (pp['libs'][0][1], PICO_FOLDER),
              '   libraries folder (Documents/Arduino/libraries): the ESP-IDF calls on the Pico, with Mbed TLS %s.' % pp['mbedtls'],
              '3. Open %s/ZigmonGateway/ZigmonGateway.ino and set Tools as its ARDUINO-IDE.txt says.' % PICO_FOLDER,
              'With arduino-cli: core install rp2040:rp2040@%s, then compile with' % pp['core_version'],
              '  --fqbn rp2040:rp2040:rpipico2w:os=freertos,ipbtstack=ipv4btcble,flash=4194304_2097152 --libraries <that folder>/libraries',
              'The first install is the UF2: hold BOOTSEL, plug the Pico in, copy the .uf2 to the RP2350 drive. ZIGMon\'s',
              '"Flash a new device" and the desktop app guide it, then set the Wi-Fi up over USB as for an ESP.', '']
    return '\n'.join(lines).encode()


def src_zip_entries(sketch):
    """[(name, bytes or None for a directory)] of the source package, in order."""
    out = [('README.txt', readme_text())]
    web = {}
    for folder, chip, board, define, ide in VARIANTS:
        files = variant_sources(sketch, define)
        # (5.83) the web pages' sources once, beside the folders: Arduino IDE builds from web_assets.h (they are embedded
        # there), and five copies of them pushed the package over the 8 MB every ZIGMon since 5.61 takes
        web.update({f[len(WEB_DIR):]: d for f, d in files.items() if f.startswith(WEB_DIR)})
        files = {f: d for f, d in files.items() if not f.startswith(WEB_DIR)}
        dirs = sorted({'/'.join(f.split('/')[:i]) for f in files for i in range(1, f.count('/') + 1)})
        out.append((folder + '/', None))
        out.append((folder + '/ARDUINO-IDE.txt', ide_text(folder, chip, board, define, ide)))
        if board == 'm5stack-core2':   # (1.14.0) the linker script step its ARDUINO-IDE.txt explains
            out.append((folder + '/esp32_iram_ld.py', (Path(__file__).resolve().parent / 'esp32_iram_ld.py').read_bytes()))
        for d in [''] + dirs:
            out.append(('%s/%s/%s' % (folder, NAME, d + '/' if d else ''), None))
        for f in sorted(files, key=lambda s: s.encode('utf-8')):
            out.append(('%s/%s/%s' % (folder, NAME, f), files[f]))
        if chip == PICO_CHIP:   # (Pico) the platform library the sketch needs, beside it
            out += pico_lib_entries(folder + '/')
    if web:
        out.append((WEB_FOLDER + '/', None))
        for f in sorted(web, key=lambda s: s.encode('utf-8')):
            out.append(('%s/%s' % (WEB_FOLDER, f), web[f]))
    return out


WEB_DIR = 'web/'                  # the sketch's web pages (embedded into web_assets.h by tools/esp32-embed-web.py)
SRC_OLD_MOST = 8 * 1024 * 1024   # (1.11.0) the most ZIGMon up to 5.86 accepts under firmware.json 'source'
WEB_FOLDER = 'web-sources'        # ... in the source package: once, beside the board folders


def make_src_zip(sketch, out):
    """ZigmonGateway.zip: (1.7.0) README.txt and a folder per board (VARIANTS), each with ARDUINO-IDE.txt and the
    sketch folder ZigmonGateway/ (gw_config.h naming its board) - nothing else."""
    when = time.localtime()[:6]          # every entry dated the build's time, as a zip made by hand is
    tmp = Path(str(out) + '.part')
    with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, data in src_zip_entries(sketch):
            zi = zipfile.ZipInfo(name, when)
            zi.create_system = 3
            if data is None:
                zi.external_attr = (0o40755 << 16) | 0x10
                z.writestr(zi, b'')
            else:
                zi.external_attr = 0o100644 << 16
                zi.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(zi, data, compresslevel=9)
    os.replace(str(tmp), str(out))


def zip_names(path):
    with zipfile.ZipFile(path) as z:
        return z.namelist()


def expected_zip_names(sketch=SKETCH):
    return sorted(n for n, _d in src_zip_entries(sketch))


def zip_problems(path, sketch=SKETCH):
    """What is wrong with a source package: its names, and every file's bytes, against src_zip_entries()."""
    want = [(n, d) for n, d in src_zip_entries(sketch) if not is_pico_mbedtls(n)]   # (Pico) Mbed TLS: fetched, not ours
    with zipfile.ZipFile(path) as z:
        if sorted(n for n in z.namelist() if not is_pico_mbedtls(n)) != sorted(n for n, _d in want):
            return ['the names are not README.txt and a folder per board with the sketch\'s files']
        # (the release machine has Mbed TLS: esp32/pico/build.sh fetched it into the same place pico_mbedtls_dir() looks)
        if pico_mbedtls_dir() and not any(is_pico_mbedtls(n) and n.endswith('/ssl_tls.c') for n in z.namelist()):
            return ['the Pico 2 W folder\'s ZigmonPico library has no Mbed TLS (esp32/pico/build.sh fetches it)']
        bad = [n for n, d in want if d is not None and z.read(n) != d]
    return ['%s differs from the sketch' % n for n in bad[:5]]


def pico_marker(data):
    """(Pico) The one ZGWFW1 marker of a Pico program (the .bin arduino-pico builds), as bytes; ValueError otherwise."""
    found = {m.group(0) for m in MARKER_RE.finditer(bytes(data))}
    if len(found) != 1:
        raise ValueError('%d ZGWFW1 markers in the program (one is wanted)' % len(found))
    return found.pop()


def make_pico_ota(program, out=None):
    """(Pico) The update image of a Pico program: gzip (deflate, level 9) with the program's ZGWFW1 marker as the gzip
    header's comment (FLG.FCOMMENT) - the gateway and ZIGMon read what it is without inflating it, arduino-pico's OTA
    bootloader skips the comment and inflates the program over the flash. Returns the bytes (and writes out)."""
    data = Path(program).read_bytes() if not isinstance(program, (bytes, bytearray)) else bytes(program)
    mk = pico_marker(data)
    if b'|%s|' % PICO_CHIP.encode() not in mk:
        raise ValueError('the program\'s marker is not for %s: %s' % (PICO_CHIP, mk.decode('ascii', 'replace')))
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    body = c.compress(data) + c.flush()
    head = b'\x1f\x8b\x08\x10' + struct.pack('<I', 0) + b'\x02\xff' + mk + b'\x00'
    gz = head + body + struct.pack('<II', zlib.crc32(data) & 0xFFFFFFFF, len(data) & 0xFFFFFFFF)
    if out:
        Path(out).write_bytes(gz)
    return gz


def pico_ota_parts(gz):
    """(Pico) (marker bytes, the program) of an update image, or ValueError in words."""
    gz = bytes(gz)
    if len(gz) < 18 or gz[:3] != b'\x1f\x8b\x08':
        raise ValueError('not a Pico 2 W update (no gzip header)')
    flg = gz[3]
    if not flg & 0x10:
        raise ValueError('the gzip header has no comment: no ZGWFW1 marker')
    at = 10
    if flg & 0x04:
        at += 2 + (gz[at] | gz[at + 1] << 8)
    if flg & 0x08:
        at = gz.index(b'\x00', at) + 1
    end = gz.index(b'\x00', at)
    mk = gz[at:end]
    if not MARKER_RE.fullmatch(mk):
        raise ValueError('the gzip header\'s comment is not a ZGWFW1 marker')
    at = end + 1
    if flg & 0x02:
        at += 2
    d = zlib.decompressobj(-15)
    prog = d.decompress(gz[at:])
    if not d.eof:
        raise ValueError('the compressed program is cut short')
    crc, size = struct.unpack('<II', d.unused_data[:8]) if len(d.unused_data) >= 8 else (None, None)
    if crc != zlib.crc32(prog) & 0xFFFFFFFF or size != len(prog) & 0xFFFFFFFF:
        raise ValueError('the compressed program does not match its CRC-32 or size')
    if pico_marker(prog) != mk:
        raise ValueError('the marker in the gzip header is not the program\'s own')
    return mk, prog


def make_uf2(program, out=None, family=UF2_FAMILY_RP2350_ARM_S, base=PICO_FLASH_AT):
    """(Pico) A UF2 of a program (256-byte payloads, the RP2350 ARM family): what the RP2350's BOOTSEL drive takes."""
    data = Path(program).read_bytes() if not isinstance(program, (bytes, bytearray)) else bytes(program)
    n = (len(data) + 255) // 256
    blocks = []
    for i in range(n):
        chunk = data[i * 256:(i + 1) * 256].ljust(256, b'\x00')
        hdr = struct.pack('<IIIIIIII', UF2_MAGIC[0], UF2_MAGIC[1], UF2_FLAG_FAMILY, base + i * 256, 256, i, n, family)
        blocks.append(hdr + chunk + b'\x00' * (476 - 256) + struct.pack('<I', UF2_MAGIC[2]))
    uf2 = b''.join(blocks)
    if out:
        Path(out).write_bytes(uf2)
    return uf2


def uf2_program(uf2):
    """(Pico) The program a UF2 writes (contiguous from the flash's start), or ValueError: every block's magic, the
    RP2350 ARM family, 256-byte payloads in order from 0x10000000."""
    uf2 = bytes(uf2)
    if not uf2 or len(uf2) % 512:
        raise ValueError('not a UF2 (its size is not a whole number of 512-byte blocks)')
    out = bytearray()
    blocks = [uf2[i:i + 512] for i in range(0, len(uf2), 512)]
    for i, b in enumerate(blocks):
        m0, m1 = struct.unpack('<II', b[:8])
        if (m0, m1) != UF2_MAGIC[:2] or struct.unpack('<I', b[508:])[0] != UF2_MAGIC[2]:
            raise ValueError('block %d is not a UF2 block (magic)' % i)
    # picotool's RP2350-E10 workaround first: a few blocks of the "absolute" family (written nowhere useful), skipped
    while blocks and struct.unpack('<I', blocks[0][28:32])[0] == UF2_FAMILY_ABSOLUTE:
        blocks = blocks[1:]
    n = len(blocks)
    if not n:
        raise ValueError('no RP2350 blocks')
    for i, b in enumerate(blocks):
        _m0, _m1, flags, addr, size, no, total, fam = struct.unpack('<IIIIIIII', b[:32])
        if not flags & UF2_FLAG_FAMILY or fam != UF2_FAMILY_RP2350_ARM_S:
            raise ValueError('block %d is not for the RP2350 (ARM): family 0x%08x' % (i, fam))
        if size != 256 or no != i or total != n or addr != PICO_FLASH_AT + 256 * i:
            raise ValueError('block %d is out of order or not 256 bytes' % i)
        out += b[32:32 + 256]
    return bytes(out)


def pico_problems(ota, uf2=None):
    """(Pico) [] when an update image (and its UF2) are a Pico 2 W build of one program, else what is wrong."""
    try:
        mk, prog = pico_ota_parts(ota)
    except (ValueError, zlib.error) as x:   # (5.96.2) a damaged image: said, not a traceback
        return ['not a readable Pico update image (%s)' % x]
    bad = []
    if len(prog) > PICO_APP_MAX:
        bad.append('the program is %d bytes: the Pico 2 W build may take at most %d (2 MB of flash)' % (len(prog), PICO_APP_MAX))
    if b'|%s|' % PICO_CHIP.encode() not in mk or not mk.endswith(b'|%s|' % PICO_BOARD.encode()):
        bad.append('the marker is not for %s / %s' % (PICO_CHIP, PICO_BOARD))
    if uf2 is not None:
        try:
            up = uf2_program(uf2)
        except ValueError as x:
            bad.append('the UF2: %s' % x)
        else:
            if up.rstrip(b'\x00') != prog.rstrip(b'\x00') or len(up) < len(prog):
                bad.append('the UF2 does not write the same program as the update image')
    return bad


def inspect_bin(data):
    """(version, chip, protocol, build) of a gateway app image, or ValueError."""
    return inspect_bin_board(data)[:4]


def inspect_bin_board(data):
    """(version, chip, protocol, build, board) of a gateway app image (board "generic" when its marker
    has no sixth field), or ValueError."""
    if bytes(data[:2]) == b'\x1f\x8b':   # (Pico) the Pico 2 W's update: the marker is the gzip header's comment
        mk, _prog = pico_ota_parts(data)
        v, chip, proto, build, board = [x.decode('ascii', 'replace') if x is not None else None
                                        for x in MARKER_RE.fullmatch(mk).groups()]
        if chip != PICO_CHIP:
            raise ValueError('a gzip update whose marker says %s, not %s' % (chip, PICO_CHIP))
        return v, chip, int(proto), int(build), board or GENERIC
    elf = data[:4] == b'\x7fELF'
    if len(data) < 64 or (data[0] != 0xE9 and not elf):
        raise ValueError('not an ESP app image (no 0xE9 magic) nor a Raspberry Pi program (ELF)')
    if elf and (data[4] != 2 or (data[18] | data[19] << 8) != 183):
        raise ValueError('a program, but not a 64-bit arm64 one (the Raspberry Pi build)')
    found = {m.groups() for m in MARKER_RE.finditer(data)}
    if len(found) != 1:
        raise ValueError('%d ZGWFW1 markers in the image (one is wanted)' % len(found))
    v, chip, proto, build, board = [x.decode('ascii', 'replace') if x is not None else None for x in found.pop()]
    if elf != (chip == 'linux'):
        raise ValueError('the marker says %s, the file is %s' % (chip, 'a program (ELF)' if elf else 'an ESP image'))
    if chip == PICO_CHIP:
        raise ValueError('the marker says %s: a Pico 2 W update is the gzip image (make_pico_ota), not the program' % chip)
    return v, chip, int(proto), int(build), board or GENERIC


def _has_bootloader(data):
    """The chip's bootloader where its ROM reads it: 0x0 (S3, C3), 0x1000 (the classic ESP32), (1.7.0) 0x2000 (C5),
    with only erased flash (0xFF) before it."""
    for at in (0, 0x1000, 0x2000):
        if len(data) > at and data[at] == 0xE9 and all(b == 0xFF for b in data[:at]):
            return True
    return False


def make_factory(merged, app, out):
    """The first flash over USB, written at 0x0: the first 64 KB of the core's merged image (bootloader,
    partition table, boot_app0) and then exactly the app - not padded to the flash size."""
    m, a = Path(merged).read_bytes(), Path(app).read_bytes()
    if len(m) < APP_AT + len(a) or m[APP_AT:APP_AT + len(a)] != a:
        raise ValueError('%s does not hold %s at 0x%x' % (merged, app, APP_AT))
    head = m[:APP_AT]
    if not _has_bootloader(head):
        raise ValueError('%s does not start with a bootloader' % merged)
    Path(out).write_bytes(head + a)


def check_factory(data, app, table=None):
    """None when data is the factory image of app (the bootloader, the partition table at 0x8000, the
    app at 0x10000), else why. table: the partition table it must carry (sketch_partitions()), if any."""
    if len(data) != APP_AT + len(app) or data[APP_AT:] != app:
        return 'it does not end with the app image at 0x10000'
    if not _has_bootloader(data):
        return 'it does not start with a bootloader (at 0x0, 0x1000 or 0x2000)'
    if data[PT_AT:PT_AT + 2] != b'\xaa\x50':
        return 'it has no partition table at 0x8000'
    if table is not None and read_partition_table(data[PT_AT:APP_AT]) != table:
        return "its partition table is not the sketch's partitions.csv"
    return None


def app_size_problem(size, name='the app image'):
    """None when an app image of size bytes fits the app slots of the layouts in use (OTA_MAX), else why."""
    if size > OTA_MAX:
        return ('%s is %d bytes, over %d (6 MB): it does not fit the app slots of the 2 x 6 MB partition layout '
                '(the sketch\'s partitions.csv; SMLIGHT\'s 6.3 MB slots on the SLZB-06Mg26U). Make the firmware '
                'smaller. (A gateway still on the old 3 MB layout refuses an image over its slot by itself - '
                'core_ota.cpp, installProblem\'s partition check - and is moved once over USB, esp32/README.md)'
                % (name, size, OTA_MAX))
    return None


def app_size_warning(size, name='the app image'):
    """None when an app image of size bytes also fits the old 3 MB slots (OLD_SLOT), else a warning (no failure)."""
    if OTA_MAX >= size > OLD_SLOT:
        return ('warning: %s is %d bytes, over %d (3 MB): gateways still on the old 3 MB layout '
                '("16M Flash (3MB APP/9.9MB FATFS)") can\'t take this over the air - move them to the 6 MB layout '
                'first (esp32/README.md: moving a gateway to the new layout, once over USB)' % (name, size, OLD_SLOT))
    return None


def _num(x):
    x = x.strip()
    if x[-1:] in ('K', 'k', 'M', 'm'):
        return int(x[:-1], 0) * (1024 if x[-1] in 'Kk' else 1024 * 1024)
    return int(x, 0)


_PT_TYPES = {'app': 0x00, 'data': 0x01}
_PT_SUBTYPES = {0x00: {'factory': 0x00, 'test': 0x20, **{'ota_%d' % i: 0x10 + i for i in range(16)}},
                0x01: {'ota': 0x00, 'phy': 0x01, 'nvs': 0x02, 'coredump': 0x03, 'nvs_keys': 0x04, 'efuse': 0x05,
                       'undefined': 0x06, 'esphttpd': 0x80, 'fat': 0x81, 'spiffs': 0x82, 'littlefs': 0x83}}


def read_partitions_csv(path):
    """[(name, type, subtype, offset, size)] of a partition table CSV (every offset written out, as ours are)."""
    out = []
    for line in Path(path).read_text().splitlines():
        line = line.split('#', 1)[0].strip()
        if not line:
            continue
        f = [x.strip() for x in line.split(',')]
        t = _PT_TYPES.get(f[1], None)
        t = int(f[1], 0) if t is None else t
        st = _PT_SUBTYPES.get(t, {}).get(f[2])
        st = int(f[2], 0) if st is None else st
        out.append((f[0], t, st, _num(f[3]), _num(f[4])))
    return out


def read_partition_table(data):
    """[(name, type, subtype, offset, size)] of the binary partition table at the start of data."""
    out = []
    for i in range(0, min(len(data), 0xC00), 32):
        e = data[i:i + 32]
        if e[:2] != b'\xaa\x50':
            break
        off, size = int.from_bytes(e[4:8], 'little'), int.from_bytes(e[8:12], 'little')
        out.append((e[12:28].split(b'\x00', 1)[0].decode('ascii', 'replace'), e[2], e[3], off, size))
    return out


def sketch_partitions(sketch=SKETCH):
    """The sketch's own partition table, or None when it has no partitions.csv."""
    p = Path(sketch) / 'partitions.csv'
    return read_partitions_csv(p) if p.is_file() else None


def _file_entry(path):
    data = Path(path).read_bytes()
    return {'file': Path(path).name, 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}


def write_manifest(dist, sketch, version, built_with, builds, radios=()):
    """firmware.json: builds = [(chip, board, bin path, factory path or '', fqbn, Arduino IDE words)]; (1.3.0) radios:
    the paths of the ZIGMon radio .gbl files in dist (radio_builds)."""
    dist = Path(dist)
    out = {'product': PRODUCT, 'name': NAME, 'version': version, 'proto': gw_protocol(sketch), 'builds': []}
    others, large = [], []
    for chip, board, path, factory, fqbn, ide in builds:
        data = Path(path).read_bytes()
        v, mchip, proto, build, mboard = inspect_bin_board(data)
        if v != version or mchip != chip or mboard != board:
            raise ValueError('%s carries the marker %s/%s/%s, not %s/%s/%s' % (path, v, mchip, mboard, version, chip, board))
        if chip == PICO_CHIP:   # (Pico) the update image and its UF2 (the "factory" of the spec), one program
            bad = pico_problems(data, Path(factory).read_bytes() if factory else None)
            why = ('%s: %s' % (path, '; '.join(bad))) if bad else None if factory else '%s: no UF2' % path
        else:
            why = app_size_problem(len(data), str(path)) if chip != 'linux' else (
                '%s is %d bytes: the Raspberry Pi program is at most 32 MB' % (path, len(data)) if len(data) > 32 * 1048576 else None)
        if why:
            raise ValueError(why)
        e = _file_entry(path)
        e.update(chip=chip, board=board, build=build, fqbn=fqbn, ide=ide)
        if chip == PICO_CHIP:
            # (Pico) its first install: the UF2 copied to the RP2350's BOOTSEL drive (no esptool, no offset)
            e['uf2'] = _file_entry(factory)
            large.append(e)                      # older ZIGMon knows no "rp2350": a list it skips
            continue
        if factory:
            why = check_factory(Path(factory).read_bytes(), data, sketch_partitions(sketch))
            if why:
                raise ValueError('%s: %s' % (factory, why))
            e['factory'] = dict(_file_entry(factory), offset=0)
        if e['size'] > OLD_MOST or chip == 'linux':
            large.append(e)                      # (1.14.0) older ZIGMon refuses a build over 4 MB: a list it skips;
                                                 # (Pi) the Raspberry Pi program too (older ZIGMon knows no "linux")
        else:
            (out['builds'] if board == GENERIC else others).append(e)
    if any(sum(1 for b in out['builds'] if b['chip'] == c) > 1 for c in CHIPS):
        raise ValueError('two generic builds for one chip')
    if others:
        out['board_builds'] = others
    if large:
        out['large_builds'] = large
    if radios:
        out['radio_builds'] = [radio_entry(r, Path(sketch).resolve().parent.parent / 'efr32') for r in radios]
    tp = third_party_images(Path(sketch).resolve().parent.parent / 'efr32')   # (radio modes)
    if tp:
        out['radio_third_party'] = tp
    ti = [ti_entry(e) for e in ti_pins(Path(sketch).resolve().parent)]   # (1.8.0) the SLZB-06U's Z-Stack images
    if ti:
        out['radio_ti'] = ti
    # (1.11.0) the source package grew past the 8 MiB that ZIGMon up to 5.86 accepts under 'source' - and a
    # 'source' it rejects makes that ZIGMon refuse the whole manifest (no firmware update from GitHub at all).
    # So it is always under 'source_zip' (ZIGMon 5.87+, up to 32 MiB), and under 'source' too only while it
    # still fits the old limit: an older ZIGMon then just offers no source download.
    src = _file_entry(dist / ('%s-%s.zip' % (NAME, version)))
    src['download_as'] = NAME + '.zip'
    if src['size'] <= SRC_OLD_MOST:
        out['source'] = dict(src)
    out['source_zip'] = src
    out['built_with'] = built_with
    out['sources_sha256'] = sources_sha256(sketch)
    out['built_at'] = int(time.time())
    text = json.dumps(out, indent=1, sort_keys=False) + '\n'
    (dist / 'firmware.json').write_text(text)
    return out


def pi_bundle_problems(path, sketch=SKETCH):
    """(Pi, helper 3) The Raspberry Pi program carries the system bundle (esp32/linux/pi/sysbundle.py) of this tree: the
    root helper, its units, the first start reader, the BlueZ policy as they are now, and the helper version the
    firmware expects - an update over the air puts them in place."""
    import importlib.util
    pi = sketch.resolve().parent / 'linux' / 'pi'
    try:
        spec = importlib.util.spec_from_file_location('zgw_sysbundle_check', str(pi / 'sysbundle.py'))
        sb = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(sb)
        helper = sb.helper_module()
        index, files = helper.bundle_find(path.read_bytes())
    except (OSError, ValueError, ImportError) as e:
        return ['%s: no system bundle in it (%s) - build it again with esp32/linux/build.sh' % (path.name, e)]
    want = {n: open(p, 'rb').read() for n, p in sb.sources().items()}
    if index.get('helper_version') != helper.HELPER_VERSION or files != want:
        return ['%s carries other system files (helper, units) than esp32/linux/pi has now - build it again' % path.name]
    return []


def check(dist=DIST, sketch=SKETCH):
    """[] when esp32/dist describes the current sources exactly, else what is wrong."""
    dist, sketch = Path(dist), Path(sketch)
    bad = []
    try:
        m = json.loads((dist / 'firmware.json').read_text())
    except (OSError, ValueError) as e:
        return ['esp32/dist/firmware.json does not read (%s)' % e]
    want = gw_version(sketch)
    if m.get('product') != PRODUCT or m.get('name') != NAME:
        bad.append('firmware.json is not of the ZIGMon Gateway')
    if m.get('version') != want:
        bad.append('firmware.json is version %s, gw_config.h says GW_FW_VERSION %s' % (m.get('version'), want))
    if m.get('sources_sha256') != sources_sha256(sketch):
        bad.append('firmware.json was built from other sources than esp32/ZigmonGateway/ has now')
    entries = list(m.get('builds') or [])
    others = list(m.get('board_builds') or []) + list(m.get('large_builds') or [])
    for e in list(m.get('builds') or []) + list(m.get('board_builds') or []):
        if e.get('chip') in ('linux', PICO_CHIP):
            bad.append('firmware.json: %s (the Raspberry Pi build) is not in large_builds' % e.get('file'))
        if isinstance(e.get('size'), int) and e['size'] > OLD_MOST:
            bad.append('firmware.json: %s is over 4 MB but not in large_builds (a ZIGMon before 5.92 would refuse '
                       'the whole manifest)' % e.get('file'))
    for e in m.get('large_builds') or []:
        if not (isinstance(e.get('size'), int) and e['size'] > OLD_MOST) and e.get('chip') not in ('linux', PICO_CHIP):
            bad.append('firmware.json: %s is in large_builds but not over 4 MB' % e.get('file'))
    if not entries:
        bad.append('firmware.json lists no build')
    seen = set()
    for e in entries + others:
        board = e.get('board')
        if not isinstance(board, str) or not BOARD_RE.match(board):
            bad.append('firmware.json: the build %s names no board' % e.get('file'))
            continue
        if (e in entries) != (board == GENERIC):
            bad.append('firmware.json: %s for the board %s is in the wrong list (builds: generic only)' % (e.get('file'), board))
        if (e.get('chip'), board) in seen:
            bad.append('firmware.json lists two builds for %s, board %s' % (e.get('chip'), board))
        seen.add((e.get('chip'), board))
    # (1.3.0) the radio images: current, the ones in efr32/dist, and the one the ESP images embed
    efr = sketch.resolve().parent.parent / 'efr32'
    radios = list(m.get('radio_builds') or [])
    if (efr / 'src' / 'zr_app.h').is_file():
        if len(radios) != 1 or radios[0].get('target') != RADIO_TARGET or radios[0].get('board') != RADIO_BOARD:
            bad.append('firmware.json lists no radio build for %s / %s (run tools/build-firmware.sh)' % (RADIO_TARGET, RADIO_BOARD))
        for r in radios:
            name = str(r.get('file') or '')
            if not re.match(r'^zigmon-radio-[0-9.]+\.gbl$', name):
                bad.append('firmware.json names a radio file %r' % name)
                continue
            try:
                data = (dist / name).read_bytes()
            except OSError:
                bad.append('esp32/dist/%s is missing' % name)
                continue
            if len(data) != r.get('size') or hashlib.sha256(data).hexdigest() != r.get('sha256'):
                bad.append('esp32/dist/%s is not the file firmware.json describes (size or SHA-256)' % name)
                continue
            try:
                info = radio_inspect(data)
            except ValueError as x:
                bad.append('esp32/dist/%s: %s' % (name, x))
                continue
            if info['version'] != r.get('version') or info['version'] != efr32_version(efr):
                bad.append('esp32/dist/%s is ZIGMon radio %s, firmware.json says %s, efr32/src/zr_app.h %s'
                           % (name, info['version'], r.get('version'), efr32_version(efr)))
            if r.get('sources_sha256') != efr32_sources_sha256(efr):
                bad.append('the radio build %s was made from other sources than efr32/ has now (run tools/build-efr32.sh and '
                           'tools/build-firmware.sh)' % name)
            try:
                if (efr / 'dist' / name).read_bytes() != data:
                    bad.append('esp32/dist/%s is not efr32/dist/%s' % (name, name))
            except OSError:
                bad.append('efr32/dist/%s is missing' % name)
            emb = embedded_radio(sketch)
            if not emb or emb != (info['version'], info['sha256']):
                bad.append('esp32/ZigmonGateway/efr32_fw.h does not embed %s (run tools/build-efr32.sh)' % name)
    # (radio modes) the third-party images: shipped in dist, exactly as efr32/third_party_images.json pins them (size,
    # SHA-256, the GBL checks, the kind), and firmware.json carries exactly those pins
    try:
        pins = third_party_pins(efr)
    except ValueError as x:
        pins = None
        bad.append(str(x))
    if pins is not None and list(m.get('radio_third_party') or []) != [dict(e, third_party=True) for e in pins]:
        bad.append('firmware.json\'s radio_third_party is not efr32/third_party_images.json\'s images and variants '
                   '(run tools/build-firmware.sh)')
    bad += third_party_dist_problems(dist, efr)
    bad += ti_problems(dist, sketch, m)
    bad += third_party_notice_problems(dist)
    stale = sorted(x.name for x in dist.glob('zigmon-radio-*.gbl') if x.name not in {str(r.get('file')) for r in radios})
    if stale:
        bad.append('esp32/dist holds radio images firmware.json does not list: %s' % ', '.join(stale))
    # (1.7.0) the source package's folders are the builds: each build has its folder with the same Tools menu
    var = {(c, b): ide for _f, c, b, _d, ide in VARIANTS}
    for e in entries + others:
        key = (e.get('chip'), e.get('board') or GENERIC)
        if e.get('chip') == 'linux':
            # (1.15.0) the Raspberry Pi's package is not an Arduino sketch and goes on an SD card, not over USB
            # (helper 3) but it carries the system bundle of this tree: the root helper takes its files from it
            bad += pi_bundle_problems(dist / str(e.get('file')), sketch)
            continue
        if key not in var:
            bad.append('the build for %s/%s has no folder in the source package (VARIANTS)' % key)
        elif e.get('ide') and e.get('ide') != var[key]:
            bad.append('the build for %s/%s names other Arduino IDE settings than its folder in the source package' % key)
        if e.get('chip') == PICO_CHIP:   # (Pico) the UF2, the same program as the update image
            u = e.get('uf2') if isinstance(e.get('uf2'), dict) else {}
            try:
                ud, od = (dist / str(u.get('file'))).read_bytes(), (dist / str(e.get('file'))).read_bytes()
            except OSError:
                bad.append('the build for %s/%s has no UF2 in esp32/dist' % key)
                continue
            if len(od) != e.get('size') or hashlib.sha256(od).hexdigest() != e.get('sha256'):
                bad.append('esp32/dist/%s is not the file firmware.json describes (size or SHA-256)' % e.get('file'))
                continue
            if len(ud) != u.get('size') or hashlib.sha256(ud).hexdigest() != u.get('sha256'):
                bad.append('esp32/dist/%s is not the UF2 firmware.json describes (size or SHA-256)' % u.get('file'))
            bad += ['esp32/dist/%s: %s' % (e.get('file'), w) for w in pico_problems(od, ud)]
            continue
        # (1.7.2) every build has its factory image: ZIGMon's Flash over USB writes it from the browser
        if not isinstance(e.get('factory'), dict):
            bad.append('the build for %s/%s has no factory image (Flash over USB needs one)' % key)
    src = m.get('source_zip') or m.get('source') or {}
    if m.get('source') and m.get('source') != {k: v for k, v in src.items()}:
        bad.append("firmware.json: 'source' and 'source_zip' describe different packages")
    if m.get('source') and int(m['source'].get('size') or 0) > SRC_OLD_MOST:
        bad.append("firmware.json: 'source' is over 8 MiB - ZIGMon up to 5.86 would refuse the whole manifest")
    factories = [dict(e['factory'], _app=e) for e in entries + others if isinstance(e.get('factory'), dict)]
    for e in entries + others + [src] + factories:
        name = str(e.get('file') or '')
        if not re.match(r'^[A-Za-z0-9._-]+$', name):
            bad.append('firmware.json names a file %r' % name)
            continue
        try:
            data = (dist / name).read_bytes()
        except OSError:
            bad.append('esp32/dist/%s is missing' % name)
            continue
        if len(data) != e.get('size') or hashlib.sha256(data).hexdigest() != e.get('sha256'):
            bad.append('esp32/dist/%s is not the file firmware.json describes (size or SHA-256)' % name)
            continue
        if e is src:
            zp = zip_problems(dist / name, sketch)
            if zp:
                bad.append('esp32/dist/%s does not hold exactly a folder per board with the files of esp32/ZigmonGateway/ (%s)'
                           % (name, '; '.join(zp)))
        elif '_app' in e:
            try:
                app = (dist / str(e['_app'].get('file'))).read_bytes()
            except OSError:
                continue
            why = check_factory(data, app, sketch_partitions(sketch))
            if why or e.get('offset') != 0:
                bad.append('esp32/dist/%s is not the factory image of %s: %s' % (name, e['_app'].get('file'), why or 'offset'))
        else:
            try:
                v, chip, _p, _b, board = inspect_bin_board(data)
            except ValueError as x:
                bad.append('esp32/dist/%s: %s' % (name, x))
                continue
            if v != m.get('version') or chip != e.get('chip') or chip not in CHIPS:
                bad.append('esp32/dist/%s carries %s for %s' % (name, v, chip))
            elif app_size_problem(len(data), 'x'):
                bad.append(app_size_problem(len(data), 'esp32/dist/' + name))
            elif board != e.get('board'):
                bad.append('esp32/dist/%s is for the board %s, firmware.json says %s' % (name, board, e.get('board')))
    return bad


def main(argv):
    if len(argv) >= 1 and argv[0] == 'sources-sha256':
        print(sources_sha256(argv[1] if len(argv) > 1 else SKETCH))
    elif len(argv) == 3 and argv[0] == 'src-zip':
        make_src_zip(argv[1], argv[2])
    elif len(argv) >= 6 and argv[0] == 'manifest':
        dist, sketch, version, bw = argv[1], argv[2], argv[3], json.loads(Path(argv[4]).read_text())
        builds, radios = [], []
        for b in argv[5:]:
            if b.startswith('radio|'):          # (1.3.0) "radio|<path of the .gbl in dist>"
                radios.append(b.split('|', 1)[1])
                continue
            chip, board, path, factory, fqbn, ide = b.split('|', 5)
            builds.append((chip, board, path, factory, fqbn, json.loads(ide)))
        write_manifest(dist, sketch, version, bw, builds, radios)
    elif len(argv) == 3 and argv[0] == 'pico-ota':   # (Pico) the update image of a Pico program
        make_pico_ota(argv[1], argv[2])
    elif len(argv) == 3 and argv[0] == 'pico-check':  # (Pico) an update image and its UF2 are one program
        bad = pico_problems(Path(argv[1]).read_bytes(), Path(argv[2]).read_bytes())
        for b in bad:
            print(b)
        return 1 if bad else 0
    elif len(argv) == 2 and argv[0] == 'radio-inspect':
        print(json.dumps(radio_inspect(Path(argv[1]).read_bytes())))
    elif len(argv) == 4 and argv[0] == 'factory':
        make_factory(argv[1], argv[2], argv[3])
    elif len(argv) >= 2 and argv[0] == 'app-size':
        files = argv[1:]
        bad = [w for w in (app_size_problem(Path(f).stat().st_size, f) for f in files) if w]
        for b in bad:
            print(b)
        for w in (app_size_warning(Path(f).stat().st_size, f) for f in files):
            if w:
                print(w)
        return 1 if bad else 0
    elif argv and argv[0] == 'check':
        bad = check(*(argv[1:3]))
        for b in bad:
            print(b)
        return 1 if bad else 0
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
