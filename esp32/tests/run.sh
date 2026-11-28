#!/usr/bin/env bash
# ZIGMon ESP32 Gateway: native checks of the firmware.
#
#  1. Unit tests of the portable parts (Yeelock packets, request signing and verification,
#     the pairing proof, PBKDF2, the CLI tokenizer and line editor, the replay ring, the
#     event ring, sessions/lockout), built with g++ against a vendored SHA-256/SHA-1
#     (tests/vendor/mini_sha.h) instead of mbedTLS. They assert PROTOCOL.md section 7.
#  2. A syntax check (g++ -fsyntax-only) of EVERY .cpp and the .ino of the sketch against the
#     stub headers in tests/stubs/ (Arduino, ESP-IDF, mbedTLS, NimBLE-Arduino 1.4, ArduinoJson
#     7). The stubs mirror the real signatures used, so most API mistakes are caught.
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
  "$sketch/core_util.cpp" "$sketch/core_crypto_portable.cpp" "$sketch/core_proto.cpp" \
  "$sketch/core_eventring.cpp" "$sketch/core_mem.cpp" "$sketch/core_cliline.cpp" \
  "$sketch/core_authlogic.cpp" "$sketch/yeelock_proto.cpp" "$sketch/yeelock_codes.cpp" \
  -o "$out/unit"
"$out/unit"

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
python3 "$here/unpack_assets.py" "$out/web" >/dev/null
if command -v node >/dev/null; then node --check "$out/web/app.js" && echo "app.js (as served) parses"; else echo "node not found: skipped"; fi
