#!/usr/bin/env python3
"""The ESP32 gateway firmware's release files in esp32/dist/ - shared by tools/build-firmware.sh
(which writes them), tools/make-release.sh (which refuses a stale or damaged build) and the tests.

    python3 tools/esp32_fw_dist.py sources-sha256 [SKETCH-DIR]
    python3 tools/esp32_fw_dist.py src-zip SKETCH-DIR OUT.zip
    python3 tools/esp32_fw_dist.py manifest DIST-DIR SKETCH-DIR VERSION BUILT-WITH.json BUILD...
          (BUILD = "chip|board|file.bin|factory.bin or empty|fqbn|{Arduino IDE settings as JSON}")
    python3 tools/esp32_fw_dist.py factory MERGED.bin APP.bin OUT.bin
    python3 tools/esp32_fw_dist.py check [DIST-DIR [SKETCH-DIR]]

esp32/dist/ holds only the latest build:

  ZigmonGateway-<ver>-<chip>.bin   the OTA app image (Arduino IDE's "Export Compiled Binary")
  ZigmonGateway-<ver>-<chip>-<board>.bin          the same for a board profile (the SLZB-06Mg26U)
  ZigmonGateway-<ver>-<chip>-<board>-factory.bin  ... its first flash over USB at 0x0: the bootloader,
                                   the partition table, boot_app0 and the app (esp32/README.md 16)
  ZigmonGateway-<ver>.zip          the source package for Arduino IDE: one folder ZigmonGateway/
                                   with exactly the files of esp32/ZigmonGateway/, nothing added
  firmware.json                    what they are (signed by make-release.sh into firmware.json.sig)

Every build names its board ("board": "generic" or a profile's id, esp32/ZigmonGateway/core_board.h;
the Arduino IDE settings are in "ide"). "builds" holds the generic builds, one per chip, as every
reader has always taken them; the other boards' builds are in "board_builds", which older readers (a
ZIGMon before 5.61, a gateway before the board profiles) skip, so they never pick them.

sources_sha256 is the SHA-256 of the lines "<sha256 of the file>  <path>\\n" of every file of
esp32/ZigmonGateway/ (paths relative to it, sorted bytewise, '/' separated): it says which
sources a build was made from, so a build older than the sources is caught.
"""
import hashlib
import json
import os
import re
import sys
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKETCH = ROOT / 'esp32' / 'ZigmonGateway'
DIST = ROOT / 'esp32' / 'dist'
PRODUCT = 'ZIGMon Gateway'
NAME = 'ZigmonGateway'
CHIPS = ('esp32', 'esp32s3', 'esp32c3')
MARKER_RE = re.compile(rb'ZGWFW1\|([^|\x00]{1,24})\|([^|\x00]{1,16})\|([^|\x00]{1,8})\|([^|\x00]{1,16})\|'
                       rb'(?:([a-z][a-z0-9-]{2,15})\|)?')
GENERIC = 'generic'
BOARD_RE = re.compile(r'^[a-z][a-z0-9-]{2,15}$')
APP_AT = 0x10000                 # the app's offset in the factory image (the core's partition table)
VERSION_RE = re.compile(r'^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}$')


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


def make_src_zip(sketch, out):
    """ZigmonGateway.zip as it has always been sent: the folder ZigmonGateway/ (and its web/)
    as directory entries, then every file of the sketch under it - nothing else."""
    sketch = Path(sketch)
    files = sketch_files(sketch)
    dirs = sorted({'/'.join(f.split('/')[:i]) for f in files for i in range(1, f.count('/') + 1)})
    when = time.localtime()[:6]          # every entry dated the build's time, as a zip made by hand is
    tmp = Path(str(out) + '.part')
    with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for d in [''] + dirs:
            zi = zipfile.ZipInfo(NAME + '/' + (d + '/' if d else ''), when)
            zi.create_system = 3
            zi.external_attr = (0o40755 << 16) | 0x10
            z.writestr(zi, b'')
        for f in files:
            zi = zipfile.ZipInfo(NAME + '/' + f, when)
            zi.create_system = 3
            zi.external_attr = 0o100644 << 16
            zi.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(zi, (sketch / f).read_bytes(), compresslevel=9)
    os.replace(str(tmp), str(out))


def zip_names(path):
    with zipfile.ZipFile(path) as z:
        return z.namelist()


def expected_zip_names(sketch=SKETCH):
    files = sketch_files(sketch)
    dirs = {'/'.join(f.split('/')[:i]) for f in files for i in range(1, f.count('/') + 1)}
    return sorted([NAME + '/'] + [NAME + '/' + d + '/' for d in dirs] + [NAME + '/' + f for f in files])


def inspect_bin(data):
    """(version, chip, protocol, build) of a gateway app image, or ValueError."""
    return inspect_bin_board(data)[:4]


def inspect_bin_board(data):
    """(version, chip, protocol, build, board) of a gateway app image (board "generic" when its marker
    has no sixth field), or ValueError."""
    if len(data) < 64 or data[0] != 0xE9:
        raise ValueError('not an ESP app image (no 0xE9 magic)')
    found = {m.groups() for m in MARKER_RE.finditer(data)}
    if len(found) != 1:
        raise ValueError('%d ZGWFW1 markers in the image (one is wanted)' % len(found))
    v, chip, proto, build, board = [x.decode('ascii', 'replace') if x is not None else None for x in found.pop()]
    return v, chip, int(proto), int(build), board or GENERIC


def make_factory(merged, app, out):
    """The first flash over USB, written at 0x0: the first 64 KB of the core's merged image (bootloader,
    partition table, boot_app0) and then exactly the app - not padded to the flash size."""
    m, a = Path(merged).read_bytes(), Path(app).read_bytes()
    if len(m) < APP_AT + len(a) or m[APP_AT:APP_AT + len(a)] != a:
        raise ValueError('%s does not hold %s at 0x%x' % (merged, app, APP_AT))
    head = m[:APP_AT]
    if head[0] != 0xE9 and head[0x1000:0x1001] != b'\xe9':
        raise ValueError('%s does not start with a bootloader' % merged)
    Path(out).write_bytes(head + a)


def check_factory(data, app):
    """None when data is the factory image of app (the bootloader, the partition table at 0x8000, the
    app at 0x10000), else why."""
    if len(data) != APP_AT + len(app) or data[APP_AT:] != app:
        return 'it does not end with the app image at 0x10000'
    if data[0] != 0xE9:
        return 'it does not start with a bootloader at 0x0'
    if data[0x8000:0x8002] != b'\xaa\x50':
        return 'it has no partition table at 0x8000'
    return None


def _file_entry(path):
    data = Path(path).read_bytes()
    return {'file': Path(path).name, 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}


def write_manifest(dist, sketch, version, built_with, builds):
    """firmware.json: builds = [(chip, board, bin path, factory path or '', fqbn, Arduino IDE words)]."""
    dist = Path(dist)
    out = {'product': PRODUCT, 'name': NAME, 'version': version, 'proto': gw_protocol(sketch), 'builds': []}
    others = []
    for chip, board, path, factory, fqbn, ide in builds:
        data = Path(path).read_bytes()
        v, mchip, proto, build, mboard = inspect_bin_board(data)
        if v != version or mchip != chip or mboard != board:
            raise ValueError('%s carries the marker %s/%s/%s, not %s/%s/%s' % (path, v, mchip, mboard, version, chip, board))
        e = _file_entry(path)
        e.update(chip=chip, board=board, build=build, fqbn=fqbn, ide=ide)
        if factory:
            why = check_factory(Path(factory).read_bytes(), data)
            if why:
                raise ValueError('%s: %s' % (factory, why))
            e['factory'] = dict(_file_entry(factory), offset=0)
        (out['builds'] if board == GENERIC else others).append(e)
    if any(sum(1 for b in out['builds'] if b['chip'] == c) > 1 for c in CHIPS):
        raise ValueError('two generic builds for one chip')
    if others:
        out['board_builds'] = others
    out['source'] = _file_entry(dist / ('%s-%s.zip' % (NAME, version)))
    out['source']['download_as'] = NAME + '.zip'
    out['built_with'] = built_with
    out['sources_sha256'] = sources_sha256(sketch)
    out['built_at'] = int(time.time())
    text = json.dumps(out, indent=1, sort_keys=False) + '\n'
    (dist / 'firmware.json').write_text(text)
    return out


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
    others = list(m.get('board_builds') or [])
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
    src = m.get('source') or {}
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
            if sorted(zip_names(dist / name)) != expected_zip_names(sketch):
                bad.append('esp32/dist/%s does not hold exactly the files of esp32/ZigmonGateway/' % name)
        elif '_app' in e:
            try:
                app = (dist / str(e['_app'].get('file'))).read_bytes()
            except OSError:
                continue
            why = check_factory(data, app)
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
        builds = []
        for b in argv[5:]:
            chip, board, path, factory, fqbn, ide = b.split('|', 5)
            builds.append((chip, board, path, factory, fqbn, json.loads(ide)))
        write_manifest(dist, sketch, version, bw, builds)
    elif len(argv) == 4 and argv[0] == 'factory':
        make_factory(argv[1], argv[2], argv[3])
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
