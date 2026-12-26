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
check(re.search(r'#define GW_FW_VERSION\s+"1\.14\.0"', cfg) is not None, 'gateway firmware 1.14.0')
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
z = (ROOT / 'zigmon.py').read_text()
check("'m5stack-core2': 'M5Stack Core2'" in z and 'def esp_deck_set(' in z and "one.get('what') == 'deck_press'" in z,
      'the daemon: its name, the deck kept and a press handled')
w = (ROOT / 'web' / 'index.php').read_text()
check("'esp32/m5stack-core2': ['M5Stack Core2'" in w and "mine.chip === 'esp32' ? 'm5stack-core2'" in w,
      'the USB flasher: its build, guessed for a classic ESP32')
check("['deck', 'Deck', 'deckgrid']" in w and "function espShDeck(" in w and 'qsAttach(q, ESP_DECK_QS)' in w,
      'the gateway\'s sheet: the Deck section, its picker with the shared search')
check("if (g.board === 'm5stack-core2') return 'Core2';" in w, 'the Audio tab\'s strip: Core2')

print()
if fails:
    print('%d failed' % len(fails))
    sys.exit(1)
print('all good')
