#!/usr/bin/env bash
# ZIGMon ESP32 Gateway: native checks of the firmware.
#
#  1. Unit tests of the portable parts (Yeelock packets, request signing and verification,
#     the pairing proof, PBKDF2, the CLI tokenizer and line editor, the replay ring, the
#     event ring, sessions/lockout), built with g++ against a vendored SHA-256/SHA-1
#     (tests/vendor/mini_sha.h) instead of mbedTLS. They assert PROTOCOL.md section 7.
#     (1.1.0) tests/test_ble.cpp: the BLE sensor formats and the presence logic.
#     (1.1.1) tests/test_storage.cpp: the flash partitions (core_partlogic); tests/test_bleident.cpp:
#     what a BLE device is (ble_ident).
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
  "$here/test_main.cpp" "$here/shim_crypto.cpp" "$out/led_hw_new.o" "$out/led_hw_old.o" "$sketch/led_logic.cpp" \
  "$sketch/core_util.cpp" "$sketch/core_netcfg.cpp" "$sketch/core_crypto_portable.cpp" "$sketch/core_proto.cpp" \
  "$sketch/core_eventring.cpp" "$sketch/core_mem.cpp" "$sketch/core_cliline.cpp" \
  "$sketch/core_authlogic.cpp" "$sketch/yeelock_proto.cpp" "$sketch/yeelock_codes.cpp" \
  "$sketch/core_otalogic.cpp" "$sketch/core_cfgschema.cpp" "$sketch/yeelock_fast.cpp" \
  -o "$out/unit"
# (1.1.0) the ir and rf433 modules' portable parts: code storage, climate, the 433 MHz logic, pins
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_irrf.cpp" "$sketch/irrf_codes.cpp" "$sketch/irrf_logic.cpp" "$sketch/core_pins.cpp" \
  "$sketch/led_logic.cpp" "$sketch/core_util.cpp" -o "$out/unit_irrf"
"$out/unit_irrf"
# (1.2.0) the Light remotes module's portable parts: Mi-Light / PL1167 frames, the sniffer, BLE lamps,
# the assumed light state, the records, the shared SPI pins
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_lightremote.cpp" "$sketch/lr_proto.cpp" "$sketch/lr_model.cpp" "$sketch/lr_ble.cpp" \
  "$sketch/core_pins.cpp" "$sketch/led_logic.cpp" "$sketch/core_util.cpp" -o "$out/unit_lr"
"$out/unit_lr"
# (1.1.0) updates from GitHub: Ed25519 against OpenSSL's signatures, firmware.json, the URL, versions
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_ghupdate.cpp" "$sketch/core_ed25519.cpp" "$sketch/core_ghlogic.cpp" "$sketch/core_otalogic.cpp" \
  "$sketch/core_util.cpp" -o "$out/unit_gh"
"$out/unit_gh"
# (1.1.1) the flash partitions: names, the app image's size from its headers (also the released one's)
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_storage.cpp" "$sketch/core_partlogic.cpp" -o "$out/unit_storage"
"$out/unit_storage" "$here"/../dist/ZigmonGateway-*-esp32s3.bin
# ... the released build has USB CDC On Boot disabled (the CLI stays on the UART port)
python3 - "$here/../../tools/build-firmware.sh" "$here/../dist/firmware.json" <<'PY'
import json, os, sys
src = open(sys.argv[1]).read()
assert 'CDCOnBoot=default' in src and 'CDCOnBoot=cdc' not in src, 'the release build must have USB CDC On Boot disabled'
if os.path.exists(sys.argv[2]):
    for b in json.load(open(sys.argv[2]))['builds']:
        assert 'CDCOnBoot=default' in json.dumps(b) and '"Enabled"' not in json.dumps(b), 'esp32/dist was built with USB CDC On Boot enabled'
print('the release build has USB CDC On Boot disabled')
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
# ... and the Arduino IDE source package holds the folder ZigmonGateway/ with exactly the sketch's files
python3 - "$here/../../tools" "$sketch" "$out/src.zip" <<'PY'
import os, sys, zipfile
sys.path.insert(0, sys.argv[1])
import esp32_fw_dist as d
d.make_src_zip(sys.argv[2], sys.argv[3])
names = zipfile.ZipFile(sys.argv[3]).namelist()
want = ['ZigmonGateway/'] + ['ZigmonGateway/' + f for f in d.sketch_files(sys.argv[2])]
for root, dirs, _f in os.walk(sys.argv[2]):
    for x in dirs:
        want.append('ZigmonGateway/' + os.path.relpath(os.path.join(root, x), sys.argv[2]).replace(os.sep, '/') + '/')
assert sorted(names) == sorted(want) == d.expected_zip_names(sys.argv[2]), 'the source zip is not exactly the sketch folder'
assert all(n.startswith('ZigmonGateway/') for n in names) and 'ZigmonGateway/ZigmonGateway.ino' in names
print('the source zip: ZigmonGateway/ and its %d files, nothing else' % (len(names) - names.count('ZigmonGateway/web/') - 1))
PY
"$out/unit"
# (1.1.0) The BLE sensor formats and the presence logic, against advertisement byte vectors.
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_ble.cpp" "$sketch/ble_adv.cpp" "$sketch/blesense_parse.cpp" "$sketch/blepresence_logic.cpp" \
  -o "$out/ble"
"$out/ble"
# (1.1.1) what a BLE device is: names, makers, iBeacon/Eddystone/Apple/Microsoft/Google/... kinds
echo
"$CXX" -std=gnu++17 -O1 $WARN -Werror -g $SAN \
  "$here/test_bleident.cpp" "$sketch/ble_ident.cpp" "$sketch/ble_adv.cpp" "$sketch/blesense_parse.cpp" "$sketch/blepresence_logic.cpp" \
  -o "$out/bleident"
"$out/bleident"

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
for target in ${TARGETS:-ESP32S3 ESP32 ESP32C3}; do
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
STUBS_FIRST="$here/stubs-nimble2" check "ESP32S3, NimBLE-Arduino 2.x, without RF24" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DGW_WITH_RF24=0
check "ESP32S3, ESP32 defined" $base -DCONFIG_IDF_TARGET_ESP32S3=1 -DESP32=1
# The status LED on Arduino core 2.x / 3.0 (neopixelWrite), and a board that names its LED.
check "ESP32S3, core 2.x (neopixelWrite)" $base -DCONFIG_IDF_TARGET_ESP32S3=1 \
  -DESP_ARDUINO_VERSION_MAJOR=2 -DESP_ARDUINO_VERSION_MINOR=0
check "ESP32C3, RGB_BUILTIN" $base -DCONFIG_IDF_TARGET_ESP32C3=1 -DSOC_GPIO_PIN_COUNT=22 -DRGB_BUILTIN=30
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
