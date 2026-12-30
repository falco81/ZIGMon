#!/usr/bin/env python3
"""(5.92 / gateway 1.14.0) The M5Stack Core2 - what can be checked without the board: its profile and switches, the
build (a sixth line, the patched sections.ld first on the linker's path, the IRAM check, M5GFX pinned), the source
package's folder, the daemon's board name, the USB flasher's entry and its guess for a classic ESP32, the gateway's
sheet's Deck section, the screen and deck modules registered, the audio module's built-in speaker."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
GW = ROOT / 'esp32' / 'ZigmonGateway'
fails = []


def check(cond, what):
    print(('ok    ' if cond else 'FAIL  ') + what)
    if not cond:
        fails.append(what)


cfg = (GW / 'gw_config.h').read_text()
check('#define GW_BOARD_M5CORE2 6' in cfg and '#  define GW_WITH_BT_CLASSIC GW_IS_CORE2' in cfg,
      'gw_config.h: the Core2 id, Bluetooth Classic on it')
check(re.search(r'#  define GW_WITH_IR\s+\(!GW_IS_CORE2\)', cfg) and re.search(r'#  define GW_WITH_RF433\s+\(!GW_IS_CORE2\)', cfg)
      and re.search(r'#  define GW_WITH_RGB_LED\s+\(!GW_IS_CORE2\)', cfg) and re.search(r'#  define GW_WITH_SCREEN\s+GW_IS_CORE2', cfg),
      'no IR, 433 MHz or WS2812 on it (IRAM), the screen only there')
_v = re.search(r'#define GW_FW_VERSION\s+"(\d+)\.(\d+)\.(\d+)"', cfg)
check(_v is not None and tuple(int(x) for x in _v.groups()) >= (1, 14, 0), 'gateway firmware 1.14.0 or later')
bh = (GW / 'core_board.h').read_text()
bc = (GW / 'core_board.cpp').read_text()
check('#  define GW_BOARD_KEY "m5stack-core2"' in bh and 'GW_BOARD_M5CORE2 is a classic ESP32 board' in bh, 'core_board.h: its key, a classic ESP32')
check('"m5stack-core2",\n    "M5Stack Core2",' in bc and 'kCore2Fixed' in bc and 'return &kCore2;' in bc, 'core_board.cpp: the profile, found by key')
ino = (GW / 'ZigmonGateway.ino').read_text()
check('gw::registry::add(gw::screenModule());' in ino and 'gw::registry::add(gw::deckModule());' in ino
      and 'gw::core2hw::begin();' in ino and 'gw::core2hw::loop();' in ino, 'the .ino: the hardware started, the modules registered')
led = (GW / 'led_write.h').read_text()
check('#if !GW_WITH_RGB_LED' in led, 'the WS2812 writer left out where there is none')
au = (GW / 'mod_audio.cpp').read_text()
check('#define GW_AUDIO_I2S_OUT (!GW_WITH_BT_CLASSIC || GW_IS_CORE2)' in au and 'core2hw::speaker(true);' in au
      and 'optionOut(oo, "builtin", "The built-in speaker");' in au and 'set_.i2sBclk = 12;' in au,
      'audio: the built-in speaker (NS4168 on 12/0/2, its amplifier through the power chip) beside Bluetooth')
# (1.16.0) its audio settings save: no strapping-pin refusal for its own speaker's pins, and the saved settings load
check('if (!GW_IS_LINUX && !GW_IS_CORE2 && !pinsFree(s, err)) return false;' in au,
      'audio: the Core2\'s fixed speaker pins (12, 0, 2) are not refused as strapping pins on save')
i_caps, i_load = au.find('caps_.i2sOut = true;   // (1.16.0) before load()'), au.find('    load();\n#if GW_IS_CORE2')
check(0 <= i_caps < i_load, 'audio: the Core2\'s speaker counted before its saved settings are checked')
aj = (GW / 'web' / 'app.js').read_text()
check("title = 'The built-in speaker';" in aj, 'audio page: the built-in speaker, not "No speaker paired"')
pm = (GW / 'core2_logic.h').read_text()
check('out[0] = {0x93, (uint8_t)(on ? 0x06 : 0x05), 0x00};' in pm and 'out[0] = {0x94, 28, 0x00};' in pm,
      'the speaker\'s amplifier: AXP192 GPIO2, AXP2101 ALDO3 3.3 V (as M5Unified)')
sh = (ROOT / 'tools' / 'build-firmware.sh').read_text()
check("'esp32|m5stack-core2|esp32:esp32:esp32:FlashMode=qio,FlashSize=16M,PartitionScheme=custom,PSRAM=enabled,CPUFreq=240|" in sh,
      'build-firmware.sh: the sixth build')
check('esp32_iram_ld.py" "$sdk/ld/sections.ld"' in sh and 'compiler.c.elf.flags=\\"-L$WORK/ld-$tag\\" $flags' in sh
      and 'esp32_iram_ld.py" --check' in sh, '... the patched sections.ld first on the linker\'s path, the IRAM check')
check('"M5GFX@0.3.2"' in sh and 'm5stack-core2) echo "-DGW_BOARD=GW_BOARD_M5CORE2"' in sh, '... M5GFX pinned, its define')
sys.path.insert(0, str(ROOT / 'tools'))
import esp32_fw_dist as dist  # noqa: E402
check(any(v[0] == 'M5Stack-Core2' and v[2] == 'm5stack-core2' for v in dist.VARIANTS), 'the source package: a Core2 folder')
names = [n for n, _d in dist.src_zip_entries(str(GW))]
check('M5Stack-Core2/esp32_iram_ld.py' in names, '... with the linker script tool its ARDUINO-IDE.txt explains')
# (1.14.0) the built-in PDM microphone and the screen's siren
check('#  include "driver/i2s_pdm.h"' in au and 'i2s_channel_init_pdm_rx_mode(rx, &pc)' in au
      and 'I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER)' in au and 'core2::MIC_PDM_CLK' in au,
      'audio: the built-in microphone over PDM on I2S port 0 (CLK GPIO 0, DATA 34)')
check('"record_from", "Record from", "select"' in au and 'p.getBool("c2in", true)' in au and 'core2::recordProblem(' in au,
      'audio: the "Record from" setting (built-in microphone / Bluetooth link), kept, with its rules')
check('if (c2micWant_) {   // a recording took the I2S port' in au and 'builtin_ && c2micWant_' in au
      and 'if (g_capWanted && !g_capFromMic) {' in au,
      'audio: the built-in speaker gives the port up while the microphone records; the Bluetooth sink stays out of it')
check('if (!strcmp(n, "siren")) return sirenReq(in, out, err);' in au and '!strcmp(it.url, "siren:")' in au
      and 'sirenSound(buf, 1024, pos)' in au and 'it.priority = PRIO_MAX;' in au,
      'audio: the generated siren, priority 3, started and stopped by a call')
sc = (GW / 'mod_screen.cpp').read_text()
check('core2::HoldButton siren_;' in sc and 'a->webCall("siren", true,' in sc and '"Hold for the siren"' in sc
      and 'core2::screenSoundAllowed(snap_.silent)' in sc and 'core2::HOLD_MS' in sc,
      'screen: the Audio page\'s hold-for-siren button (0.7 s), quiet in silent mode')
lg = (GW / 'core2_logic.h').read_text()
check('struct HoldButton' in lg and 'struct MicFilter' in lg and 'constexpr uint32_t HOLD_MS = 700;' in lg,
      'core2_logic.h: the hold button and the microphone\'s filter (host-tested)')
z = (ROOT / 'zigmon.py').read_text()
check("'m5stack-core2': 'M5Stack Core2'" in z and 'def esp_deck_set(' in z and "one.get('what') == 'deck_press'" in z,
      'the daemon: its name, the deck kept and a press handled')
w = (ROOT / 'web' / 'index.php').read_text()
check("'esp32/m5stack-core2': ['M5Stack Core2'" in w and "mine.chip === 'esp32' ? 'm5stack-core2'" in w,
      'the USB flasher: its build, guessed for a classic ESP32')
check("['deck', 'Deck', 'deckgrid']" in w and "function espShDeck(" in w and 'qsAttach(q, ESP_DECK_QS)' in w,
      'the gateway\'s sheet: the Deck section, its picker with the shared search')
check("if (g.board === 'm5stack-core2') return 'Core2';" in w, 'the Audio tab\'s strip: Core2')

# (1.14.0) a module's settings schema is read under "settings" (core_registry, api_config): one under "fields"
# shows no settings on its page and takes none
import re as _re
for m in sorted((ROOT / 'esp32' / 'ZigmonGateway').glob('mod_*.cpp')):
    body = m.read_text()
    for sch in _re.findall(r'void settingsSchema\(JsonObject (\w+)\)[^{]*\{(.*?)\n  \}', body, _re.S):
        check('%s["fields"]' % sch[0] not in sch[1], '%s: its settings schema under "fields", not "settings"' % m.name)

# (5.92) ZIGMon takes an image as large as the app slot: the Core2's is over 4 MB, and firmware.json reads
sys.path.insert(0, str(ROOT / 'tools'))
import esp32_fw_dist as _fd
check(z.count('ESP_FW_MOST = 6 * 1024 * 1024') == 1 and _fd.OTA_MAX == 6 * 1024 * 1024,
      'ZIGMon\'s largest gateway image is the 6 MB slot')
_fj = ROOT / 'esp32' / 'dist' / 'firmware.json'
if _fj.exists():
    sys.path.insert(0, str(ROOT))
    import zigmon as _zm
    try:
        _got = _zm.esp_gh_manifest(_fj.read_bytes())
        check(any(b.get('board') == 'm5stack-core2' for b in (_got.get('builds') or [])),
              'esp32/dist/firmware.json reads in ZIGMon with the Core2 build')
    except ValueError as e:
        check(False, 'esp32/dist/firmware.json reads in ZIGMon: %s' % e)

print()
if fails:
    print('%d failed' % len(fails))
    sys.exit(1)
print('all good')
