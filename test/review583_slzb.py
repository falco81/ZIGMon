#!/usr/bin/env python3
"""5.83: SMLIGHT's SLZB boards in ZIGMon - the SLZB-06U (the SLZB-06Mg26U's board with a TI CC2652P) and SMLIGHT's own
firmware (SLZB-OS) put back over USB.

  * SLZB-OS for the flasher (esp_fw_slzb_factory): the newest release SMLIGHT's update service lists (never a
    development build, never anything that is not vX.Y.Z), the full image of the family ('u': the ESP32-S3 boards,
    slzb-os-u-*; 'classic': the ESP32 ones, slzb-os-*) from SMLIGHT's own server, checked as a whole image for that chip
    (a classic ESP32's bootloader at 0x1000) - refused: an image for another chip, no release listed, an unknown family;
    an event says who fetched what;
  * the board's name (SMLIGHT SLZB-06U), and its CC2652P on the gateway's card: what it runs, from the tiradio entity;
  * the release's TI images: esp32/ti_images.json pins Koenkk's coordinator and router (whole-flash binaries), each
    shipped in esp32/dist as pinned (size, SHA-256, a CC26xx program whose CCFG keeps the bootloader and its backdoor
    on, its fingerprint - which mod_tiradio.cpp knows), with the Z-Stack licence note; tools/ti-image.py makes the same
    binary from Koenkk's hex and refuses one that would lock the bootloader out.
Fails before: there was no fw_slzb_factory, no SLZB-06U, no TI image.

    python3 test/review583_slzb.py < /dev/null
"""
import base64
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / 'test'))
sys.path.insert(0, str(HERE / 'tools'))
W = Path(tempfile.mkdtemp(prefix='zigmon-583-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


sys.argv = ['zigmon']
import zigmon                                               # noqa: E402
import esp32_fw_dist                                        # noqa: E402

LOG = []
zigmon.log = lambda msg, level='info', *a, **k: LOG.append('%s %s' % (level, msg))


def full_image(chip):
    """A made-up whole image as SMLIGHT's -full.bin: the bootloader (at 0x1000 on a classic ESP32), the partition table,
    the app at 0x10000 built for chip."""
    ids = {'esp32': 0, 'esp32s3': 9}
    img = bytearray(b'\xff' * 0x10000)
    boot = 0x1000 if chip == 'esp32' else 0
    img[boot:boot + 4] = b'\xe9\x03\x02\x4f'
    for i, (t, st, off, sz, lab) in enumerate([(1, 2, 0x9000, 0x5000, b'nvs'), (1, 0, 0xE000, 0x2000, b'otadata'),
                                                (0, 0x10, 0x10000, 0x640000, b'app0'), (0, 0x11, 0x650000, 0x640000, b'app1')]):
        img[0x8000 + i * 32:0x8000 + i * 32 + 32] = b'\xaa\x50' + bytes([t, st]) + struct.pack('<II', off, sz) + lab.ljust(16, b'\0') + b'\0' * 4
    app = bytearray(b'\xe9\x04\x02\x20' + b'\x00' * 8 + bytes([ids[chip], 0]) + b'\x00' * 10)
    app += b'SLZB-OS made-up app ' * 400
    return bytes(img + app)


print('SLZB-OS: the newest release, from SMLIGHT, checked')
listing = {'fw': [{'ver': 'v3.4.8', 'dev': False, 'link': 'x'}, {'ver': 'v3.4.9.dev2', 'dev': True},
                  {'ver': 'v3.5.0', 'dev': True}, {'ver': 'v3.4.7', 'dev': False}, {'ver': '<b>', 'dev': False}]}
check(zigmon.slzb_os_latest(listing) == 'v3.4.8', 'the newest release: %r' % zigmon.slzb_os_latest(listing))
check(zigmon.slzb_os_latest({'fw': [{'ver': 'v3.5.0', 'dev': True}]}) is None and zigmon.slzb_os_latest([]) is None,
      'a development build, or nothing, taken')
check(zigmon.slzb_os_url('u', 'v3.4.8') == 'https://updates.smlight.tech/firmware/slzb06x/core/slzb-os-u-v3.4.8-full.bin'
      and zigmon.slzb_os_url('classic', 'v3.4.8') == 'https://updates.smlight.tech/firmware/slzb06x/core/slzb-os-v3.4.8-full.bin',
      'the image addresses')
s3, cl = full_image('esp32s3'), full_image('esp32')
check(zigmon.esp_factory_problem(s3, 'esp32s3') is None and zigmon.esp_factory_problem(cl, 'esp32') is None,
      'whole images taken: %r %r' % (zigmon.esp_factory_problem(s3, 'esp32s3'), zigmon.esp_factory_problem(cl, 'esp32')))
check(zigmon.esp_factory_problem(cl, 'esp32s3') is not None and zigmon.esp_factory_problem(s3, 'esp32') is not None,
      'an image for the other chip taken')

zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'state_dir': str(W), 'token_file': str(W / 'token'), 'mqtt_host': '',
                      'log_file': '', 'sensors': [], 'plugs': [], 'debug': 0, 'webproxy': 0})
d = zigmon.Daemon()
d.notify = lambda *a, **k: None
asked = []
serve = {}


def fake_get(url, limit, into=None):
    asked.append(url)
    if url == zigmon.SLZB_OS_API:
        return json.dumps(serve.get('listing', listing)).encode()
    if url in serve:
        return serve[url]
    raise OSError('404')


zigmon.esp_gh_get = fake_get
serve[zigmon.slzb_os_url('u', 'v3.4.8')] = s3
serve[zigmon.slzb_os_url('classic', 'v3.4.8')] = cl
r = d.esp_fw_slzb_factory('u', 'owner')
check(r['ok'] and r['version'] == 'v3.4.8' and r['chip'] == 'esp32s3' and base64.b64decode(r['data']) == s3
      and r['sha256'] == hashlib.sha256(s3).hexdigest() and r['file'] == 'slzb-os-u-v3.4.8-full.bin', 'the U image: %r' % {k: v for k, v in r.items() if k != 'data'})
check(asked[0] == zigmon.SLZB_OS_API and all(u.startswith('https://updates.smlight.tech/') for u in asked), 'asked elsewhere: %r' % asked)
r = d.esp_fw_slzb_factory('classic', 'owner')
check(r['chip'] == 'esp32' and base64.b64decode(r['data']) == cl, 'the classic image')
d.store.flush(5)
with d.store.lock:
    ev = [x[0] for x in d.store.db.execute('SELECT detail FROM events ORDER BY id').fetchall()]
check(any('SLZB-OS v3.4.8 (esp32s3) fetched from updates.smlight.tech by owner' in e for e in ev), 'the event: %r' % ev[-3:])
# (5.94.3) the newest SLZB-OS fetched is kept in ZIGMon: taken from there while SMLIGHT lists that version still, and
# when SMLIGHT does not answer at all
kept = sorted(p.name for p in d.esp_files_dir().glob('slzbos-*.bin'))
check(kept == ['slzbos-classic-v3.4.8.bin', 'slzbos-u-v3.4.8.bin'], 'SLZB-OS kept in ZIGMon: %r' % kept)
n_asked = len(asked)
serve[zigmon.slzb_os_url('u', 'v3.4.8')] = b'changed on the server'
r = d.esp_fw_slzb_factory('u', 'owner')
check(base64.b64decode(r['data']) == s3 and not any('slzb-os-u' in u for u in asked[n_asked:]), 'not taken from ZIGMon: %r' % asked[n_asked:])
real_get = zigmon.esp_gh_get


def offline(url, most, into=None):
    raise OSError('no route to host')


zigmon.esp_gh_get = offline
r = d.esp_fw_slzb_factory('classic', 'owner')
check(r['version'] == 'v3.4.8' and base64.b64decode(r['data']) == cl, 'SMLIGHT offline: not the copy kept here')
zigmon.esp_gh_get = real_get
shutil.rmtree(str(d.esp_files_dir()))           # what follows asks SMLIGHT itself
for fam, img, why in (('u', cl, 'another chip'), ('nope', s3, 'family')):
    serve[zigmon.slzb_os_url('u', 'v3.4.8')] = img
    try:
        d.esp_fw_slzb_factory(fam, 'owner')
        check(False, 'refused: %s' % why)
    except ValueError as e:
        check(True, '')
        print('  refused (%s): %s' % (why, str(e)[:100]))
serve['listing'] = {'fw': [{'ver': 'v3.5.0', 'dev': True}]}
try:
    d.esp_fw_slzb_factory('classic', 'owner')
    check(False, 'no release listed, yet an image fetched')
except ValueError as e:
    check('no SLZB-OS release' in str(e), 'no release: %s' % e)

# the release's firmware.json stays readable by every ZIGMon since 5.61: its source package within their 8 MB (five board
# folders took it to 8.7 MB until the web pages' sources went into it once)
fwj = json.loads((HERE / 'esp32' / 'dist' / 'firmware.json').read_text())
# (5.87.0) the package is now under 'source_zip' (ZIGMon 5.87+ takes up to 32 MiB), and under 'source' only while it fits
check(fwj.get('source') is None or fwj['source']['size'] <= 8 * 1024 * 1024,
      'firmware.json "source": %r, over what ZIGMon 5.61-5.86 take' % fwj.get('source'))
check(fwj['source_zip']['size'] <= zigmon.ESP_GH_SRC_MOST, 'the source package: %d bytes' % fwj['source_zip']['size'])
check(len(zigmon.esp_gh_manifest((HERE / 'esp32' / 'dist' / 'firmware.json').read_bytes())['builds']) in (5, 6, 7, 8),
      'firmware.json not read with its builds (5.91: the ESP32-WROOM-32\'s gone; 5.92: the M5Stack Core2 in large_builds; 5.93: the Pi; 5.94: the Pico 2 W)')

print('the SLZB-06U: its name, its radio on the card')
check(zigmon.esp_board_name('slzb-06u') == 'SMLIGHT SLZB-06U', 'its name')
row = {'described': {'modules': [{'id': 'tiradio', 'enabled': True}]}}
rt = {'online': True, 'states': {'tiradio.status': {'value': 'running', 'attrs': {'mode': 'coordinator', 'firmware': 'Z-Stack 3.x.0 20250321',
                                                                                     'image': 'Z-Stack coordinator 20250321', 'client': True}}}}
ti = d._esp_ti_radio(row, rt)
check(ti == {'state': 'running', 'mode': 'coordinator', 'image': 'Z-Stack coordinator 20250321', 'firmware': 'Z-Stack 3.x.0 20250321',
             'client': True, 'online': True}, 'the radio on the card: %r' % ti)
check(d._esp_ti_radio({'described': {'modules': [{'id': 'tiradio', 'enabled': False}]}}, rt) is None
      and d._esp_ti_radio({'described': {'modules': []}}, rt) is None, 'a radio module off, or none: still drawn')
rt['states']['tiradio.status']['attrs']['mode'] = 'thread_rcp'
check(d._esp_ti_radio(row, rt)['mode'] == 'thread_rcp', 'the Thread RCP mode on the card')
rt['states']['tiradio.status']['attrs']['mode'] = 'zigmon'
check(d._esp_ti_radio(row, rt)['mode'] == 'zigmon', 'the ZIGMon radio mode on the card')
rt['states']['tiradio.status']['attrs']['mode'] = '<script>'
check(d._esp_ti_radio(row, rt)['mode'] is None, 'a mode not known taken')
# (5.84, esp32 1.9.0) one radio page: the efr32radio module drives the CC2652P, its entity efr32radio.chip
rt9 = {'online': True, 'states': {'efr32radio.status': {'value': 'off'}, 'efr32radio.chip': {'value': 'running', 'attrs': {
    'mode': 'router', 'image': 'Z-Stack router 20250403 (64 children)'}}}}
row9 = {'described': {'modules': [{'id': 'efr32radio', 'name': 'CC2652P radio', 'enabled': True}]}}
t9 = d._esp_ti_radio(row9, rt9)
check(t9 and t9['mode'] == 'router' and t9['image'] == 'Z-Stack router 20250403 (64 children)' and t9['state'] == 'running',
      'the 1.9.0 radio (efr32radio.chip) on the card: %r' % t9)
check(d._esp_ti_radio({'described': {'modules': [{'id': 'efr32radio', 'enabled': True}]}}, {'online': True, 'states': {'efr32radio.status': {}}}) is None,
      'an EFR32 gateway (no efr32radio.chip) taken for a CC2652P')
check(d._esp_ti_radio({'described': {'modules': [{'id': 'efr32radio', 'enabled': False}]}}, rt9) is None, 'the radio module off: still drawn')

# the card's line for it (web/index.php's espGwRadio, run in node) and the gateway's detail (espShRadio, as text)
page = (HERE / 'web' / 'index.php').read_text()
fn = page[page.index('function espGwRadio(g) {'):page.index('function espGwMods(g) {')]
tag = page[page.index('var ESP_TI_TAG = '):]
tag = tag[:tag.index('\n')]
js = fn + tag + '\nvar ESP_RMODE_TAG = {}, ESP_R2_WORDS = {}; function espRmodeNow() { return ""; }\n' + \
    'console.log(JSON.stringify([espGwRadio({ti_radio: %s}), espGwRadio({ti_radio: %s}), espGwRadio({}),' \
    ' espGwRadio({ti_radio: %s, radio2: {state: "ready", version: "1.1.4"}})]));' % (
        json.dumps(ti), json.dumps(dict(ti, mode='thread_rcp', state='needs_image', firmware=None, image=None)),
        json.dumps(dict(ti, mode='zigmon', firmware=None, image=None)))
got = subprocess.run(['node', '-e', js], capture_output=True, text=True, timeout=60)
try:
    lines = json.loads(got.stdout)
except ValueError:
    lines = None
check(lines and lines[0]['words'] == 'CC2652P · Zigbee coordinator · Z-Stack 3.x.0 20250321' and lines[0]['cls'] == 'ok'
      and lines[0]['tag'] == 'runs' and lines[1]['words'] == 'CC2652P · Thread RCP' and lines[1]['cls'] == 'warn'
      and lines[1]['tag'] == 'needs its image' and lines[2] is None
      and lines[3]['words'] == 'CC2652P · ZIGMon radio 1.1.4' and lines[3]['cls'] == 'ok',
      'the card\'s radio line: %s' % (got.stdout + got.stderr)[-400:])
sh = page[page.index('function espShRadio(sec, g) {'):page.index('function espShModules(sec, g) {')]
check('g.ti_radio' in sh and "'Zigbee radio'" in sh and 'This board has no second radio' in sh
      and sh.index('g.ti_radio') < sh.index('This board has no second radio'), 'the detail says an SLZB-06U has no radio')

print('the TI images of the release')
pins = esp32_fw_dist.ti_pins()
check([(e['mode'], e['version'], e.get('variant', '')) for e in pins] == [('coordinator', '20250321', ''), ('router', '20250403', ''),
                                                                         ('router', '20250403', '64children'), ('thread_rcp', '20250325', ''),
                                                                         ('zigmon', '1.1.5', '')],
      'the pins: %r' % pins)
rcp = [e for e in pins if e['mode'] == 'thread_rcp'][0]
check(rcp['url'].startswith('https://updates.smlight.tech/') and rcp['file'].endswith('.hex')
      and not (HERE / 'esp32' / 'dist' / rcp['file']).exists() and '0x%su' % rcp['fingerprint'] in
      (HERE / 'esp32' / 'ZigmonGateway' / 'mod_tiradio.cpp').read_text(),
      'SMLIGHT\'s Thread RCP: fetched from SMLIGHT by the gateway, not shipped (its licence), known by its fingerprint')
check(all(e['mode'] != 'thread_rcp' or 'url' in esp32_fw_dist.ti_entry(e) for e in pins), 'the RCP pin in firmware.json without its URL')
check(esp32_fw_dist.ti_problems() == [], 'esp32/dist: %r' % esp32_fw_dist.ti_problems())
known = (HERE / 'esp32' / 'ZigmonGateway' / 'mod_tiradio.cpp').read_text()
for e in pins:
    if e.get('url'):
        continue
    data = (HERE / 'esp32' / 'dist' / e['file']).read_bytes()
    check(esp32_fw_dist.ti_image_problem(data) is None and esp32_fw_dist.ti_fingerprint(data) == e['fingerprint']
          and '0x%su' % e['fingerprint'] in known, '%s: as pinned and known' % e['file'])
locked = bytearray((HERE / 'esp32' / 'dist' / pins[0]['file']).read_bytes())
locked[0x58000 - 88 + 0x33] = 0x00                            # BL_CONFIG's bootloader byte off
check('bootloader' in (esp32_fw_dist.ti_image_problem(bytes(locked)) or ''), 'an image that locks the bootloader out taken')
check((HERE / 'esp32' / 'dist' / 'zstack-NOTICE.txt').is_file(), 'the licence note')
# tools/ti-image.py: the same binary from a hex; one that locks the bootloader out refused
img = (HERE / 'esp32' / 'dist' / pins[1]['file']).read_bytes()


def to_hex(b):
    out, hi = [], -1
    for a in range(0, len(b), 16):
        chunk = b[a:a + 16]
        if chunk == b'\xff' * len(chunk):
            continue
        if a >> 16 != hi:
            hi = a >> 16
            up = bytes([2, 0, 0, 4, hi >> 8, hi & 255])
            out.append(':' + (up + bytes([(-sum(up)) & 255])).hex().upper())
        rec = bytes([len(chunk), (a >> 8) & 255, a & 255, 0]) + chunk
        out.append(':' + (rec + bytes([(-sum(rec)) & 255])).hex().upper())
    out.append(':00000001FF')
    return '\n'.join(out) + '\n'


(W / 'r.hex').write_text(to_hex(img))
got = subprocess.run([sys.executable, str(HERE / 'tools' / 'ti-image.py'), str(W / 'r.hex'), str(W / 'r.bin')], capture_output=True, text=True)
check(got.returncode == 0 and (W / 'r.bin').read_bytes() == img and json.loads(got.stdout)['fingerprint'] == pins[1]['fingerprint'],
      'ti-image.py: %s' % (got.stdout + got.stderr)[-300:])
(W / 'l.hex').write_text(to_hex(bytes(locked)))
got = subprocess.run([sys.executable, str(HERE / 'tools' / 'ti-image.py'), str(W / 'l.hex'), str(W / 'l.bin')], capture_output=True, text=True)
check(got.returncode == 1 and 'refused' in got.stdout and not (W / 'l.bin').exists(), 'ti-image.py took a locking image: %s' % got.stdout)

print('review583 SLZB boards: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
