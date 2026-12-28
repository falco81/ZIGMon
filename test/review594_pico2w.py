#!/usr/bin/env python3
"""(Pico) The Raspberry Pi Pico 2 W gateway: its release files, ZIGMon's handling of them, the flasher's choice and guard.

  * tools/esp32_fw_dist.py: the update image (gzip, the ZGWFW1 marker as the gzip header's comment) made from a program
    and read back (chip rp2350, board rpi-pico2w); the UF2 is the same program (picotool's RP2350-E10 blocks first); the
    manifest lists the Pico in large_builds with its "uf2"; a raw program or an RP2040 UF2 is refused; the source package
    has the Pico folder with the ZigmonPico library, and its README names the core and libraries;
  * ZIGMon: the board's name; esp_fw_inspect takes the update image and refuses the UF2, the raw program and a tampered
    image; esp_gh_manifest offers the Pico build as kind "uf2" (no esptool), esp_uf2_problem takes only an RP2350 UF2 of
    the gateway; Update all's pick (_esp_fw_newest) matches chip and board;
  * the web flasher (web/index.php, run in node): the UF2 check, the RP2350 drive guard (INFO_UF2.TXT naming the RP2350,
    nothing else on the drive), the gzip update parsed; the Pico button, its USB vendor id and DTR, the update over USB
    branching to the UF2 way;
  * the gateway's sources: the board profile and its key, gw_config's line for the source package, the modules it cannot
    run listed with why, the image check for rp2350.

    python3 test/review594_pico2w.py < /dev/null
"""
import importlib.util
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
W = Path(tempfile.mkdtemp(prefix='zigmon-pico-'))
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


ver = next(l.split('"')[1] for l in (HERE / 'esp32/ZigmonGateway/gw_config.h').read_text().splitlines() if '#define GW_FW_VERSION ' in l)
sys.path.insert(0, str(HERE / 'tools'))
import esp32_fw_dist as D                                       # noqa: E402

# ---- the release tool -----------------------------------------------------------------------------------------------
check('rp2350' in D.CHIPS, 'the release tool knows the chip rp2350')
mk = ('ZGWFW1|%s|rp2350|1|1798462294|rpi-pico2w|' % ver).encode()
prog = b'\x00\x20\x08\x20' + os.urandom(3000) + mk + os.urandom(250000)
gz = D.make_pico_ota(prog)
check(gz[:4] == b'\x1f\x8b\x08\x10' and mk in gz[:120], 'the update image: gzip with the marker as its header comment')
v, chip, proto, build, board = D.inspect_bin_board(gz)
check((v, chip, board) == (ver, 'rp2350', 'rpi-pico2w'), 'the marker read back: %r' % ((v, chip, board),))
uf2 = D.make_uf2(prog)
# picotool puts two blocks of the "absolute" family first (RP2350-E10): taken as the same program
e10 = b''.join(struct.pack('<IIIIIIII', D.UF2_MAGIC[0], D.UF2_MAGIC[1], 0x2000, 0x10FFFF00, 256, i, 2, D.UF2_FAMILY_ABSOLUTE)
               + b'\xef' * 256 + b'\x00' * 220 + struct.pack('<I', D.UF2_MAGIC[2]) for i in range(2))
check(D.pico_problems(gz, e10 + uf2) == [], 'the UF2 and the update image are one program: %r' % D.pico_problems(gz, e10 + uf2))
check(D.pico_problems(gz, D.make_uf2(prog[:-1] + b'\x01')), 'another program\'s UF2 is refused')
check(D.pico_problems(gz, D.make_uf2(prog, family=0xE48BFF56)), 'an RP2040 UF2 is refused')
for raw, what in ((prog, 'the raw program'), (gz[:-12], 'a cut image'), (gz.replace(b'rpi-pico2w', b'rpi-pico2x', 1), 'a marker not the program\'s')):
    try:
        D.inspect_bin_board(raw)
        check(False, 'the release tool took %s' % what)
    except ValueError:
        pass
check(D.pico_problems(D.make_pico_ota(prog + os.urandom(2 * 1024 * 1024))), 'a program over 2 MB is refused')

dist = W / 'dist'
dist.mkdir()
ota, u = dist / ('ZigmonGateway-%s-rp2350-pico2w.bin' % ver), dist / ('ZigmonGateway-%s-rp2350-pico2w.uf2' % ver)
ota.write_bytes(gz)
u.write_bytes(e10 + uf2)
subprocess.run([sys.executable, '-I', str(HERE / 'tools/esp32_fw_dist.py'), 'src-zip', str(HERE / 'esp32/ZigmonGateway'),
                str(dist / ('ZigmonGateway-%s.zip' % ver))], check=True, capture_output=True)
(W / 'bw.json').write_text('{}')
ide = [x[4] for x in D.VARIANTS if x[1] == 'rp2350']
check(len(ide) == 1, 'the source package has one Pico folder (VARIANTS)')
r = subprocess.run([sys.executable, '-I', str(HERE / 'tools/esp32_fw_dist.py'), 'manifest', str(dist), str(HERE / 'esp32/ZigmonGateway'),
                    ver, str(W / 'bw.json'), 'rp2350|rpi-pico2w|%s|%s|rp2040:rp2040:rpipico2w|%s' % (ota, u, json.dumps(ide[0] if ide else {}))],
                   capture_output=True, text=True)
check(r.returncode == 0, 'the manifest: ' + r.stderr[-800:])
m = json.loads((dist / 'firmware.json').read_text())
lb = m.get('large_builds') or []
check([b['chip'] for b in lb] == ['rp2350'] and not m.get('builds') and not m.get('board_builds'),
      'the Pico build in large_builds only: %r' % {k: m.get(k) for k in ('builds', 'board_builds', 'large_builds')})
check(lb and lb[0].get('uf2', {}).get('file') == u.name and 'factory' not in lb[0], 'its first install is the UF2, not a factory image')
with zipfile.ZipFile(dist / ('ZigmonGateway-%s.zip' % ver)) as z:
    names = z.namelist()
    readme = z.read('README.txt').decode()
check(any(n.startswith('Raspberry-Pi-Pico-2-W/ZigmonGateway/gw_config.h') for n in names), 'the Pico folder holds the sketch')
check(any(n.endswith('Raspberry-Pi-Pico-2-W/libraries/ZigmonPico/library.properties') for n in names), 'the Pico folder holds the ZigmonPico library')
check('package_rp2040_index.json' in readme and 'rp2040:rp2040@' in readme and 'ZigmonPico' in readme,
      'the README names the arduino-pico core, its version and the library')
with zipfile.ZipFile(dist / ('ZigmonGateway-%s.zip' % ver)) as z:
    cfg = z.read('Raspberry-Pi-Pico-2-W/ZigmonGateway/gw_config.h').decode()
check('\n#define GW_BOARD GW_BOARD_PICO2W' in cfg, 'its gw_config.h sets the Pico board')

# ---- ZIGMon ---------------------------------------------------------------------------------------------------------
spec = importlib.util.spec_from_file_location('zigmon', HERE / 'zigmon.py')
Z = importlib.util.module_from_spec(spec)
sys.argv = ['zigmon']
spec.loader.exec_module(Z)
check('rp2350' in Z.ESP_FW_CHIPS and Z.ESP_FW_BOARD_NAMES.get('rpi-pico2w') == 'Raspberry Pi Pico 2 W', 'ZIGMon knows the chip and the board')
info = Z.esp_fw_inspect(gz)
check(info['chip'] == 'rp2350' and info['board'] == 'rpi-pico2w' and info['version'] == ver, 'ZIGMon reads the update image: %r' % info)
for raw, what in ((e10 + uf2, 'the UF2'), (prog, 'the raw program'), (gz[:40] + bytes([gz[40] ^ 1]) + gz[41:], 'a tampered image')):
    try:
        Z.esp_fw_inspect(raw)
        check(False, 'ZIGMon took %s as an update' % what)
    except ValueError:
        pass
parsed = Z.esp_gh_manifest(json.dumps(m).encode())
pb = [b for b in parsed['builds'] if b['chip'] == 'rp2350']
check(pb and pb[0]['board'] == 'rpi-pico2w' and (pb[0].get('factory') or {}).get('kind') == 'uf2'
      and pb[0]['factory']['file'].endswith('.uf2'), 'ZIGMon offers the Pico build as a UF2: %r' % pb)
check(Z.esp_uf2_problem(e10 + uf2) is None, 'ZIGMon takes the RP2350 UF2: %r' % Z.esp_uf2_problem(e10 + uf2))
check(Z.esp_uf2_problem(D.make_uf2(prog, family=0xE48BFF56)), 'ZIGMon refuses an RP2040 UF2')
check(Z.esp_uf2_problem(D.make_uf2(prog.replace(b'rpi-pico2w', b'generic000'))), 'ZIGMon refuses a UF2 of another board')
clean = Z.esp_unavailable_clean([{'id': 'wifisniff', 'name': 'Wi-Fi sniffer', 'why': 'no monitor mode'}, {'id': 'BAD id'}, 'x'])
check(clean == [{'id': 'wifisniff', 'name': 'Wi-Fi sniffer', 'why': 'no monitor mode'}], 'ZIGMon keeps the unavailable modules: %r' % clean)
src = (HERE / 'zigmon.py').read_text()
check("out['unavailable'] = esp_unavailable_clean(h.get('unavailable'))" in src, 'the hello\'s unavailable list is kept')
check("'kind': 'uf2' if uf2 else 'esptool'" in src, 'devices/factory says how the image goes on (uf2)')

# ---- ZIGMon's audio: a Pico with the audio module is an audio gateway like the others -------------------------------
zigmon = Z
zigmon.log = lambda *a, **k: None
zigmon.load_config()
zigmon.CONFIG.update({'db_file': str(W / 'z.db'), 'api_port': 21794, 'token_file': str(W / 'token'),
                      'plugs': [], 'sensors': [], 'weather': False, 'state_dir': str(W), 'sensor_listen': False,
                      'audio': True, 'audio_url': ''})
d = zigmon.Daemon()
try:
    AUD = {'modules': [{'id': 'audio', 'enabled': True}]}
    d.store.set_meta('esp_gateways', json.dumps([
        {'id': 'a1b2c3d4e594', 'address': '10.77.9.40', 'board': 'rpi-pico2w', 'chip': 'rp2350', 'described': AUD,
         'hello': {'board': 'rpi-pico2w', 'model': 'rp2350', 'fw': ver}},
        {'id': 'a1b2c3d4e595', 'address': '10.77.9.41', 'board': 'rpi-pico2w', 'described': {'modules': [{'id': 'blesense'}]}}]))
    check([r['id'] for r in d.audio_rows()] == ['a1b2c3d4e594'], 'the Pico with the audio module is an audio gateway: %r'
          % [r['id'] for r in d.audio_rows()])
    check(d.audio_gw_hosts() == ['10.77.9.40'], 'the Pico\'s address in the gateways\' audio list: %r' % d.audio_gw_hosts())
    body, _digest = d.apply_body()
    check(body['access']['gwaudio']['from'] == ['10.77.9.40'], 'nginx\'s "The gateways\' audio" row: %r' % body['access'])
    item = next((x for x in d.fw_auto(access=body['access']) if x['key'] == 'audio'), None)
    check(item and any('10.77.9.40' in json.dumps(r) for r in item['rules']), 'the firewall\'s Audio gateways item: %r' % item)
finally:
    try:
        d.store.close()
    except Exception:                                       # noqa: BLE001
        pass
page0 = (HERE / 'web/index.php').read_text()
check("function audIsBt(g) { return !!(g.caps && g.caps.bt_classic); }" in page0
      and "if (g.board === 'rpi-pico2w') return 'Pico 2 W';" in page0, 'the Audio tab names the Pico and routes it as Bluetooth')
check('A2DP source only' not in page0, 'nothing Pico-only in the Audio tab')
mod = (HERE / 'esp32/ZigmonGateway/mod_audio.cpp').read_text()
brd0 = (HERE / 'esp32/ZigmonGateway/core_board.cpp').read_text()
check('caps_.a2dpSink = false;' in mod and '#    define GW_WITH_BT_CLASSIC 1' in (HERE / 'esp32/ZigmonGateway/gw_config.h').read_text(),
      'the Pico\'s audio module is the Bluetooth one (caps bt_classic, a speaker only)')
check((HERE / 'esp32/pico/ZigmonPico/src/pico_bluedroid.cpp').is_file(), 'Bluedroid\'s calls on BTstack')
check('recover it over BOOTSEL' in page0, 'ZIGMon\'s update dialog says how a Pico is recovered')
check('recover over BOOTSEL' in (HERE / 'esp32/ZigmonGateway/web/app.js').read_text(), 'the gateway\'s Firmware page says it too')
check('#    define GW_WITH_BLEHID 1' in (HERE / 'esp32/ZigmonGateway/gw_config.h').read_text() and 'att_server_init' in (HERE / 'esp32/pico/ZigmonPico/src/nimble_btstack.cpp').read_text() and '"blehid"' not in brd0,
      'the Bluetooth remote is built on the Pico (HID over GATT on BTstack) and not listed as missing')
hid = (HERE / 'esp32/ZigmonGateway/mod_blehid.cpp').read_text()
check(hid.count('hidIn(g_hid, ') == 2 and hid.count('hidOut(g_hid, ') == 1 and 'hidBootIn(g_hid' in hid and 'hidBootOut(g_hid' in hid
      and 'zgwhid::moduleLayout' in (HERE / 'esp32/tests/test_pico_hiddb.cpp').read_text(),
      'the GATT database test builds the module\'s real layout (two inputs, one output, boot in and out)')
check('gwPicoGattProblem' in hid and 'LOGE(MOD, "GATT server not started' in hid, 'a database that does not fit is an error, never "GATT server up"')
check('verifyImage' in (HERE / 'esp32/pico/ZigmonPico/src/pico_ota.cpp').read_text(), 'the whole image is checked before the copy')

# ---- the web flasher -------------------------------------------------------------------------------------------------
page = (HERE / 'web/index.php').read_text()
check("['pico', 'chip', 'A Raspberry Pi Pico 2 W'," in page and "if (k[0] === 'pico') flPicoStart();" in page,
      'Flash a new ESP / Pico offers the Pico (5.94.1: a card in its first step)')
check('FL_VIDS[FL_PICO_VID]' in page and 'var FL_PICO_VID = 0x2e8a;' in page, 'the Pico\'s USB is a known port')
check("if (st.chip === 'rp2350') return flPicoUsbUpdate(bd, r);" in page, 'update over USB of a Pico goes the UF2 way')
check('dataTerminalReady: pico' in page, 'its console gets DTR')


def fn(name):
    i = page.index('function %s(' % name)
    depth, j = 0, page.index('{', i)
    while True:
        c = page[j]
        depth += c == '{'
        depth -= c == '}'
        j += 1
        if depth == 0:
            return page[i:j]


node = shutil.which('node')
if check(node, 'node for the page\'s functions'):
    js = '\n'.join(fn(n) for n in ('flPicoUf2Problem', 'flPicoCheckDrive', 'espFwParsePico')) + r'''
var FL_PICO_FILES = ['INFO_UF2.TXT', 'INDEX.HTM', 'CURRENT.UF2'];
function drive(files) {
  return { values: function () { var a = Object.keys(files).map(function (n) { return {name: n}; }), i = 0;
             return { next: function () { return Promise.resolve(i < a.length ? {done: false, value: a[i++]} : {done: true}); } }; },
           getFileHandle: function (n) { return Promise.resolve({ getFile: function () { return Promise.resolve({ text: function () { return Promise.resolve(files[n]); } }); } }); } };
}
var out = {};
var uf2 = new Uint8Array(require('fs').readFileSync(process.argv[2])), gz = new Uint8Array(require('fs').readFileSync(process.argv[3]));
out.uf2 = flPicoUf2Problem(uf2);
var rp40 = new Uint8Array(uf2); new DataView(rp40.buffer).setUint32(512 * 2 + 28, 0xE48BFF56, true);
out.rp40 = flPicoUf2Problem(rp40);
out.gz = espFwParsePico(gz);
var INFO = 'UF2 Bootloader v1.0\r\nModel: Raspberry Pi RP2350\r\nBoard-ID: RP2350\r\n';
Promise.all([
  flPicoCheckDrive(drive({'INFO_UF2.TXT': INFO, 'INDEX.HTM': '', 'CURRENT.UF2': ''})).then(function () { return 'ok'; }, function (e) { return 'no: ' + e.message; }),
  flPicoCheckDrive(drive({'INFO_UF2.TXT': INFO, 'thesis.docx': ''})).then(function () { return 'ok'; }, function (e) { return 'no: ' + e.message; }),
  flPicoCheckDrive(drive({'photo.jpg': ''})).then(function () { return 'ok'; }, function (e) { return 'no: ' + e.message; }),
  flPicoCheckDrive(drive({'INFO_UF2.TXT': 'UF2 Bootloader v3.0\r\nModel: Raspberry Pi RP2\r\nBoard-ID: RPI-RP2\r\n', 'INDEX.HTM': ''})).then(function () { return 'ok'; }, function (e) { return 'no: ' + e.message; })
]).then(function (r) { out.drives = r; console.log(JSON.stringify(out)); });
'''
    (W / 'fl.js').write_text(js)
    r = subprocess.run([node, str(W / 'fl.js'), str(u), str(ota)], capture_output=True, text=True, timeout=60)
    if check(r.returncode == 0, 'the page\'s Pico functions run: ' + r.stderr[-600:]):
        o = json.loads(r.stdout.strip().splitlines()[-1])
        check(o['uf2'] == '', 'the page takes the RP2350 UF2: %r' % o['uf2'])
        check('another chip' in o['rp40'], 'the page refuses an RP2040 block: %r' % o['rp40'])
        check(o['gz'].get('chip') == 'rp2350' and o['gz'].get('board') == 'rpi-pico2w' and o['gz'].get('version') == ver,
              'the page reads the update image: %r' % o['gz'])
        d = o['drives']
        check(d[0] == 'ok', 'the RP2350 drive is taken: %r' % d[0])
        check(d[1].startswith('no:') and 'other files' in d[1], 'a drive with other files is refused: %r' % d[1])
        check(d[2].startswith('no:') and 'INFO_UF2' in d[2], 'a drive without INFO_UF2.TXT is refused: %r' % d[2])
        check(d[3].startswith('no:') and 'RP2350' in d[3], 'an RP2040\'s drive is refused: %r' % d[3])

# ---- the gateway's sources -------------------------------------------------------------------------------------------
gw = HERE / 'esp32/ZigmonGateway'
cfg = (gw / 'gw_config.h').read_text()
check('#define GW_BOARD_PICO2W 8' in cfg and '// #define GW_BOARD GW_BOARD_PICO2W' in cfg, 'gw_config.h has the Pico board')
brd = (gw / 'core_board.cpp').read_text()
check('"rpi-pico2w"' in brd and '"Raspberry Pi Pico 2 W"' in brd and 'kPicoMissing' in brd, 'the board profile and its missing modules')
for mod in ('wifisniff', 'ir', 'rf433', 'screen', 'deck'):
    check(re.search(r'\{"%s", "[^"]+", "[^"]{20,}"\}' % mod, brd), 'the Pico says why it has no %s' % mod)
check('picoImageProblem' in (gw / 'core_otalogic.cpp').read_text(), 'the gateway checks a Pico update before writing it')
check((HERE / 'esp32/pico/build.sh').is_file() and (HERE / 'esp32/pico/ZigmonPico/library.properties').is_file(), 'the Pico build exists')

shutil.rmtree(W, ignore_errors=True)
if bad:
    print('%d check(s) FAILED' % len(bad))
    sys.exit(1)
print('review594_pico2w: all good')
