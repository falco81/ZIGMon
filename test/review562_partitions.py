#!/usr/bin/env python3
"""(5.62) The gateway sketch carries its own partition table, esp32/ZigmonGateway/partitions.csv: two 6 MB
app slots instead of the 3 MB of "16M Flash (3MB APP/9.9MB FATFS)". Arduino core 3.x takes a partitions.csv
in the sketch folder over the Partition Scheme menu, so the source package for Arduino IDE builds and
uploads with it as it is.

  * the table: NVS, otadata and coredump where the old layout has them (moving keeps the settings),
    app0/app1 6 MB each at 64 KB boundaries, nothing overlapping, all of it inside 16 MB;
  * the source package ("Download source for Arduino IDE": tools/esp32_fw_dist.py src-zip, served as it
    is by ZIGMon and linked from the gateway's page) holds ZigmonGateway/partitions.csv, byte for byte;
  * an app image over 6 MB (OTA_MAX, the smallest app slot of the layouts in use: the sketch's 2 x 6 MB,
    SMLIGHT's 6.3 MB) is refused - by the manifest, by `check` and by `app-size` (which
    tools/build-firmware.sh runs after each compile); one over 3 MB only gets a warning from `app-size`
    (exit 0): a gateway still on the old 3 MB layout refuses it by itself and is moved once over USB;
  * a factory image must carry exactly the sketch's table at 0x8000;
  * tools/build-firmware.sh checks the build took partitions.csv, says so in the Arduino IDE words, and
    builds with PartitionScheme=custom (no size limit of its own: app-size is the limit);
  * README.md and NAVOD.md tell how to move a gateway to the new layout once over USB, NVS kept."""
import hashlib
import json
import re
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import esp32_fw_dist as d  # noqa: E402

bad = []


def check(ok, what):
    if not ok:
        bad.append(what)


MB = 1024 * 1024
csv = d.SKETCH / 'partitions.csv'
check(csv.is_file(), 'esp32/ZigmonGateway/partitions.csv is missing')
table = d.sketch_partitions() if csv.is_file() else []
byname = {p[0]: p for p in table}
want = [('nvs', 0x01, 0x02, 0x9000, 0x5000), ('otadata', 0x01, 0x00, 0xe000, 0x2000),
        ('app0', 0x00, 0x10, 0x10000, 0x600000), ('app1', 0x00, 0x11, 0x610000, 0x600000),
        ('ffat', 0x01, 0x81, 0xC10000, 0x3E0000), ('coredump', 0x01, 0x03, 0xFF0000, 0x10000)]
check(table == want, 'partitions.csv is not the 2 x 6 MB layout: %r' % table)
# the old layout (the core's app3M_fat9M_16MB.csv): what must stay where it was
old = {'nvs': (0x9000, 0x5000), 'otadata': (0xe000, 0x2000), 'coredump': (0xFF0000, 0x10000)}
for n, (off, size) in old.items():
    check(n in byname and byname[n][3:] == (off, size), '%s moved: %r (the old layout has it at 0x%x, 0x%x)' % (n, byname.get(n), off, size))
spans = sorted((p[3], p[3] + p[4], p[0]) for p in table)
for (a0, a1, an), (b0, b1, bn) in zip(spans, spans[1:]):
    check(a1 <= b0, '%s and %s overlap' % (an, bn))
check(bool(spans) and spans[0][0] >= 0x9000 and spans[-1][1] <= 16 * MB, 'the table does not fit 16 MB after 0x9000: %r' % spans)
for p in table:
    if p[1] == 0x00:
        check(p[3] % 0x10000 == 0 and p[4] >= d.OTA_MAX, '%s: an app slot at a 64 KB boundary, at least OTA_MAX' % p[0])
check(byname.get('app0', (0, 0, 0, 0))[3] == d.APP_AT, 'app0 is not at 0x10000, where the factory image puts the app')
head = csv.read_text().splitlines()[0] if csv.is_file() else ''
check(head.startswith('# Name') and 'Offset' in head and 'Flags' in head, 'partitions.csv: the header line: %r' % head)

# ---- the source package ----------------------------------------------------------------------------
work = Path(tempfile.mkdtemp(prefix='zigmon-parts-'))
check('partitions.csv' in d.sketch_files(), 'sketch_files() leaves partitions.csv out')
# (5.80) a folder per board, each with the sketch folder ZigmonGateway/
FOLDERS = [v[0] for v in d.VARIANTS]
check(all(f + '/ZigmonGateway/partitions.csv' in d.expected_zip_names() for f in FOLDERS), 'expected_zip_names() leaves partitions.csv out')
d.make_src_zip(d.SKETCH, work / 'src.zip')
with zipfile.ZipFile(work / 'src.zip') as z:
    names = z.namelist()
    check(sorted(names) == d.expected_zip_names(), 'the source zip is not exactly the sketch folder')
    for f, board in ((v[0], v[2]) for v in d.VARIANTS):
        # (1.12.0) the WROOM-32's folder holds its own table (the updater and one app slot) as partitions.csv
        want_csv = (d.SKETCH / d.LAYOUTS[board]['table']).read_bytes() if board in d.LAYOUTS else csv.read_bytes()
        check(f + '/ZigmonGateway/partitions.csv' in names and z.read(f + '/ZigmonGateway/partitions.csv') == want_csv,
              'the source zip does not hold %s/ZigmonGateway/partitions.csv as the sketch has it' % f)
        # next to the .ino, where Arduino IDE (core 3.x, {build.source.path}) looks for it
        check(f + '/ZigmonGateway/ZigmonGateway.ino' in names, 'the source zip has no %s/ZigmonGateway/ZigmonGateway.ino' % f)

# ---- the 6 MB limit, the 3 MB warning ---------------------------------------------------------------
check(d.OTA_MAX == 6 * MB, 'OTA_MAX is not 6 MB: %r' % d.OTA_MAX)
check(d.OLD_SLOT == 3 * MB, 'OLD_SLOT is not 3 MB: %r' % d.OLD_SLOT)
# the smallest app slot of the layouts in use: the sketch's, and SMLIGHT's 6.3 MB on the SLZB-06Mg26U
check(d.OTA_MAX == min(p[4] for p in table if p[1] == 0x00) if table else False, 'OTA_MAX is not the sketch\'s app slot')
check(d.app_size_problem(d.OTA_MAX) is None, 'an image of exactly 6 MB is refused')
check(d.app_size_problem(3 * MB + 1) is None, 'an image just over 3 MB is refused')
why = d.app_size_problem(d.OTA_MAX + 1) or ''
check('6 MB' in why and '2 x 6 MB' in why and 'old 3 MB layout' in why and 'by itself' in why and 'USB' in why,
      'over 6 MB: %r' % why)
check(d.app_size_warning(3 * MB) is None and d.app_size_warning(2 * MB) is None, 'a warning for an image <= 3 MB')
check(d.app_size_warning(d.OTA_MAX + 1) is None, 'a warning (beside the failure) for an image over 6 MB')
w = d.app_size_warning(3 * MB + 1) or ''
check(w.startswith('warning') and 'old 3 MB layout' in w and "can't take this over the air" in w
      and 'move them to the 6 MB layout first' in w, 'the warning over 3 MB: %r' % w)


def image(size, version='1.2.0', chip='esp32s3', board=None):
    mark = b'ZGWFW1|%s|%s|1|1700000000|' % (version.encode(), chip.encode()) + (board.encode() + b'|' if board else b'')
    raw = bytearray(size)
    raw[0] = 0xE9
    raw[64:64 + len(mark)] = mark
    return bytes(raw)


# ---- the factory image carries the sketch's table ---------------------------------------------------
def pt_bin(rows):
    out = b''
    for name, t, st, off, size in rows:
        out += b'\xaa\x50' + bytes([t, st]) + off.to_bytes(4, 'little') + size.to_bytes(4, 'little') \
            + name.encode().ljust(16, b'\x00') + b'\x00' * 4
    return out + b'\xff' * 32


def factory(rows, app):
    head = bytearray(b'\xff' * d.APP_AT)
    head[0] = 0xE9
    t = pt_bin(rows)
    head[d.PT_AT:d.PT_AT + len(t)] = t
    return bytes(head) + app


ver = d.gw_version()
dist = work / 'dist'
dist.mkdir()
d.make_src_zip(d.SKETCH, dist / ('ZigmonGateway-%s.zip' % ver))
big = dist / ('ZigmonGateway-%s-esp32s3.bin' % ver)
big.write_bytes(image(d.OTA_MAX + 4096, ver))
try:
    d.write_manifest(dist, d.SKETCH, ver, {}, [('esp32s3', 'generic', str(big), '', 'fqbn', {})])
    check(False, 'write_manifest took an image over 6 MB')
except ValueError as e:
    check('6 MB' in str(e), 'write_manifest: %s' % e)
app_size = lambda f: subprocess.run([sys.executable, '-I', str(ROOT / 'tools' / 'esp32_fw_dist.py'), 'app-size', str(f)],
                                    capture_output=True, text=True)
r = app_size(big)
check(r.returncode == 1 and '2 x 6 MB' in r.stdout, 'app-size of a 6 MB + 4 KB image: %s %s' % (r.returncode, r.stdout))
ok = dist / 'ok.bin'
ok.write_bytes(image(d.OTA_MAX, ver))
r = app_size(ok)
check(r.returncode == 0 and 'move them to the 6 MB layout first' in r.stdout, 'app-size of a 6 MB image: %s %s' % (r.returncode, r.stdout))
ok.write_bytes(image(3 * MB, ver))
r = app_size(ok)
check(r.returncode == 0 and r.stdout == '', 'app-size of a 3 MB image: %s %r' % (r.returncode, r.stdout))
ok.unlink()
# an image over 3 MB (the SLZB-06Mg26U's is about that) goes into the manifest and passes check
big.write_bytes(image(4 * MB, ver))
fac = dist / ('ZigmonGateway-%s-esp32s3-factory.bin' % ver)            # (5.81) every build has its factory image
fac.write_bytes(factory(want, big.read_bytes()))
d.write_manifest(dist, d.SKETCH, ver, {}, [('esp32s3', 'generic', str(big), str(fac), 'fqbn', {})])
noradio = lambda probs: [x for x in probs if 'radio' not in x and 'pinned' not in x]
check(noradio(d.check(dist)) == [], 'a dist with a 4 MB image: %r' % d.check(dist))
# a manifest that was right, and then an image over 6 MB in its place (size and SHA-256 updated): check says why
big.write_bytes(image(2 * MB, ver))
fac.write_bytes(factory(want, big.read_bytes()))
d.write_manifest(dist, d.SKETCH, ver, {}, [('esp32s3', 'generic', str(big), '', 'fqbn', {})])
check(any('has no factory image' in x for x in d.check(dist)), 'a build without its factory image passes: %r' % d.check(dist))
d.write_manifest(dist, d.SKETCH, ver, {}, [('esp32s3', 'generic', str(big), str(fac), 'fqbn', {})])
# (this fake dist carries no radio images: what check says of those is another test's, review563_efr32_modes)
check(noradio(d.check(dist)) == [], 'a good dist: %r' % d.check(dist))
big.write_bytes(image(d.OTA_MAX + 1, ver))
m = json.loads((dist / 'firmware.json').read_text())
m['builds'][0].update(size=big.stat().st_size, sha256=hashlib.sha256(big.read_bytes()).hexdigest())
(dist / 'firmware.json').write_text(json.dumps(m))
got = d.check(dist)
check(any('6 MB' in x and big.name in x for x in got), 'check of an image over 6 MB: %r' % got)


app = image(4096, ver, board='slzb-06mg26u')
old_rows = [('nvs', 1, 2, 0x9000, 0x5000), ('otadata', 1, 0, 0xe000, 0x2000), ('app0', 0, 0x10, 0x10000, 0x300000),
            ('app1', 0, 0x11, 0x310000, 0x300000), ('ffat', 1, 0x81, 0x610000, 0x9E0000), ('coredump', 1, 3, 0xFF0000, 0x10000)]
check(d.read_partition_table(pt_bin(want)) == want, 'read_partition_table does not read a table back')
check(d.check_factory(factory(want, app), app, table) is None, 'a factory image with the sketch\'s table is refused')
why = d.check_factory(factory(old_rows, app), app, table) or ''
check('partitions.csv' in why, 'a factory image with the old 3 MB table is taken: %r' % why)
check(d.check_factory(factory(old_rows, app), app) is None, 'check_factory without a table to compare refuses')

# ---- tools/build-firmware.sh ------------------------------------------------------------------------
sh = (ROOT / 'tools' / 'build-firmware.sh').read_text()
# BUILDS as bash reads it (a ' in the IDE words is written '\'' in the single-quoted string)
r = subprocess.run(['bash', '-c', 'eval "$(sed -n "/^BUILDS=(/,/^)/p" "$1")"; printf "%s\\n" "${BUILDS[@]}"', '-',
                    str(ROOT / 'tools' / 'build-firmware.sh')], capture_output=True, text=True)
rows = [x.split('|', 3) for x in r.stdout.splitlines() if x]
# (5.80) the ESP32-C5's two, (5.83) the SLZB-06U, (5.90) the ESP32-WROOM-32
check(r.returncode == 0 and len(rows) == 6 and all(len(x) == 4 for x in rows),
      'build-firmware.sh: the six builds: %s %r' % (r.returncode, [x[:2] for x in rows]))
check(['esp32', 'esp32-wroom32'] in [x[:2] for x in rows], 'build-firmware.sh: no ESP32-WROOM-32 build')
for chip, prof, fqbn, ide in (x for x in rows if len(x) == 4):
    words = json.loads(ide)
    if prof == 'esp32-wroom32':
        # its own table, put in place of partitions.csv for that build, on a 4 MB flash
        check(words.get('partition_scheme', '').startswith('Custom (this folder') and 'updater' in words.get('partition_scheme', ''),
              '%s: the Arduino IDE words do not say Custom, its own partitions.csv: %r' % (prof, words.get('partition_scheme')))
        check('PartitionScheme=custom' in fqbn and 'FlashSize=4M' in fqbn and 'PSRAM=disabled' in fqbn, '%s: %s' % (prof, fqbn))
        continue
    check(words.get('partition_scheme') == "Custom (the sketch's partitions.csv: 2 x 6 MB app slots)",
          '%s: the Arduino IDE words do not say Custom, the sketch\'s partitions.csv: %r' % (prof, words.get('partition_scheme')))
    # boards.txt (core 3.3.13): PartitionScheme.custom has build.partitions empty, upload.maximum_size 16 MB
    check('PartitionScheme=custom' in fqbn and 'app3M' not in fqbn and 'FlashSize=16M' in fqbn, '%s: %s' % (prof, fqbn))
check('app3M_fat9M_16MB' not in sh.split('BUILDS=(')[1].split('\n)')[0], 'build-firmware.sh: a build keeps app3M_fat9M_16MB')
check('esp32_fw_dist.py" app-size' in sh, 'build-firmware.sh does not check the app image against 6 MB')
check('want_pt="$SKETCH/partitions.csv"' in sh and 'cmp -s "$want_pt" "$WORK/build-$tag/partitions.csv"' in sh,
      'build-firmware.sh does not check the build took the sketch\'s partitions.csv')

# ---- the docs ---------------------------------------------------------------------------------------
for doc in ('README.md', 'NAVOD.md'):
    t = (ROOT / 'esp32' / doc).read_text(encoding='utf-8')
    check('partitions.csv' in t and '2 × 6 MB' in t, '%s: the sketch\'s partitions.csv (2 × 6 MB) is not described' % doc)
    check(re.search(r'write[-_]flash 0x8000 \S+ 0xe000 \S*boot_app0\.bin 0x10000 \S+', t) is not None,
          '%s: no esptool write_flash 0x8000 ... 0xe000 boot_app0.bin 0x10000 ... to move a gateway' % doc)
    # the move keeps NVS: its commands erase nothing, and the text says never to erase
    blocks = [b for b in re.findall(r'```\n(.*?)```', t, re.S) if 'write_flash 0x8000' in b]
    check(len(blocks) == 1 and 'erase' not in blocks[0], '%s: the move\'s esptool lines: %r' % (doc, blocks))
    check(re.search(r'(Never|Nikdy)[^.]{0,40}`erase_flash`', t) is not None, '%s: does not say never to erase_flash' % doc)
    check('read_flash 0 0x1000000' in t and 'NVS' in t, '%s: no backup first / NVS kept' % doc)
    # the Partition Scheme is Custom now, not the old 3 MB scheme for its size limit
    check('**Custom**' in t, '%s: does not say to choose Partition Scheme **Custom**' % doc)
    check(re.search(r'Partition Scheme\*? \*\*16M Flash \(3MB APP', t) is None and 'app3M_fat9M_16MB' not in t
          and '| Partition Scheme | not used' not in t and '| Partition Scheme | nepoužívá se' not in t,
          '%s: still tells to keep 16M Flash (3MB APP/9.9MB FATFS) for its size limit' % doc)
    check(re.search(r'(keeps updating over the\s+air|po síti se na něm dál aktualizuje)', t) is None,
          '%s: still says a gateway on the old layout keeps updating over the air' % doc)
    check(re.search(r'(over|nad)\s+3\s+MB', t) is not None, '%s: does not say images may be over 3 MB' % doc)

print('the sketch carries partitions.csv (2 x 6 MB app slots), the source package has it, images stay <= 6 MB (warned over 3 MB)')
if bad:
    for b_ in bad:
        print('  FAILED: ' + b_)
    sys.exit(1)
print('all good')
