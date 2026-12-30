#!/usr/bin/env bash
# ZIGMon ESP32 Gateway: native checks of the firmware.
#
#  1. Unit tests of the portable parts (Yeelock packets, request signing and verification,
#     the pairing proof, PBKDF2, the CLI tokenizer and line editor, the replay ring, the
#     event ring, sessions/lockout), built with g++ against a vendored SHA-256/SHA-1
#     (tests/vendor/mini_sha.h) instead of mbedTLS. They assert PROTOCOL.md section 7.
#     (1.1.0) tests/test_ble.cpp: the BLE sensor formats and the presence logic.
#     (Ethernet) tests/test_board.cpp: the board profiles, the W5500's pins, the network priority,
#     the marker's board field and the board-aware pick from firmware.json - for each board profile.
#     (1.1.1) tests/test_storage.cpp: the flash partitions (core_partlogic); tests/test_bleident.cpp:
#     what a BLE device is (ble_ident); tests/test_known.cpp: what ZIGMon already has (ble_known, PROTOCOL.md 11.11).
#     (1.3.2) tests/test_console.cpp: the web console's rules, its capture and gate (PROTOCOL.md 11.12).
#     (1.3) tests/test_generic.cpp: the I2C sensor drivers, 1-Wire, GPIO, the Wi-Fi networks, the backup,
#     local rules and safe mode.
#     tests/test_fallback.cpp: the fallback rules from ZIGMon (PROTOCOL.md 20).
#     (Pico) tests/test_boot.cpp: the boot crumbs and rescue mode (boot_logic).
#     (EFR32) tests/test_efr32.cpp: the EFR32 second radio - the ESP32's protocol code against the EFR32
#     firmware's own (efr32/src, compiled for x86), XMODEM-CRC against a simulated Gecko bootloader, the
#     banner, the EZSP/ASH and HDLC detection, .gbl checks, the spectrum, the Light remotes' EFR32 backend;
#     and the EFR32 firmware's own native tests (efr32/tests: the protocol logic, framing, pins, the GBL writer).
#  2. A syntax check (g++ -fsyntax-only) of EVERY .cpp and the .ino of the sketch against the
#     stub headers in tests/stubs/ (Arduino, ESP-IDF, mbedTLS, NimBLE-Arduino 1.4, ArduinoJson
#     7; 1.1.0: IRremoteESP8266 2.8, rc-switch 2.6, SmartRC-CC1101-Driver-Lib 2.5), and again with
#     tests/stubs-nimble2/ (NimBLE-Arduino 2.x, its scan callbacks included). The stubs mirror the
#     real signatures used, so most API mistakes are caught.
#
# Usage: esp32/tests/run.sh            (needs only g++)
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
sketch="$here/../ZigmonGateway"
out="${TMPDIR:-/tmp}/zigmon-gw-tests"
mkdir -p "$out"
CXX="${CXX:-g++}"
WARN="-Wall -Wextra -Wno-unused-parameter"
# AddressSanitizer + UBSan when the compiler has them.
SAN="-fsanitize=address,undefined -fno-omit-frame-pointer"
echo "int main(){}" | "$CXX" -x c++ $SAN - -o "$out/san" 2>/dev/null || SAN=""

echo "== unit tests"
# The LED write layer twice: Arduino core 3.1+ (rgbLedWrite) and 2.x (neopixelWrite).
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -c "$here/test_led_hw.cpp" -o "$out/led_hw_new.o"
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -DLED_HW_OLD=1 -c "$here/test_led_hw.cpp" -o "$out/led_hw_old.o"
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  -I"$here" \
  "$here/test_main.cpp" "$here/shim_crypto.cpp" "$out/led_hw_new.o" "$out/led_hw_old.o" "$sketch/led_logic.cpp" "$sketch/core_board.cpp" \
  "$sketch/core_util.cpp" "$sketch/core_netcfg.cpp" "$sketch/core_crypto_portable.cpp" "$sketch/core_proto.cpp" \
  "$sketch/core_eventring.cpp" "$sketch/core_mem.cpp" "$sketch/core_cliline.cpp" \
  "$sketch/core_authlogic.cpp" "$sketch/yeelock_proto.cpp" "$sketch/yeelock_codes.cpp" "$sketch/lock_item.cpp" \
  "$sketch/core_otalogic.cpp" "$sketch/core_cfgschema.cpp" "$sketch/yeelock_fast.cpp" \
  "$sketch/button_logic.cpp" "$sketch/core_localevents.cpp" -o "$out/unit"
# (1.1.0) the ir and rf433 modules' portable parts: code storage, climate, the 433 MHz logic, pins
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_irrf.cpp" "$sketch/irrf_codes.cpp" "$sketch/irrf_logic.cpp" "$sketch/core_pins.cpp" \
  "$sketch/led_logic.cpp" "$sketch/core_board.cpp" "$sketch/core_util.cpp" -o "$out/unit_irrf"
"$out/unit_irrf"
# (1.2.0) the Light remotes module's portable parts: Mi-Light / PL1167 frames, the sniffer, BLE lamps,
# the assumed light state, the records, the shared SPI pins; the radio diagnostics (the nRF24 set-ups against a
# register model of RF24 1.4.11, the RPD sweep's timing, channel activity, raw groups, BLE bursts, a remote's layout)
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_lightremote.cpp" "$sketch/lr_proto.cpp" "$sketch/lr_model.cpp" "$sketch/lr_ble.cpp" "$sketch/lr_diag.cpp" "$sketch/lr_rf002.cpp" \
  "$sketch/core_pins.cpp" "$sketch/led_logic.cpp" "$sketch/core_board.cpp" "$sketch/core_util.cpp" -o "$out/unit_lr"
"$out/unit_lr"
# (1.3) the generic modules and core features: I2C drivers (datasheet maths), 1-Wire, GPIO, several Wi-Fi
# networks, the backup (AES-256-GCM, the passphrase round trip, partial restore, pins across boards), local
# rules, safe mode - once per board profile
for b in GW_BOARD_GENERIC_S3 GW_BOARD_SLZB06MG26U GW_BOARD_SLZB06U GW_BOARD_WS_C5KIT GW_BOARD_M5CORE2; do
  "$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -DGW_BOARD=$b -I"$here" \
    "$here/test_generic.cpp" "$here/shim_crypto.cpp" "$sketch/core_crypto_portable.cpp" "$sketch/core_util.cpp" \
    "$sketch/core_localevents.cpp" "$sketch/drv_i2c.cpp" "$sketch/drv_bosch.cpp" "$sketch/drv_sensirion.cpp" \
    "$sketch/drv_aht20.cpp" "$sketch/drv_light.cpp" "$sketch/drv_ina.cpp" "$sketch/drv_onewire.cpp" \
    "$sketch/gpio_logic.cpp" "$sketch/wifimulti_logic.cpp" "$sketch/backup_logic.cpp" "$sketch/localrules_logic.cpp" \
    "$sketch/health_logic.cpp" "$sketch/core_pins.cpp" "$sketch/led_logic.cpp" "$sketch/core_board.cpp" -o "$out/generic_$b"
  "$out/generic_$b"
done
# (PROTOCOL.md 15) "Tell ZIGMon when my address changes": when a notice goes out, its body and signature, the URL
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_announce.cpp" "$here/shim_crypto.cpp" "$sketch/core_announce_logic.cpp" "$sketch/core_proto.cpp" \
  "$sketch/core_util.cpp" "$sketch/core_crypto_portable.cpp" -o "$out/unit_announce"
# (1.12.0, PROTOCOL.md 24) the audio module's portable logic: 22050 mono -> 44100 stereo, 44.1/48 k stereo -> 16 k mono,
# the level, the test tone, the player's priorities, loops and ducking, the settings, the URLs and pins, the chunks and
# their signature (PROTOCOL.md 24.5's vectors)
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_audio.cpp" "$here/shim_crypto.cpp" "$sketch/audio_logic.cpp" "$sketch/core_proto.cpp" \
  "$sketch/core_util.cpp" "$sketch/core_crypto_portable.cpp" -o "$out/unit_audio" -lm
"$out/unit_audio"
"$out/unit_announce"
# (PROTOCOL.md 20) the fallback rules from ZIGMon: the check, the stored set, offline with the grace, the hand-over,
# presses, readings, "then wait", the cooldown, the Shelly requests, the log, never in a backup
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -I"$here" \
  "$here/test_fallback.cpp" "$sketch/fallback_logic.cpp" "$sketch/backup_logic.cpp" "$here/shim_crypto.cpp" \
  "$sketch/core_crypto_portable.cpp" "$sketch/core_util.cpp" "$sketch/core_board.cpp" "$sketch/led_logic.cpp" -o "$out/unit_fallback"
"$out/unit_fallback"
# (1.1.0) updates from GitHub: Ed25519 against OpenSSL's signatures, firmware.json, the URL, versions
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_ghupdate.cpp" "$sketch/core_ed25519.cpp" "$sketch/core_ghlogic.cpp" "$sketch/core_otalogic.cpp" \
  "$sketch/core_util.cpp" "$sketch/core_board.cpp" "$sketch/led_logic.cpp" -o "$out/unit_gh"
"$out/unit_gh"
# (1.14.0) the M5Stack Core2's portable logic: its power chip, the battery, touch, the deck's grid and pages
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_core2.cpp" -o "$out/unit_core2"
# (Pi) the Pirate Audio HAT's buttons, pages and presses (pirate_logic.h)
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_pirate.cpp" -o "$out/unit_pirate"
"$out/unit_pirate"
"$out/unit_core2"
# (screen 1.4.0) the Core2's screen lock with a PIN: its states, the tries and the wait, the salted hash, the keypad's layout
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -I"$here" "$here/test_core2lock.cpp" "$here/shim_crypto.cpp" \
  "$sketch/core_crypto_portable.cpp" "$sketch/core_util.cpp" -o "$out/unit_core2lock"
"$out/unit_core2lock"
# (1.15.5) a deck tile's picture from ZIGMon: the rows in pieces, raw and packed, per tile; the blit (deck_image.h)
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_deckimg.cpp" -o "$out/unit_deckimg"
"$out/unit_deckimg"
# (audio 1.3.0) the microSD card's portable logic: WAV write/read, MP3 frames, card paths (no ".."), where a recording
# goes, FORMAT typed, the cache's file heads and PSRAM eviction, the deck store's SHA / spill / adopt, the IMU's wake
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_sdcard.cpp" -o "$out/unit_sdcard"
"$out/unit_sdcard"
# (Ethernet) the board profiles, Ethernet, the marker's board field: once per board profile
for b in GW_BOARD_GENERIC_S3 GW_BOARD_SLZB06MG26U GW_BOARD_SLZB06U GW_BOARD_WS_C5KIT GW_BOARD_M5CORE2; do
  "$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -DGW_BOARD=$b \
    "$here/test_board.cpp" "$sketch/core_board.cpp" "$sketch/core_ethlogic.cpp" "$sketch/core_netcfg.cpp" \
    "$sketch/core_util.cpp" "$sketch/core_ghlogic.cpp" "$sketch/core_otalogic.cpp" "$sketch/led_logic.cpp" -o "$out/board_$b"
  "$out/board_$b"
done
# ... the released generic build has USB CDC On Boot disabled (the CLI stays on the UART port); the
# SLZB-06Mg26U's has it enabled (its only port is the USB-C of the native USB: GPIO 43/44 are its I2C),
# and is built for the board (-DGW_BOARD), with QSPI PSRAM and DIO flash, listed under board_builds
# (1.1.1) the flash partitions: names, the app image's size from its headers (also the released one's)
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_storage.cpp" "$sketch/core_partlogic.cpp" "$sketch/core_saf.cpp" "$sketch/core_mem.cpp" -o "$out/unit_storage"
"$out/unit_storage" "$here"/../dist/ZigmonGateway-*-esp32s3.bin
python3 - "$here/../../tools/build-firmware.sh" "$here/../dist/firmware.json" <<'PY'
import json, os, re, sys
src = open(sys.argv[1]).read()
rows = re.findall(r"^\s+'([a-z0-9]+)\|([a-z0-9-]+)\|([^|']+)\|", src, re.M)
byb = {(chip, b): fqbn for chip, b, fqbn in rows}
# (1.7.0) the ESP32-C5: a generic build and the Waveshare ESP32-C5-WIFI6-KIT's
assert set(byb) == {('esp32s3', 'generic'), ('esp32s3', 'slzb-06mg26u'), ('esp32s3', 'slzb-06u'), ('esp32c5', 'generic'),
                    ('esp32c5', 'ws-c5-wifi6-kit'), ('esp32', 'm5stack-core2')}, \
    'build-firmware.sh: one build per chip and board: %r' % sorted(byb)
g, s = byb[('esp32s3', 'generic')], byb[('esp32s3', 'slzb-06mg26u')]
assert 'CDCOnBoot=default' in g and 'CDCOnBoot=cdc' not in g, 'the generic release build must have USB CDC On Boot disabled'
assert 'PSRAM=opi' in g and 'FlashMode=qio' in g
assert 'CDCOnBoot=cdc' in s and 'PSRAM=enabled' in s and 'FlashMode=dio' in s and 'PartitionScheme=custom' in s and 'PartitionScheme=custom' in g
assert 'FlashSize=16M' in s
assert byb[('esp32s3', 'slzb-06u')] == s, '(1.8.0) the SLZB-06U: the SLZB-06Mg26U\'s board, its build the same menu'
for k in (('esp32c5', 'generic'), ('esp32c5', 'ws-c5-wifi6-kit')):
    c = byb[k]
    assert c.startswith('esp32:esp32:esp32c5:') and 'CDCOnBoot=default' in c and 'PSRAM=enabled' in c and 'FlashMode=qio' in c, c
    assert 'FlashSize=16M' in c and 'PartitionScheme=custom' in c, c
# (1.14.0) the M5Stack Core2: a classic ESP32 with PSRAM, 16 MB, the sketch's two 6 MB slots
c2 = byb[('esp32', 'm5stack-core2')]
assert c2.startswith('esp32:esp32:esp32:') and 'PSRAM=enabled' in c2 and 'FlashSize=16M' in c2 and 'PartitionScheme=custom' in c2, c2
assert 'esp32_iram_ld.py' in src and '--check' in src, 'build-firmware.sh: the Core2 needs its patched sections.ld and the IRAM check'
# (1.13.0) the classic ESP32-WROOM-32 build is gone
assert 'wroom' not in src.lower().replace('esp32-c5-wroom', ''), 'build-firmware.sh still builds the WROOM-32'
if os.path.exists(sys.argv[2]):
    m = json.load(open(sys.argv[2]))
    for b in m['builds']:
        assert b.get('board', 'generic') == 'generic', 'builds[] holds the generic builds only'
        assert 'CDCOnBoot=default' in json.dumps(b) and '"Enabled"' not in json.dumps(b).replace('"psram": "Enabled"', ''), 'esp32/dist was built with USB CDC On Boot enabled'
    for b in m.get('board_builds', []):
        assert b['board'] != 'generic'
        assert ('CDCOnBoot=cdc' in b['fqbn']) == (b['board'] in ('slzb-06mg26u', 'slzb-06u')), b['fqbn']
print('the generic release builds have USB CDC On Boot disabled (the S3, the C5, the Waveshare C5 kit); the SLZB-06Mg26U build enabled, QSPI PSRAM, DIO')
PY

# ... and the release key compiled in is deploy/release-keys/zigmon-release-1.pub
python3 - "$sketch/core_ghlogic.cpp" "$here/../../deploy/release-keys/zigmon-release-1.pub" <<'PY'
import base64, re, sys
src = open(sys.argv[1]).read()
body = re.search(r'RELEASE_KEY\[32\] = \{([^}]*)\}', src).group(1)
got = bytes(int(x, 16) for x in re.findall(r'0x([0-9a-f]{2})', body))
pem = open(sys.argv[2]).read()
der = base64.b64decode(''.join(l for l in pem.splitlines() if not l.startswith('-----')))
assert len(got) == 32 and got == der[-32:], 'RELEASE_KEY in core_ghlogic.cpp is not deploy/release-keys/zigmon-release-1.pub'
print('the release key in core_ghlogic.cpp is deploy/release-keys/zigmon-release-1.pub')
PY
# ... and the Arduino IDE source package: (1.7.0) README.txt and a folder per board, each with ARDUINO-IDE.txt and
# the sketch folder ZigmonGateway/ - exactly the sketch's files, gw_config.h naming that board
python3 - "$here/../../tools" "$sketch" "$out/src.zip" <<'PY'
import os, sys, zipfile
sys.path.insert(0, sys.argv[1])
import esp32_fw_dist as d
d.make_src_zip(sys.argv[2], sys.argv[3])
z = zipfile.ZipFile(sys.argv[3])
names = z.namelist()
assert names[0] == 'README.txt' and sorted(names) == d.expected_zip_names(sys.argv[2]) and not d.zip_problems(sys.argv[3], sys.argv[2])
folders = [v[0] for v in d.VARIANTS]
assert folders == ['ESP32-S3-N16R8', 'SMLIGHT-SLZB-06Mg26U', 'SMLIGHT-SLZB-06U', 'Waveshare-ESP32-C5-WIFI6-KIT', 'M5Stack-Core2',
                   'ESP32-C5-N16R8', 'Raspberry-Pi-Pico-2-W'], folders   # (Pico) the Raspberry Pi Pico 2 W
files = d.sketch_files(sys.argv[2])
cfg = open(os.path.join(sys.argv[2], 'gw_config.h'), 'rb').read()
for folder, chip, board, define, ide in d.VARIANTS:
    # (5.83) the web pages' sources once, in web-sources/: not in the board folders
    want = [folder + '/', folder + '/ARDUINO-IDE.txt', folder + '/ZigmonGateway/'] + [folder + '/ZigmonGateway/' + f for f in files
                                                                                      if not f.startswith('web/')]
    if board == 'm5stack-core2':   # (1.14.0) its linker script step, the tool beside its sketch
        want.append(folder + '/esp32_iram_ld.py')
    if chip == 'rp2350':           # (Pico) the ZigmonPico library beside its sketch (and Mbed TLS in it, when fetched)
        want += [n for n, _d in d.pico_lib_entries(folder + '/')]
    for root, dirs, _f in os.walk(sys.argv[2]):
        for x in dirs:
            rel = os.path.relpath(os.path.join(root, x), sys.argv[2]).replace(os.sep, '/')
            if rel != 'web' and not rel.startswith('web/'):
                want.append(folder + '/ZigmonGateway/' + rel + '/')
    have = [n for n in names if n.startswith(folder + '/')]
    assert sorted(have) == sorted(want), (folder, sorted(set(have) ^ set(want))[:5])
    for f in files:
        if f.startswith('web/'):
            assert z.read('web-sources/' + f[4:]) == open(os.path.join(sys.argv[2], f), 'rb').read(), f
            continue
        if f != 'gw_config.h':
            assert z.read(folder + '/ZigmonGateway/' + f) == open(os.path.join(sys.argv[2], f), 'rb').read(), (folder, f)
    g = z.read(folder + '/ZigmonGateway/gw_config.h')
    active = [l.strip() for l in g.decode().splitlines() if l.startswith('#define GW_BOARD ')]
    assert active == ([] if define is None else ['#define GW_BOARD %s   // this folder\'s board (the source package)' % define]), (folder, active)
    if define is None:
        assert g == cfg
    txt = z.read(folder + '/ARDUINO-IDE.txt').decode()
    if chip == 'rp2350':   # (Pico) arduino-pico's Tools menu: no partition scheme, the flash split instead
        assert ide['board'] in txt and 'Flash Size:' in txt and 'Operating System:' in txt and 'ZigmonPico' in txt, txt
        continue
    assert ide['board'] in txt and 'Partition Scheme:' in txt and folder + '/ZigmonGateway/ZigmonGateway.ino' in txt, txt
    # (5.62) the sketch's own partition table (2 x 6 MB app slots), next to the .ino where core 3.x looks for it
    assert z.read(folder + '/ZigmonGateway/partitions.csv') == open(os.path.join(sys.argv[2], 'partitions.csv'), 'rb').read()
assert 'ESP32C5 Dev Module' in z.read('Waveshare-ESP32-C5-WIFI6-KIT/ARDUINO-IDE.txt').decode()
for folder in folders:
    assert folder + '/' in z.read('README.txt').decode()
# a changed file in one folder is found
import shutil, tempfile
t = tempfile.mkdtemp()
bad = os.path.join(t, 'bad.zip')
with zipfile.ZipFile(sys.argv[3]) as zi, zipfile.ZipFile(bad, 'w') as zo:
    for n in zi.namelist():
        data = zi.read(n)
        if n == 'ESP32-C5-N16R8/ZigmonGateway/core_board.cpp':
            data += b'// x'
        zo.writestr(zi.getinfo(n), data)
assert d.zip_problems(bad, sys.argv[2]), 'a changed file is not found'
shutil.rmtree(t)
print('the source zip: README.txt and %d board folders, each the sketch\'s %d files with its board set' % (len(folders), len(files)))
PY
"$out/unit"
# (1.1.0) The BLE sensor formats and the presence logic, against advertisement byte vectors.
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_ble.cpp" "$sketch/ble_adv.cpp" "$sketch/blesense_parse.cpp" "$sketch/blepresence_logic.cpp" \
  "$sketch/core_aesccm.cpp" "$sketch/core_bleduty.cpp" -o "$out/ble"
"$out/ble"
# (Pico) the Bluetooth remote's GATT database on the Pico 2 W: its exact size, and BTstack's own att_db_util.c building
# it (BTSTACK_SRC, default arduino-pico's copy in the Pico build's cache; without it the counted size only)
echo
bt="${BTSTACK_SRC:-$(ls -d "${ZIGMON_PICO_CACHE:-$HOME/.cache/zigmon-fw-pico}"/data/packages/rp2040/hardware/rp2040/*/pico-sdk/lib/btstack/src 2>/dev/null | sort -V | tail -n 1)}"
if [ -n "$bt" ] && [ -f "$bt/ble/att_db_util.c" ]; then
  mkdir -p "$out/btcfg"
  printf '#pragma once\n#define MAX_ATT_DB_SIZE 512\n#define ENABLE_BLE\n' > "$out/btcfg/btstack_config.h"
  "${CC:-gcc}" -O1 -c -I"$out/btcfg" -I"$bt" -I"$bt/ble" "$bt/ble/att_db_util.c" -o "$out/att_db_util.o"
  "${CC:-gcc}" -O1 -c -I"$out/btcfg" -I"$bt" "$bt/btstack_util.c" -o "$out/btstack_util.o"
  "$CXX" -std=gnu++17 -O1 $WARN -Werror -g -DWITH_BTSTACK -I"$out/btcfg" -I"$bt" "$here/test_pico_hiddb.cpp" \
    "$out/att_db_util.o" "$out/btstack_util.o" -o "$out/pico_hiddb"
else
  "$CXX" -std=gnu++17 -O1 $WARN -Werror -g "$here/test_pico_hiddb.cpp" -o "$out/pico_hiddb"
fi
"$out/pico_hiddb"
# (1.4.0) Tuya BLE locks: MD5, AES-CBC, the frames, a connection played against vectors from the Tuya lock kit
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_tuyalock.cpp" "$sketch/tuyalock_proto.cpp" "$sketch/core_aesccm.cpp" "$sketch/tuyalock_cloudlogic.cpp" \
  "$here/shim_crypto.cpp" "$sketch/core_crypto_portable.cpp" "$sketch/core_util.cpp" -o "$out/tuyalock"
# (1.6.0) the Bluetooth proxy's protocol (the ESPHome API): framing, login, slots, advertisements
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_bleproxy.cpp" "$sketch/bleproxy_api.cpp" -o "$out/bleproxy"
"$out/bleproxy"
# (1.5.0) the EFR32 radio's submodules: Zigbee frames and the Zigbee monitor
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_zbmon.cpp" "$sketch/zb_frame.cpp" "$sketch/zbmon_logic.cpp" -o "$out/zbmon"
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_rfguard.cpp" "$sketch/rfguard_logic.cpp" -o "$out/rfguard"
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_gp.cpp" "$sketch/gp_logic.cpp" "$sketch/zb_frame.cpp" "$sketch/core_aesccm.cpp" -o "$out/gp"
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_radiohist.cpp" "$sketch/radiohist_logic.cpp" -o "$out/radiohist"
"$out/radiohist"
"$out/gp"
"$out/rfguard"
"$out/zbmon"
"$out/tuyalock"
# (1.3.0) the Wi-Fi mode (Off / Client / Sniffer and its safety rules) and the Wi-Fi sniffer: 802.11 frames, the
# OUI table, air time, the tables, the hop scheduler, the alert detectors, presence by Wi-Fi, the queue, the pcap writer
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_wifisniff.cpp" "$sketch/core_wifisniff.cpp" "$sketch/core_wifisniffdb.cpp" "$sketch/core_wifijam.cpp" "$sketch/core_wifiown.cpp" "$sketch/core_wifipcap.cpp" \
  "$sketch/core_wifimode.cpp" "$sketch/core_ethlogic.cpp" "$sketch/core_netcfg.cpp" "$sketch/core_util.cpp" \
  "$sketch/core_bleduty.cpp" -o "$out/wifisniff"
"$out/wifisniff"
# (1.11.0, PROTOCOL.md 23) the Bluetooth sniffer: what an advertisement is (AirTag, Find My, iBeacon, Eddystone, Fast Pair,
# Swift Pair, SmartTag, Tile, MiBeacon, BTHome, Shelly...), the address kinds, the table, the detectors (a tracker
# following, popup spam, an advertising flood, impersonation of a name ZIGMon knows), the hold, the rate limit, the
# history, the pcap writer (link type 251); ble_known's name check; (PROTOCOL.md 23.7) the device sheet's decoders (every
# sensor format, Ruuvi, Inkbird, Eddystone, iBeacon, the AD structures) and decryption only with the key set here
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_blesniff.cpp" "$sketch/core_blesniffdb.cpp" "$sketch/ble_adv.cpp" "$sketch/ble_known.cpp" "$sketch/ble_decode.cpp" \
  "$sketch/ble_ident.cpp" "$sketch/blesense_parse.cpp" "$sketch/blepresence_logic.cpp" "$sketch/core_aesccm.cpp" -o "$out/blesniff"
# (PROTOCOL.md 23.7) the device sheet's JSON, as the test wrote it for each kind of device: valid JSON, no key in it
"$out/blesniff" "$out/blesniff_detail.json"
python3 - "$out/blesniff_detail.json" <<'PY'
import json, sys
docs = json.load(open(sys.argv[1]))
assert isinstance(docs, list) and len(docs) >= 8, 'the device sheets the test wrote: %r' % len(docs)
for d in docs:
    assert isinstance(d.get('decoded'), dict) and 'adv' in d['decoded'], d
print('the device sheet JSON: %d documents, all valid' % len(docs))
PY
# (EFR32) the second radio: both sides of PROTOCOL.md 14, the bootloader, the spectrum, the backend
echo
for f in zr_app zr_ext zr_frame zr_pins; do
  "${CC:-gcc}" -std=c11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror $SAN -c "$here/../../efr32/src/$f.c" -o "$out/efr_$f.o"
done
"${CC:-gcc}" -std=c11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror $SAN -c "$here/../../efr32/tests/host_hal.c" -o "$out/efr_host_hal.o"
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -DESP_TESTS_DIR="\"$here\"" \
  "$here/test_efr32.cpp" "$sketch/efr_link.cpp" "$sketch/efr_boot.cpp" "$sketch/efr_spectrum.cpp" "$sketch/lr_radio.cpp" \
  "$sketch/lr_proto.cpp" "$sketch/lr_model.cpp" "$sketch/lr_ble.cpp" "$sketch/lr_diag.cpp" "$sketch/core_util.cpp" "$sketch/core_pins.cpp" \
  "$sketch/led_logic.cpp" "$sketch/core_board.cpp" "$sketch/efr_update.cpp" "$sketch/core_ghlogic.cpp" "$sketch/core_otalogic.cpp" \
  "$sketch/core_ed25519.cpp" "$out"/efr_*.o -o "$out/efr32"
# (1.3.0) the radio firmware from GitHub: a firmware.json with radio_builds signed by a throwaway key (OpenSSL, as
# tools/make-release.sh signs with the release key), for test_efr32's testGithubRadio
rm -rf "$out/radio_gh"
mkdir -p "$out/radio_gh"
python3 - "$out/radio_gh" "$here/../../efr32/dist" <<'PY'
import glob, hashlib, json, os, subprocess, sys
out, dist = sys.argv[1], sys.argv[2]
gbl = sorted(glob.glob(os.path.join(dist, 'zigmon-radio-*.gbl')))[-1]
img = open(gbl, 'rb').read()
open(os.path.join(out, 'radio.gbl'), 'wb').write(img)
ver = os.path.basename(gbl)[len('zigmon-radio-'):-len('.gbl')]
key = os.path.join(out, 'k.pem')
subprocess.check_call(['openssl', 'genpkey', '-algorithm', 'ed25519', '-out', key], stdout=subprocess.DEVNULL)
der = subprocess.check_output(['openssl', 'pkey', '-in', key, '-pubout', '-outform', 'DER'])
open(os.path.join(out, 'pub.hex'), 'w').write(der[-32:].hex())
def signed(name, radio):
    m = {'product': 'ZIGMon Gateway', 'name': 'ZigmonGateway', 'version': '1.3.0', 'proto': 1,
         'builds': [{'file': 'ZigmonGateway-1.3.0-esp32s3.bin', 'size': 2000000, 'sha256': '0' * 64, 'chip': 'esp32s3',
                     'board': 'generic', 'build': 1795959098}], 'radio_builds': radio, 'sources_sha256': '1' * 64}
    p = os.path.join(out, name)
    open(p, 'w').write(json.dumps(m, indent=1) + '\n')
    subprocess.check_call(['openssl', 'pkeyutl', '-sign', '-inkey', key, '-rawin', '-in', p, '-out', p + '.sig'])
one = lambda t, b: {'target': t, 'board': b, 'product': 'ZIGMon radio', 'file': 'zigmon-radio-%s.gbl' % ver, 'version': ver,
                    'size': len(img), 'sha256': hashlib.sha256(img).hexdigest(), 'sources_sha256': '2' * 64}
signed('firmware.json', [one('efr32mg26', 'slzb-06mg26u')])
signed('other.json', [one('efr32mg21', 'slzb-07')])
PY
EFR_GH_DIR="$out/radio_gh" "$out/efr32"
make -s -C "$here/../../efr32" test B="$out/efr32fw" HOSTCC="${CC:-gcc}"
# (1.3.0) no task deletes itself while it holds a lock (the SLZB froze after "Check GitHub" on the EFR32 page)
python3 "$here/locklint.py" --selftest
python3 "$here/locklint.py" "$sketch"
python3 "$here/../../test/mockefr32.py" --selftest "$out/efr32"
# (1.8.0) the TI CC2652P: its ROM bootloader against a simulated one, images (esp32/dist's Z-Stack builds), Z-Stack MT, modes
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_ti.cpp" "$sketch/ti_proto.cpp" "$sketch/ti_bsl.cpp" -o "$out/ti"
"$out/ti" $(ls "$here"/../dist/CC1352P2_CC2652P_*.bin 2>/dev/null)
# (radio modes, PROTOCOL.md 14.8) the modes, the detection of a coordinator / RCP / router, the TCP bridge's pump
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -DESP_TESTS_DIR="\"$here\"" \
  "$here/test_efr32modes.cpp" "$sketch/efr_modes.cpp" "$sketch/efr_router.cpp" "$sketch/efr_bridge.cpp" "$sketch/efr_boot.cpp" "$sketch/efr_update.cpp" \
  "$sketch/core_ghlogic.cpp" "$sketch/core_otalogic.cpp" "$sketch/core_ed25519.cpp" "$sketch/core_board.cpp" "$sketch/core_util.cpp" \
  "$sketch/led_logic.cpp" -o "$out/efr32modes"
"$out/efr32modes"
python3 "$here/../../test/mockefr32.py" --modes-selftest "$out/efr32modes"
# (1.1.1) what a BLE device is: names, makers, iBeacon/Eddystone/Apple/Microsoft/Google/... kinds
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_bleident.cpp" "$sketch/ble_ident.cpp" "$sketch/ble_adv.cpp" "$sketch/blesense_parse.cpp" "$sketch/blepresence_logic.cpp" \
  "$sketch/core_aesccm.cpp" -o "$out/bleident"
"$out/bleident"
# (PROTOCOL.md 11.11) what ZIGMon already has: EUI-64 <-> MAC-48, Wi-Fi + 2 = Bluetooth, the list, its cap, the lookup
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_known.cpp" "$sketch/ble_known.cpp" -o "$out/known"
"$out/known"
# (1.3.3, PROTOCOL.md 10.2 / 14.7 / 14.8) ZIGMon's answer to an install request asked on the gateway's page: the banner's
# states (waiting, not answered, refused with its reason, waiting for an administrator, queued, sending, failed)
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_reqanswer.cpp" "$sketch/core_reqanswer.cpp" -o "$out/reqanswer"
"$out/reqanswer"
# (PROTOCOL.md 19) the BLE HID remote: the report map (a small descriptor parser), the keys and their usages, the
# reports, text on a US layout, the hosts (3, forget, the preferred one, NimBLE's bonds), the BLE role scheduling
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_blehid.cpp" "$sketch/hid_report.cpp" "$sketch/hid_bonds.cpp" \
  "$sketch/hid_sched.cpp" "$sketch/core_bleduty.cpp" -o "$out/blehid"
"$out/blehid"

# (1.3.0, RAM) the internal-RAM watch: thresholds, what a start takes and the reserve, the lowest point, hour
# minima and a slow decline, the banner; core_mem's objects in PSRAM - and the sketch keeps big tables out of .bss
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_memwatch.cpp" "$sketch/core_memwatch.cpp" "$sketch/core_mem.cpp" \
  -o "$out/memwatch"
"$out/memwatch"
python3 "$here/../../test/review562_esp32_ram.py" --source-only

# (Pico) the boot crumbs and rescue mode: where a start stopped, two in a row at the same stage skip it and what needs it
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN "$here/test_boot.cpp" "$sketch/boot_logic.cpp" -o "$out/boot"
"$out/boot"

# (PROTOCOL.md 11.12) the web console: its rules (webinit, password and secret dumps refused, a typed word before a
# restart or an erasure, the factory reset's password), the bounded capture freed after each command, private keys
# withheld, the gate (session, CSRF, rate) and the log line without content
echo
# (the hand-off between the HTTPS task and the loop task in two threads: a line run, one waiting for a result, one
# past the time limit, 409, a loop task that never takes it - told apart, with the module it was busy in - and out of
# memory with the size)
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN -pthread "$here/test_console.cpp" "$sketch/core_console.cpp" "$sketch/core_cliline.cpp" \
  "$sketch/core_mem.cpp" "$sketch/core_util.cpp" -o "$out/console"
"$out/console"
# ... and its wiring: one dispatcher (the serial console's, in the loop task), nothing logged but "a command ran",
# the capture freed before the answer is sent, nothing allocated or running while the console is not used
python3 - "$sketch" <<'PY'
import re, sys
from pathlib import Path
sk = Path(sys.argv[1])
api = (sk / 'api_console.cpp').read_text()
web = (sk / 'api_web.cpp').read_text()
cli = (sk / 'core_cli.cpp').read_text()
zig = (sk / 'api_zigmon.cpp').read_text()
logs = re.findall(r'\bLOG[EWID]\s*\(([^;]*)\);', api)
assert logs == ['console::LOG_TAG, console::LOG_FMT, "admin"'], 'api_console.cpp may log only "a command ran": %r' % logs
web_part = cli[cli.index('// ---- (web console, PROTOCOL.md 11.12) one line'):cli.index('void commandsJson')]
assert not re.search(r'\bLOG[EWID]\s*\(', web_part), 'the web console\'s job logs something'
assert 'cli::webRun(run.line' in api and 'run(line);' in web_part, 'the line runs through the serial console\'s dispatcher'
# (1.3.4) webRun answers 200 for a line that ran: only another status is a failure (1.3.3's `if (st)` failed them all)
runf = api[api.index('void consoleRun('):]
assert re.search(r'if \(st != 200\) \{ fail\(', runf) and not re.search(r'if \(st\) \{', runf), 'consoleRun takes 200 (a line that ran) for a failure'
assert re.search(r'return 200;\s*\}\s*\n\s*bool pending\(\)', (sk / 'core_console.cpp').read_text()), 'submit answers 200 for a line that ran'
assert re.search(r'o\.cap\.end\(\);[^\n]*\n(?:.*\n){0,2}\s*serializeJson\(d, r\.body\)', api), 'the capture is freed before the answer goes out'
assert re.search(r'Guard g;[\s\S]*consoleLater = consolePrepare\([\s\S]*\n  \}\n  if \(consoleLater\) consoleRun\(con, r\);', web), \
    'consolePrepare with the gateway lock, consoleRun after it is released'
assert '"/zigmon/v1/console"' in zig and 'https::error(r, 403' in zig[zig.index('"/zigmon/v1/console"'):][:200], 'ZIGMon\'s API: no console'
for f in ('core_cli.cpp', 'core_eth.cpp', 'core_board_hw.cpp'):
    t = (sk / f).read_text()
    assert not re.search(r'Serial\.(print|printf|println)\b', t), f + ': a command prints to Serial, not cli::out()'
gh = (sk / 'core_ghupdate.cpp').read_text()
c = gh[gh.index('void cliCommand('):]
assert not re.search(r'Serial\.(print|printf|println)\b', c), 'fw github prints to Serial'
assert 'cliCommand(O(), argc, argv)' in cli and 'cliHelp(O())' in cli, 'the modules print to the console\'s output'
# nothing resident: the job and its buffer are allocated per command; no task, timer or static buffer of its own
con = (sk / 'core_console.cpp').read_text()
ho = con[con.index('// ---- the hand-off'):con.index('// ---- the rate limit and the gate')]
assert 'console::submit(line' in web_part and 'bigNew<Job>()' in ho and 'freeJob(j)' in ho and 'OUT_CAP]' not in cli + api
assert not re.search(r'xTaskCreate|esp_timer_create|xTimerCreate', web_part + api + ho), 'the web console has a task or a timer'
assert 'if (!console::pending()) return;' in web_part, 'the loop task: one pointer read while the console is unused'
# (1.3.2's 503) a serial prompt waiting for typed input must not hold a web line back: webStep takes the line whatever
# the serial console's mode, and a web line that asks for a secret leaves the serial prompt as it was
step = web_part[web_part.index('void webStep()'):web_part.index('const char* loopTaskState()')]
assert 'g_mode' not in step, 'webStep holds a web line back while the serial console waits for typed input'
ask = cli[cli.index('void askSecret('):]
ask = ask[:ask.index('\n}')]
assert re.search(r'if \(g_web\) \{\s*g_webAsked = true;\s*return;', ask), 'a web line takes the serial prompt over'
# every 503 says why (out of memory with the size, or what the loop task was busy in); the generic text is gone
assert 'busy (or low on memory)' not in api and 'o.error' in api
ino = (sk / 'ZigmonGateway.ino').read_text()
reg = (sk / 'core_registry.cpp').read_text()
assert 'console::loopStage(g_mods[i]->id())' in reg and ino.count('loopStage("') >= 10, 'loop() names its steps'
# reboot and factory-reset answer first (deferred), webinit / password never run over the web
assert re.search(r'if \(g_web\) \{[^}]*defer\(Deferred::Reboot', cli) and re.search(r'if \(g_web\) \{[\s\S]{0,300}defer\(Deferred::FactoryReset', cli)
assert 'g_web && (strcmp(c, "password") == 0 || strcmp(c, "webinit") == 0)' in cli
print('the web console: one dispatcher, no content logged, the capture freed, nothing resident')
PY

echo
echo "== syntax check of the whole sketch against tests/stubs"
fails=0
# Each target the firmware supports gets its own pass, so per-target #ifs are exercised.
check() {  # check <label> <extra defines...>
  local label="$1"; shift
  for f in "$sketch"/*.cpp "$sketch"/ZigmonGateway.ino; do
    if ! "$CXX" -std=gnu++17 -fsyntax-only $WARN -Werror "$@" \
        ${STUBS_FIRST:+-I"$STUBS_FIRST"} -I"$here/stubs" -I"$sketch" -x c++ -include Arduino.h "$f" 2>"$out/syntax.log"; then
      echo "FAIL [$label] $(basename "$f")"
      cat "$out/syntax.log"
      fails=$((fails + 1))
    fi
  done
  echo "  $label: checked $(ls "$sketch"/*.cpp | wc -l) .cpp files + the .ino"
}
base="-DESP_PLATFORM -DARDUINO=10819 -DARDUINO_ARCH_ESP32"
for target in ${TARGETS:-ESP32S3 ESP32 ESP32C3 ESP32C5}; do
  check "$target" $base -DCONFIG_IDF_TARGET_${target}=1
done
# The optional builds: no async long poll (IDF < 5.1), no cloud import.
check "ESP32S3, GW_HTTPD_ASYNC=0" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_HTTPD_ASYNC=0
check "ESP32S3, GW_YEELOCK_CLOUD=0" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_YEELOCK_CLOUD=0
# (1.0.2) A core whose mbedTLS has no MBEDTLS_PLATFORM_MEMORY, and no PSRAM task stacks: the
# memory fallbacks (internal mbedTLS, a task per network job) must build too.
check "ESP32S3, no mbedTLS platform memory, no PSRAM stacks" $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
  -DSTUB_NO_MBEDTLS_PLATFORM_MEMORY=1 -DSTUB_NO_PSRAM_STACKS=1
# (1.0.3) A core whose bootloader has ESP-IDF's app rollback (else the NVS-flag fallback is built).
check "ESP32S3, bootloader app rollback" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DCONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=1
# (1.1.0) Without the IR / 433 MHz libraries (GW_WITH_IR / GW_WITH_RF433 0), and with ESP32 defined
# as the Arduino build defines it (IRrecv's constructor then takes the timer number).
check "ESP32S3, without IRremoteESP8266 and rc-switch" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_WITH_IR=0 -DGW_WITH_RF433=0
# (1.2.0) without RF24 (the Light remotes module then has its BLE backend only), and without the module
check "ESP32S3, without RF24" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_WITH_RF24=0
check "ESP32S3, without the Light remotes module" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_WITH_LIGHTREMOTE=0
# (PROTOCOL.md 19) without the Bluetooth remote (GW_WITH_BLEHID 0: NimBLE's GATT server left out)
check "ESP32S3, without the Bluetooth remote" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_WITH_BLEHID=0
STUBS_FIRST="$here/stubs-nimble2" check "ESP32S3, NimBLE-Arduino 2.x, without RF24" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_WITH_RF24=0
check "ESP32S3, ESP32 defined" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DESP32=1
# The status LED on Arduino core 2.x / 3.0 (neopixelWrite), and a board that names its LED.
check "ESP32S3, core 2.x (neopixelWrite)" $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
  -DESP_ARDUINO_VERSION_MAJOR=2 -DESP_ARDUINO_VERSION_MINOR=0
check "ESP32C3, RGB_BUILTIN" $base -DCONFIG_IDF_TARGET_ESP32C3=1 -DSOC_GPIO_PIN_COUNT=22 -DRGB_BUILTIN=30
# (Ethernet) the SLZB-06Mg26U profile (W5500, the EFR32 kept in reset, no free GPIO header), a core
# without the W5500 driver, and a build without Ethernet
check "ESP32S3, GW_BOARD_SLZB06MG26U" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_BOARD=GW_BOARD_SLZB06MG26U
check "ESP32S3, GW_BOARD_SLZB06MG26U, NimBLE 2.x, ESP32 defined" $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
  -DGW_BOARD=GW_BOARD_SLZB06MG26U -DESP32=1 -I"$here/stubs-nimble2"
check "ESP32S3, a core without the W5500 driver" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DSTUB_NO_ETH=1
check "ESP32S3, GW_BOARD_SLZB06MG26U, GW_WITH_ETH=0" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_BOARD=GW_BOARD_SLZB06MG26U -DGW_WITH_ETH=0
# (EFR32) the SLZB-06Mg26U without the EFR32 module, and with it but without RF24 (the EFR32 is the 2.4 GHz radio)
check "ESP32S3, GW_BOARD_SLZB06MG26U, GW_WITH_EFR32=0" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_BOARD=GW_BOARD_SLZB06MG26U -DGW_WITH_EFR32=0
STUBS_FIRST="$here/stubs-nimble2" check "ESP32S3, GW_BOARD_SLZB06MG26U, NimBLE 2.x, without RF24" $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
  -DGW_BOARD=GW_BOARD_SLZB06MG26U -DGW_WITH_RF24=0
# (1.8.0) the SLZB-06U profile (the same board, a TI CC2652P: core_ti, the tiradio module), and without it
check "ESP32S3, GW_BOARD_SLZB06U" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_BOARD=GW_BOARD_SLZB06U
check "ESP32S3, GW_BOARD_SLZB06U, GW_WITH_TI=0" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_BOARD=GW_BOARD_SLZB06U -DGW_WITH_TI=0
# (1.12.0) Bluetooth Classic audio (Bluedroid) on a classic ESP32, no NimBLE: no board sets it since 1.13.0, kept compiling
check "ESP32, GW_WITH_BT_CLASSIC=1, GW_WITH_NIMBLE=0" $base -DCONFIG_IDF_TARGET_ESP32=1 -DGW_WITH_BT_CLASSIC=1 -DGW_WITH_NIMBLE=0
check "ESP32S3, GW_WITH_AUDIO=0" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_WITH_AUDIO=0
# (1.7.0) the Waveshare ESP32-C5-WIFI6-KIT profile (its WS2812B on 27, the battery on 6)
check "ESP32C5, GW_BOARD_WS_C5KIT" $base -DCONFIG_IDF_TARGET_ESP32C5=1 -DSOC_GPIO_PIN_COUNT=29 -DPIN_RGB_LED=27 -DGW_BOARD=GW_BOARD_WS_C5KIT
# (Pi) the Raspberry Pi Zero 2 W's Linux build: no ESP_PLATFORM (esp32/linux/build.sh links it: test/review593_pizero.py)
check "Linux, GW_BOARD_RPIZERO2W" -DARDUINO=10819 -DARDUINO_ARCH_ESP32 -DGW_BOARD=GW_BOARD_RPIZERO2W -I"$here/../linux/include"
# ... and GW_WITH_EFR32 is refused on a board without an EFR32
if echo '#include "core_board.h"' | "$CXX" -std=gnu++17 -fsyntax-only $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
    -DGW_WITH_EFR32=1 -I"$here/stubs" -I"$sketch" -x c++ - 2>/dev/null; then
  echo "FAIL GW_WITH_EFR32 builds on the generic board"; fails=$((fails + 1))
else
  echo "  GW_WITH_EFR32 refuses a board without an EFR32"
fi
# ... (1.9.0) the ZIGMon radio client on the SLZB-06U needs the tiradio module (it hands the CC2652P over)
if echo '#include "core_board.h"' | "$CXX" -std=gnu++17 -fsyntax-only $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
    -DGW_BOARD=GW_BOARD_SLZB06U -DGW_WITH_TI=0 -DGW_WITH_EFR32=1 -I"$here/stubs" -I"$sketch" -x c++ - 2>/dev/null; then
  echo "FAIL GW_WITH_EFR32 builds on the SLZB-06U without GW_WITH_TI"; fails=$((fails + 1))
else
  echo "  GW_WITH_EFR32 on the SLZB-06U refuses a build without GW_WITH_TI"
fi
# ... and GW_WITH_TI is refused on a board without a CC2652P (1.8.0)
if echo '#include "core_board.h"' | "$CXX" -std=gnu++17 -fsyntax-only $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
    -DGW_BOARD=GW_BOARD_SLZB06MG26U -DGW_WITH_TI=1 -I"$here/stubs" -I"$sketch" -x c++ - 2>/dev/null; then
  echo "FAIL GW_WITH_TI builds on the SLZB-06Mg26U"; fails=$((fails + 1))
else
  echo "  GW_WITH_TI refuses a board without a CC2652P"
fi
# ... and the SLZB-06Mg26U profile refuses another chip
if echo '#include "core_board.h"' | "$CXX" -std=gnu++17 -fsyntax-only $base -DCONFIG_IDF_TARGET_ESP32=1 \
    -DGW_BOARD=GW_BOARD_SLZB06MG26U -I"$here/stubs" -I"$sketch" -x c++ - 2>/dev/null; then
  echo "FAIL GW_BOARD_SLZB06MG26U builds for a classic ESP32"; fails=$((fails + 1))
else
  echo "  GW_BOARD_SLZB06MG26U refuses a chip other than the ESP32-S3"
fi
# (1.10.0) a GitHub update hands the OTA writer 16 KB at a time (GW_OTA_CHUNK), not 4 KB
if ! grep -qE '^#define GW_GH_PIECE GW_OTA_CHUNK' "$sketch/core_ghupdate.cpp"; then
  echo "FAIL a GitHub update writes the flash in pieces smaller than GW_OTA_CHUNK"; fails=$((fails + 1))
fi
# NimBLE-Arduino 2.x (what the Library Manager installs today) as well as 1.4
STUBS_FIRST="$here/stubs-nimble2" check "ESP32S3, NimBLE-Arduino 2.x" $base -DCONFIG_IDF_TARGET_ESP32S3=1
STUBS_FIRST="$here/stubs-nimble2" check "ESP32, NimBLE-Arduino 2.x" $base -DCONFIG_IDF_TARGET_ESP32=1
# The module example in README.md ("Writing a new module") must compile too.
python3 - "$here/../README.md" "$out/mod_example.cpp" <<'PY'
import re, sys
s = open(sys.argv[1]).read()
open(sys.argv[2], 'w').write(re.search(r'```cpp\n(.*?)```', s, re.S).group(1))
PY
if ! "$CXX" -std=gnu++17 -fsyntax-only $WARN -Werror $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
    -I"$here/stubs" -I"$sketch" -x c++ -include Arduino.h "$out/mod_example.cpp" 2>"$out/syntax.log"; then
  echo "FAIL README module example"; cat "$out/syntax.log"; fails=$((fails + 1))
else
  echo "  README.md module example compiles"
fi
if [ "$fails" -ne 0 ]; then
  echo "$fails syntax failure(s)"
  exit 1
fi
echo "syntax OK"

echo
echo "== web UI: web_assets.h matches web/, and the served JavaScript parses"
python3 "$here/../../tools/esp32-embed-web.py" --check
rm -rf "$out/web"
python3 "$here/unpack_assets.py" "$out/web" >/dev/null
# (1.0.2) index.html carries the script inline: take it out, check its hash is the CSP's, parse it.
python3 - "$out/web/index.html" "$here/../ZigmonGateway/web_assets.h" "$out/web/app.js" <<'PY'
import base64, hashlib, re, sys
html = open(sys.argv[1], encoding='utf-8').read()
scripts = re.findall(r'<script>(.*?)</script>', html, re.S)
assert len(scripts) == 1, 'want exactly one inline script, found %d' % len(scripts)
assert '<script src' not in html and 'href="/app.css"' not in html, 'the page still loads app.css/app.js'
h = base64.b64encode(hashlib.sha256(scripts[0].encode()).digest()).decode()
csp = re.search(r'#define WEB_INDEX_CSP "(.*)"', open(sys.argv[2]).read()).group(1)
assert "'sha256-%s'" % h in csp, 'the CSP hash does not match the inline script'
open(sys.argv[3], 'w', encoding='utf-8').write(scripts[0])
print('index.html: one inline script, its SHA-256 is in WEB_INDEX_CSP')
PY
if command -v node >/dev/null; then node --check "$out/web/app.js" && echo "app.js (as served, inline) parses"; else echo "node not found: skipped"; fi

# (1.11.2) a module whose code changed has a new version (tools/module_versions.py)
python3 "$here/../../tools/module_versions.py" check
