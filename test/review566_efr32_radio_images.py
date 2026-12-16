#!/usr/bin/env python3
"""Gateway firmware 1.3.1, the EFR32 radio page's firmware laid out as the Firmware page (the SLZB-06Mg26 report from
1.3.0 in Zigbee router mode: "the check is doubled, at the bottom only Install again, I cannot switch the 64-children
build, no images from ZIGMon and GitHub as on the Firmware page").

Against esp32/tests/webmock.py (the web UI as the firmware serves it: web_assets.h unpacked), states efr32-router (the
standard router build installed, the signed release pinning the coordinator, the router and its 64-children build) and
efr32 (ZIGMon radio, ZIGMon offering 1.0.2), on a desktop and a phone:
  * one check per source: no "Check pinned images" any more, "Check again" (the radio asked again) only on the mode card,
    "Check for updates" in the Images from ZIGMon header, "Check GitHub" in the Images from GitHub header - one request
    (fw_github_check), from the radio images' source;
  * the sections Images from ZIGMon, Images from GitHub, Upload a .gbl (a drop zone);
  * every image row has its own action: the running build Installed + Install again…, the 64-children build Install…
    (mode_set asks for that variant from GitHub), another mode Switch…; ZIGMon radio's rows Switch… in the router mode,
    Installed / Install in ZIGMon radio's;
  * a .gbl dropped on the upload zone: a Zigbee image installed as the coordinator or the router (mode_set, upload);
  * (the radio images' source) the "Source: …" details: an http:// folder refused, a fork's https:// folder saved, shown
    and used by the next check;
  * the firmware's side (core_ghupdate.cpp): github_radio_url taken by the web UI's settings only (not in ZIGMon's
    config schema), checked as the gateway's (gh::radioUrlAsked: https, ending in /), used for every radio job
    (gh::radioSource), the release key still verifying what is fetched; esp32/tests/test_ghupdate.cpp has the unit test.
Fails on the 1.3.0 page (two "Check pinned images", no sections, no per-row actions, no radio source).

    python3 test/review566_efr32_radio_images.py < /dev/null

Ports 21860-21863 (webmock). Every name and address is made up.
"""
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
GW = HERE / 'esp32' / 'ZigmonGateway'
W = Path(tempfile.mkdtemp(prefix='zigmon-efrimg-'))
STATES = {'desktop/router': (21860, 'efr32-router'), 'desktop/zigmon': (21861, 'efr32'),
          'phone/router': (21862, 'efr32-router'), 'phone/zigmon': (21863, 'efr32')}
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


def gbl():
    """A small Zigbee .gbl: header, application tag (Zigbee), END with its CRC."""
    b = struct.pack('<II', 0x03A617EB, 8) + struct.pack('<II', 0x03000000, 0)
    b += struct.pack('<II', 0xF40A0AF4, 28) + struct.pack('<III', 1, 0x08000300, 0) + b'EmberZNet'.ljust(16, b'\0')
    b += struct.pack('<II', 0xFD0303FD, 64) + bytes(64)
    b += struct.pack('<II', 0xFC0404FC, 4)
    return b + struct.pack('<I', zlib.crc32(b) & 0xFFFFFFFF)


# ---- the firmware's side ----
print('the firmware: the radio images\' source')
gh = (GW / 'core_ghupdate.cpp').read_text()
logic = (GW / 'core_ghlogic.cpp').read_text()
schema = (GW / 'core_cfgschema.cpp').read_text()
_fwv = re.search(r'#define GW_FW_VERSION\s+"(\d+)\.(\d+)\.(\d+)"', (GW / 'gw_config.h').read_text())
check(_fwv is not None and tuple(int(x) for x in _fwv.groups()) >= (1, 3, 1), 'GW_FW_VERSION is 1.3.1 or newer')
check(re.search(r'vals\["github_radio_url"\]', gh) and 'gh::radioUrlAsked(rurl.as<const char*>()' in gh,
      'settingsSet takes github_radio_url, checked by gh::radioUrlAsked')
check('github_radio_url' not in schema, 'the radio source is not a ZIGMon config field (the web UI\'s admin only)')
check(re.search(r'radioJob \? gh::radioSource\(ghs\(\)\.url, ghs\(\)\.rurl\) : ghs\(\)\.url', gh) is not None,
      'every radio job (ZIGMon radio, a mode\'s image) fetches from gh::radioSource')
check('p.putString("rurl", ghs().rurl)' in gh and 'p.getString("rurl"' in gh, 'the radio source kept in NVS ("rurl")')
check(re.search(r'o\["radio_url"\] = ghs\(\)\.rurl', gh) is not None, 'the page is told the radio source')
check('if (!install) modeJob(base, efr::MODE_COUNT, "");' in gh, 'one check: ZIGMon radio\'s build and every pinned image')
check(re.search(r'bool fetchThirdParty[\s\S]{0,400}ed25519::verify\(sig, gh::RELEASE_KEY, man, manLen\)', gh) is not None,
      'the pinned images\' firmware.json still verified by the release key')
check(re.search(r'const char\* radioUrlAsked[\s\S]{0,300}urlProblem\(in\)', logic) is not None, 'radioUrlAsked checks as urlProblem')
check('radioUrlAsked("http://fork.example/dist/"' in (HERE / 'esp32' / 'tests' / 'test_ghupdate.cpp').read_text(),
      'the unit test of the radio source (esp32/tests/test_ghupdate.cpp)')

# ---- the page ----
procs = []
try:
    web = W / 'web'
    subprocess.run([sys.executable, str(HERE / 'esp32' / 'tests' / 'unpack_assets.py'), str(web)], check=True,
                   stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    (W / 'router.gbl').write_bytes(gbl())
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
        cfg = {'ports': {k: v[0] for k, v in STATES.items()}, 'gbl': str(W / 'router.gbl')}
        got = subprocess.run(['node', str(HERE / 'test' / 'review566_efr32_radio_images.js')], capture_output=True, text=True,
                             timeout=600, cwd=str(W), stdin=subprocess.DEVNULL,
                             env=dict(os.environ, NODE_PATH=node_path, H_CFG=json.dumps(cfg)))
        try:
            res = json.loads((got.stdout.strip().splitlines() or ['{}'])[-1])
        except ValueError:
            res = {'bad': ['the page script: ' + (got.stdout + got.stderr)[-2500:]]}
        for b_ in res.get('bad') or []:
            check(False, 'page: ' + b_)
        check(res.get('checked', 0) >= 50, 'the page checked too little: %r' % res.get('checked'))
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
