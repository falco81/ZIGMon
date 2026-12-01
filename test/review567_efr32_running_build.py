#!/usr/bin/env python3
"""Gateway firmware 1.3.2: the EFR32 page names the router build that runs and marks exactly it Installed; Images from
ZIGMon lists ZIGMon's radio-mode images (the SLZB-06Mg26U report from 1.3.1: "the radio runs EmberZNet router 8.0.3.0
(64 children), but the page shows the standard build Installed / Install again… and the 64-children one Other build;
Chosen and Image: without the variant; Images from ZIGMon lists only ZIGMon radio").

Against esp32/tests/webmock.py (the web UI as the firmware serves it: web_assets.h unpacked), on a desktop and a 400 px
phone:
  * efr32-router-64-file: the record lost the variant (only its file's name says 64 children) - the 64-children row
    Installed + Install again…, the standard one Other build + Install…, exactly one row Installed; the mode card's
    Image, the chosen tile and the Radio firmware card name "EmberZNet router 8.0.3.0 (64 children)";
  * efr32-router-64-sha: the same told by the SHA-256 recorded (preferred over a file name of the standard build);
  * efr32-router-unrecorded: no record - no build Installed, "build not recorded" said;
  * efr32-router: the standard build (recorded) still Installed;
  * Images from ZIGMon: ZIGMon radio as before, and each radio-mode image ZIGMon offers (GET fw offer_images) as a row as
    under Images from GitHub (the same Installed logic): Switch… / Install… / Install again…; the sheet's source
    "From ZIGMon" asks ZIGMon to send it (fw_mode_request {mode, variant, confirm}), the request shown;
  * the switch sheet's segments (The image, Build) never clip their words: scrollWidth <= clientWidth, inside the sheet;
    "installed" only on the running build.
The firmware's side is checked in its source: the record keeps the SHA-256 and is written only once a switch has begun
(GitHub: after the download and its checks; an upload: after switchMode; ZIGMon: in finish), GET /radio-mode reports the
variant (efr::resolveImageRecord fills it in from the pins), core_radiofw keeps the offer's images and asks ZIGMon with an
event (radio_mode_request). esp32/tests/test_efr32modes.cpp has the record's unit tests.
Fails on the 1.3.1 page (the standard build Installed, no ZIGMon radio-mode rows, clipped segments).

    python3 test/review567_efr32_running_build.py < /dev/null

Ports 21870-21877 (webmock). Every name and address is made up.
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
GW = HERE / 'esp32' / 'ZigmonGateway'
W = Path(tempfile.mkdtemp(prefix='zigmon-efrbuild-'))
STATES = {'desktop/64file': (21870, 'efr32-router-64-file'), 'desktop/64sha': (21871, 'efr32-router-64-sha'),
          'desktop/unrecorded': (21872, 'efr32-router-unrecorded'), 'desktop/router': (21873, 'efr32-router'),
          'phone/64file': (21874, 'efr32-router-64-file'), 'phone/64sha': (21875, 'efr32-router-64-sha'),
          'phone/unrecorded': (21876, 'efr32-router-unrecorded'), 'phone/router': (21877, 'efr32-router')}
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def up(port):
    end = time.time() + 15
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', port), 0.2).close()
            return True
        except OSError:
            time.sleep(0.1)
    return False


# ---- the firmware's side ----
print('the firmware: the recorded image, ZIGMon\'s radio-mode images')
cfgh = (GW / 'gw_config.h').read_text()
mod = (GW / 'mod_efr32radio.cpp').read_text()
ghu = (GW / 'core_ghupdate.cpp').read_text()
rfw = (GW / 'core_radiofw.cpp').read_text()
ev = (GW / 'core_events.cpp').read_text()
modes = (GW / 'efr_modes.cpp').read_text()
_fw = re.search(r'#define GW_FW_VERSION\s+"(\d+)\.(\d+)\.(\d+)"', cfgh)
check(_fw is not None and tuple(int(x) for x in _fw.groups()) >= (1, 3, 2), 'GW_FW_VERSION is 1.3.2 or later')
# the record: written only once the switch has begun, with the SHA-256
gh_path = mod[mod.index('if (!strcmp(src, "github"))'):mod.index('uint8_t* d = nullptr;', mod.index('if (!strcmp(src, "github"))'))]
check('recordImage(' not in gh_path, 'mode_set (github) records nothing before the image is fetched and checked')
check(re.search(r'if \(!efr32::switchMode\(mode, buf, off, "github", err\)\) return false;[\s\S]{0,500}'
                r'efr32radioRecordSent\(mode, t\.product, t\.version, t\.file, t\.variant, t\.label, t\.sha256\)', ghu) is not None,
      'the GitHub job records its pin (variant, SHA-256) once the switch has begun')
check(re.search(r'if \(!efr32::switchMode\(m, d, n, uploaded \? "upload" : "builtin", err\)\) return 409;[\s\S]{0,300}recordImage\([^;]*upSha\)', mod) is not None,
      'an upload is recorded (with its SHA-256) only once its switch has begun')
check(re.search(r'efr32radioRecordSent\(mode, efr::modeInfo\(mode\)\.product, version, "", variant, vlabel, sha\)', rfw) is not None,
      'the image ZIGMon sent is recorded with its SHA-256')
check('efr::resolveImageRecord(&r, pins, n, &known)' in mod and 'im["build_known"] = known;' in mod and 'im["sha256"] = r.sha256;' in mod,
      'GET /radio-mode: the variant resolved from the pins, the SHA-256 and whether the build is known')
check('if (pass && r->sha256[0]) break;' in modes, 'a recorded SHA-256 is matched by it alone')
# ZIGMon's radio-mode images
check('parseModeOffer(images, &mlist, &mn, err)' in rfw and 'o["offer_images"]' in rfw, 'the offer\'s images kept and listed (offer_images)')
check('events::emitGateway("radio_mode_request", js);' in rfw and '"radio_mode_request") == 0' in ev, 'a mode\'s image asked of ZIGMon by an event')
check(re.search(r'requestMode[\s\S]{0,900}efr::CONFIRM_SWITCH', rfw) is not None, 'the request wants the typed confirm')
check('!strcmp(nm, "fw_mode_request")' in rfw, 'the web call fw_mode_request')
check(re.search(r'if \(strcmp\(hex, g_sha\) != 0\)', rfw) is not None, 'what ZIGMon sends is still checked against its SHA-256')
# (diagnostics) ZIGMon radio's UART pins kept, the image's compared; the raw listen watches the ESP32's other lines
efr = (GW / 'core_efr32.cpp').read_text()
check('p.putBytes("zpins", zpins_, sizeof zpins_);' in mod and 'o["zigmon_pins"]' in mod and 'o["pins_hint"] = hint;' in mod and
      'efr::imagePins(mode_, GW_BOARD_KEY, &ir, &it)' in mod, 'ZIGMon radio\'s pins kept in NVS, shown, compared with the image\'s')
listen = efr[efr.index('void routerListen(bool reset) {'):efr.index('// The S_ROUTER state\'s work')]
check(re.search(r"const int8_t wpin\[efr::WATCH_COUNT\] = \{layout\(\)\.tx, wr\.rts, wr\.cts\};", listen) is not None and
      'pinMode((uint8_t)wpin[k], INPUT);' in listen, 'the raw listen lets go of the ESP32\'s TX, RTS and CTS')
check('watch[k].bytes = decodeOn(wpin[k]);' in listen and re.search(r'uartClose\(\);\s*bool reopened = uartOpen\(baud\);', listen) is not None,
      'a line that changed is decoded (the UART\'s RX moved onto it), the UART opened again as before')
check('w["watch_hint"]' in efr and 'e["edges"] = x.edges;' in efr, 'raw_last.watch and watch_hint')
# (1.3.2) the UART layout: the SLZB-06Mg26U's community images (TX PA05, RX PA06) opened RX GPIO 17 / TX GPIO 18
check('const efr::UartLayout& w = layout();' in efr and 'uart_set_pin(PORT, w.tx, w.rx,' in efr, 'uartOpen opens the layout\'s pins')
reset = efr[efr.index('void resetInto(bool bootloader, int asMode = -1) {'):]
reset = reset[:reset.index('\n}\n')]
check('efr::resetSteps(change, steps, sizeof steps)' in reset and 'case efr::RS_LAYOUT: applyLayout(want); break;' in reset and
      'layoutFor(bootloader, asMode < 0 ? (int)g_mode : asMode)' in reset, 'a reset puts the layout in place while RESET is held')
check('resetInto(false, mode);   // (1.3.2)' in efr and 'resetInto(false, efr::MODE_ZIGMON);' in efr and '!floating(wiring().tx)' in efr,
      'the mode is probed in its layout, ZIGMon radio in the board\'s own, nothing driven where the image drives')
check('o["uart"]' in mod and 'u["layout"] = words;' in mod, 'GET /radio-mode says the layout')
readme = (HERE / 'esp32' / 'README.md').read_text()
navod = (HERE / 'esp32' / 'NAVOD.md').read_text()
proto = (HERE / 'esp32' / 'PROTOCOL.md').read_text()
check('PA06' in readme and 'PB01' in readme and 'PA06' in navod and 'PB01' in navod and '"uart":{' in proto, 'the 26U\'s wiring in README, NAVOD, PROTOCOL')
check('testUartLayout()' in (HERE / 'esp32' / 'tests' / 'test_efr32modes.cpp').read_text(), 'the layout\'s unit tests')
check('testLineWatch()' in (HERE / 'esp32' / 'tests' / 'test_efr32modes.cpp').read_text(), 'the lines\' unit tests (esp32/tests/test_efr32modes.cpp)')
check('"watch":{"esp_tx"' in (HERE / 'esp32' / 'PROTOCOL.md').read_text() and '"offer_images"' in (HERE / 'esp32' / 'PROTOCOL.md').read_text(),
      'PROTOCOL.md says it')
check('test_efr32modes' in (HERE / 'esp32' / 'tests' / 'run.sh').read_text() and 'testImageRecord()' in (HERE / 'esp32' / 'tests' / 'test_efr32modes.cpp').read_text(),
      'the record\'s unit tests (esp32/tests/test_efr32modes.cpp)')

# ---- the page ----
procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    for name, (port, mode) in STATES.items():
        procs.append(subprocess.Popen([sys.executable, str(HERE / 'esp32' / 'tests' / 'webmock.py'), str(port), mode],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                                      env=dict(os.environ, WEB_DIR=str(web))))
    for port, _ in STATES.values():
        check(up(port), 'webmock on %d did not start' % port)
    node_path = subprocess.run(['npm', 'root', '-g'], capture_output=True, text=True).stdout.strip()
    if not node_path or not (Path(node_path) / 'playwright').exists():
        check(False, 'no playwright here')
    else:
        cfg = {'ports': {k: v[0] for k, v in STATES.items()}}
        got = subprocess.run(['node', str(HERE / 'test' / 'review567_efr32_running_build.js')], capture_output=True, text=True,
                             timeout=900, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 100, 'the page checked too little: %r' % res.get('checked'))
        print('  %d page checks' % res.get('checked', 0))
finally:
    for p in procs:
        p.terminate()
    for p in procs:
        try:
            p.wait(5)
        except Exception:                                   # noqa: BLE001
            p.kill()
    shutil.rmtree(str(W), ignore_errors=True)

print('FAILED: %d' % len(bad) if bad else 'all good')
sys.exit(1 if bad else 0)
