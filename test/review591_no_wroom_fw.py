"""(5.91 / gateway 1.13.0) The ESP32-WROOM-32 is no longer supported: without PSRAM one HTTPS session took most of the
internal RAM left beside Wi-Fi, the gateway's page and ZIGMon's calls kept failing and it crashed. Gone: the board
profile, its partition table with the one-slot updater (esp32/ZigmonUpdater and the app's hand-over), its build and its
images, the GPIO 1 console-LED and IRAM work-arounds. The Bluetooth Classic audio code stays, built out: no board
enables GW_WITH_BT_CLASSIC."""
import json, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GW = os.path.join(ROOT, 'esp32', 'ZigmonGateway')
fails = []


def check(cond, what):
    print(('ok    ' if cond else 'FAIL  ') + what)
    if not cond:
        fails.append(what)


def read(p):
    return open(os.path.join(ROOT, p), encoding='utf-8', errors='replace').read()


src = {}
for dp, dn, fn in os.walk(GW):
    for f in fn:
        if f.endswith(('.cpp', '.h', '.ino', '.csv', '.js', '.html')) and f != 'web_assets.h':
            src[os.path.relpath(os.path.join(dp, f), GW)] = open(os.path.join(dp, f), encoding='utf-8', errors='replace').read()
hits = sorted(f for f, t in src.items() if 'GW_BOARD_WROOM32' in t.replace('// 5 was', '') and f != 'gw_config.h'
              or 'esp32-wroom32' in t or 'GW_IS_WROOM32' in t)
check(not hits, 'no WROOM-32 profile, switch or board key in the sketch (%s)' % ', '.join(hits[:5]))
check(not re.search(r'#define GW_BOARD_WROOM32\b', src['gw_config.h']), 'gw_config.h no longer defines GW_BOARD_WROOM32')
check('partitions_esp32-wroom32.csv' not in os.listdir(GW), 'its partition table is gone')
check(not os.path.exists(os.path.join(ROOT, 'esp32', 'ZigmonUpdater')), 'esp32/ZigmonUpdater (the one-slot updater) is gone')
check('updater_ticket.h' not in os.listdir(GW), "the updater's ticket is gone")
ota = src['core_ota.cpp'] + src['core_ota.h'] + src['api_fw.cpp'] + src['core_ghupdate.cpp']
check('updaterPart' not in ota and 'handedOff' not in ota and 'updaterLayout' not in ota,
      "the app's hand-over to an updater is gone (core_ota, api_fw, core_ghupdate)")
check('sendViaUpdater' not in src[os.path.join('web', 'app.js')] and '/upd/' not in src[os.path.join('web', 'app.js')],
      "the gateway's page no longer uploads through an updater")
check('shareConsole' not in src['led_write.h'] + src['mod_led.cpp'] and 'userLedOnConsole' not in src['core_board.h'],
      'the GPIO 1 console-LED work-around is gone')
check('localtime_r' not in src['core_sys.cpp'], "the classic ESP32's IRAM work-around (localtime_r) is gone")
check('Serial.setPins(3, 1)' not in src['ZigmonGateway.ino'], 'the UART0 pin reset of the WROOM-32 is gone')
cfg = src['gw_config.h']
check(re.search(r'#ifndef GW_WITH_BT_CLASSIC\s*\n#  define GW_WITH_BT_CLASSIC (0|GW_IS_CORE2)', cfg) is not None,
      'Bluetooth Classic audio stays in the sources, off by default (1.14.0: on the M5Stack Core2 only)')
check('GW_WITH_BT_CLASSIC' in src['mod_audio.cpp'], "the audio module's Bluetooth Classic code is kept (built out)")
# (5.94) the Raspberry Pi Pico 2 W enables it: its audio rides BTstack's A2DP source behind Bluedroid's calls
# (esp32/pico), inside its own #if GW_IS_PICO block - no ESP32 board does
def _bt_on(t):
    t = re.sub(r'#if GW_IS_PICO\n.*?\n#endif', '', t, flags=re.S)   # the Pico's block
    return re.search(r'#\s*define\s+GW_WITH_BT_CLASSIC\s+1', t) is not None
bt_on = [f for f, t in src.items() if _bt_on(t)]
check(not bt_on, 'no ESP32 board enables GW_WITH_BT_CLASSIC (%s)' % bt_on)
check(re.search(r'#define GW_FW_VERSION\s+"1\.1[3-9]\.\d+"', cfg) is not None, 'gateway firmware 1.13.0 or later')

bf = read('tools/build-firmware.sh')
check('wroom32' not in bf and 'updater' not in bf.replace('echo "updater:"', ''), 'build-firmware.sh builds no WROOM-32 and no updater')
fd = read('tools/esp32_fw_dist.py')
check('wroom' not in fd.lower() and 'LAYOUTS' not in fd and 'UPDATER' not in fd, 'esp32_fw_dist.py has no WROOM layout or updater')
dist = os.path.join(ROOT, 'esp32', 'dist')
check(not [f for f in os.listdir(dist) if 'wroom' in f], 'esp32/dist holds no WROOM-32 image')
fj = os.path.join(dist, 'firmware.json')
if os.path.exists(fj):
    m = json.load(open(fj))
    blob = json.dumps(m)
    check('wroom' not in blob and '"layout"' not in blob and '"updater"' not in blob,
          'firmware.json lists no WROOM-32 build and no updater')
    vk = tuple(int(x) for x in str(m.get('version', '0.0.0')).split('.'))
    check(vk >= (1, 13, 0), 'firmware.json is 1.13.0 or later: %s' % m.get('version'))
    boards = sorted([b.get('board', 'generic') + '/' + b['chip'] for b in m.get('builds', []) + m.get('board_builds', [])])
    # (1.14.0) the M5Stack Core2 is the classic ESP32's only build
    check(len([b for b in boards if not b.endswith('/esp32')]) == 5 and
          [b for b in boards if b.endswith('/esp32')] in ([], ['m5stack-core2/esp32']),
          'the five builds, the classic ESP32 only as the Core2: %s' % boards)

print()
if fails:
    print('%d failed' % len(fails))
    sys.exit(1)
print('all good')
