#!/usr/bin/env python3
"""ZIGMon 5.82.0 / gateway firmware 1.7.3: what the USB set-up and Identify-as-a-toggle rest on, in the firmware's source.

  * `status json`: one line, STATUS-JSON {...}, never the Wi-Fi password or a key; `name "<name>"` sets the name shown in
    ZIGMon (1-40 printable characters), both in `help`;
  * Identify: 1-240 s, 0 stops it, on the CLI (`identify off`), POST /zigmon/v1/identify and /api/system/identify;
    identify_left in hello, the overview and the system answers;
  * it shows in silent mode too (the led module's quiet rule no longer needs keep_brief for it) and blinks on and off;
  * without the led module the board's own LEDs blink (core_board_hw registers a fallback, run from its loop);
  * the page's Update over USB keeps NVS: it writes 0x0-0x9000, the otadata at 0xE000 and the app at 0x10000 - and the
    sketch's partition table has NVS at 0x9000 and otadata at 0xE000.

    python3 test/review582_usb_identify.py < /dev/null
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
GW = HERE / 'esp32' / 'ZigmonGateway'
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)
        print('  FAILED: ' + what)
    return ok


def rd(name):
    return (GW / name).read_text()


def fn(src, head):
    i = src.index(head)
    return src[i:src.index('\n}\n', i)]


cli = rd('core_cli.cpp')
sj = fn(cli, 'static void cmdStatusJson()')
check('O().print("STATUS-JSON ");' in sj and 'serializeJson(d, O());' in sj, 'status json: one STATUS-JSON line')
check(not re.search(r'\.pass\b|deviceKey|loadCert|getPassword|secret', sj), 'status json carries a password or a key')
for k in ('"fw"', '"chip"', '"board"', '"id"', '"name"', '"hostname"', '"ip"', '"password"', '"paired"', '"fingerprint"',
          '"wifi"', '"eth"', '"dhcp"', '"ssid"', '"connected"', '"pending"'):
    check('[' + k + ']' in sj, 'status json without %s' % k)
check('strcmp(c, "status") == 0 && argc == 2 && strcmp(argv[1], "json") == 0' in cli, 'status json not dispatched')
nm = fn(cli, 'static void cmdName(int argc, char** argv)')
check('isCleanText(argv[1], 40)' in nm and 'config::saveNet();' in nm and 'copyStr(n.name' in nm, 'name: checked, kept')
check('{"name", "name [' in cli and '{"status", "status [json]"' in cli, 'help lists name and status json')
idc = cli[cli.index('else if (strcmp(c, "identify") == 0) {'):]
idc = idc[:idc.index('} else if (strcmp(c, "fw") == 0)')]
check('signal::IDENTIFY_MAX_S' in idc and 'strcmp(argv[1], "off") == 0' in idc and 'signal::identify(0, "CLI", err)' in idc,
      'the CLI: 1-240, identify off')

sh = rd('core_signal.h')
check('static const uint32_t IDENTIFY_MAX_S = 240;' in sh and 'void setIdentifyFallback(' in sh and 'uint32_t identifyLeftS();' in sh,
      'core_signal.h: 240, the fallback, the time left')
sc = rd('core_signal.cpp')
idf = fn(sc, 'bool identify(uint32_t seconds, const char* by, String& err)')
check('if (seconds == 0)' in idf and 'g_run(0, e)' in idf and 'g_fb(0, e)' in idf, 'identify(0) stops both')
check('modAvail() ? g_run : fbAvail() ? g_fb : nullptr' in idf, 'the led module first, else the board fallback')
check('bool identifyAvailable() { return modAvail() || fbAvail(); }' in sc, 'available with either')

az = rd('api_zigmon.cpp')
check('v.as<int>() < 0 || v.as<int>() > (int)signal::IDENTIFY_MAX_S' in az and 'd["identify_left"] = il;' in az, 'POST /identify 0-240, hello\'s identify_left')
aw = rd('api_web.cpp')
check('v.as<int>() < 0 || v.as<int>() > (int)signal::IDENTIFY_MAX_S' in aw and aw.count('signal::identifyLeftS()') >= 2,
      '/api/system/identify 0-240, identify_left in overview and system')

ml = rd('mod_led.cpp')
check('const bool asked = holding || identOn || (silent::brief() && (testOn_ || test2On_));' in ml,
      'the led module: identify shows in silent mode')
check('c = ph ? ident_.colour(now) : led::BLACK;' in ml and 'lit2 = ph;' in ml, 'the led module: identify blinks on and off')
check('if (seconds == 0) {   // (1.7.3) stopped' in ml, 'the led module stops on 0')
check('ID_MAX_S = 240' in rd('led_logic.h'), 'led_logic: 240 s')

bh = rd('core_board_hw.cpp')
check('signal::setIdentifyFallback(&idRun, &idAvail);' in bh, 'the board fallback registered')
check('if (g_idOn) { idTick(); return; }' in bh, 'the fallback run from the board loop')
show = fn(bh, 'static void idShow(bool lit)')
check('ledLevel(p.statusLed' in show and 'g_linkOut' in show and 'led::hwWrite(rp' in show, 'the fallback: status, link and RGB LEDs')
check('silent' not in fn(bh, 'static void idTick()'), 'the fallback asks silent mode')

# the page's Update over USB: what it writes against the partition table
pt = rd('partitions.csv')
check(re.search(r'^nvs,\s*data,\s*nvs,\s*0x9000,', pt, re.M) and re.search(r'^otadata,\s*data,\s*ota,\s*0xe000,\s*0x2000', pt, re.M | re.I)
      and re.search(r'^app0,\s*app,\s*ota_0,\s*0x10000,', pt, re.M), 'partitions.csv: nvs 0x9000, otadata 0xE000, app0 0x10000')
page = (HERE / 'web' / 'index.php').read_text()
check("var FL_KEEP = {boot: [0, 0x9000], otadata: [0xE000, 0x2000], app: 0x10000};" in page and 'eraseAll: false' in page,
      'the page: Update over USB writes around NVS')
_fwv = re.search(r'#define GW_FW_VERSION\s+"(\d+)\.(\d+)\.(\d+)"', rd('gw_config.h'))
check(_fwv is not None and tuple(map(int, _fwv.groups())) >= (1, 7, 3), 'the firmware version (1.7.3 or later)')

print('review582 USB set-up and Identify in the firmware: %s' % ('all good' if not bad else '%d failed' % len(bad)))
sys.exit(1 if bad else 0)
