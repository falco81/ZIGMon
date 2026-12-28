#!/usr/bin/env bash
# (Pico) Build the gateway for the Raspberry Pi Pico 2 W (RP2350 + CYW43439) on Earle Philhower's arduino-pico core.
#
#   esp32/pico/build.sh            the UF2 (a fresh install: copied to the RP2350 drive) and the OTA .bin in $OUT
#                                  (default: ${TMPDIR:-/tmp}/zigmon-gw-pico)
#
# Needs arduino-cli (ARDUINO_CLI, default the firmware build's), the rp2040:rp2040 core (PICO_CORE_VERSION) and
# ArduinoJson 7 (ARDUINOJSON=<its library folder>). The sketch's own .cpp files are compiled unchanged with
# -DGW_BOARD=GW_BOARD_PICO2W; esp32/pico/ZigmonPico is a library with the ESP-IDF headers the firmware includes, put
# beside Mbed TLS (fetched: the version the ESP32 core ships) in a staged library folder.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
sketch="$here/../ZigmonGateway"
OUT="${OUT:-${TMPDIR:-/tmp}/zigmon-gw-pico}"
JOBS="${JOBS:-2}"
CACHE="${ZIGMON_FW_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/zigmon-fw}"
PCACHE="${ZIGMON_PICO_CACHE:-$CACHE-pico}"
CLI="${ARDUINO_CLI:-$(ls "$CACHE"/bin/arduino-cli-* 2>/dev/null | sort -V | tail -n 1)}"
[ -x "$CLI" ] || { echo "no arduino-cli: ARDUINO_CLI=<path> (tools/build-firmware.sh fetches one)"; exit 1; }
PICO_CORE_VERSION="${PICO_CORE_VERSION:-6.5.0}"
FQBN="rp2040:rp2040:rpipico2w:os=freertos,ipbtstack=ipv4btcble,flash=4194304_1048576,opt=Small,usbstack=picosdk"
MBEDTLS_VER=3.6.7
mkdir -p "$PCACHE"/{data,staging,user} "$OUT"
CFG="$PCACHE/arduino-cli.yaml"
cat > "$CFG" <<YAML
board_manager:
  additional_urls: [https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json]
directories:
  data: $PCACHE/data
  downloads: $PCACHE/staging
  user: $PCACHE/user
updater:
  enable_notification: false
YAML
ac() { "$CLI" --config-file "$CFG" "$@"; }
if [ ! -d "$PCACHE/data/packages/rp2040/hardware/rp2040/$PICO_CORE_VERSION" ]; then
  ac core update-index >/dev/null
  ac core install "rp2040:rp2040@$PICO_CORE_VERSION"
fi
# Mbed TLS: its library and headers inside the platform library (Arduino compiles a library's src/ recursively)
deps="${DEPS:-${TMPDIR:-/tmp}/zigmon-gw-linux-deps}"
mb="$deps/mbedtls-$MBEDTLS_VER"
if [ ! -f "$mb/include/mbedtls/version.h" ]; then
  mkdir -p "$deps"
  curl -sfL -o "$deps/mbedtls.tar.bz2" \
    "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$MBEDTLS_VER/mbedtls-$MBEDTLS_VER.tar.bz2"
  tar xjf "$deps/mbedtls.tar.bz2" -C "$deps"
fi
libs="$OUT/libraries"
rm -rf "$libs" "$OUT/src"
mkdir -p "$libs" "$OUT/src"
python3 -I "$here/stage.py" "$here/ZigmonPico" "$mb" "$libs/ZigmonPico"
AJ="${ARDUINOJSON:-$CACHE/user/libraries/ArduinoJson}"
[ -f "$AJ/src/ArduinoJson.h" ] || { echo "ArduinoJson 7 not found: ARDUINOJSON=<its library folder>"; exit 1; }
cp -r "$AJ" "$libs/ArduinoJson"
cp -r "$sketch" "$OUT/src/ZigmonGateway"
rm -rf "$OUT/src/ZigmonGateway/web"   # the page's sources (web_assets.cpp has it embedded)
DEFS="-DGW_BOARD=GW_BOARD_PICO2W ${EXTRA_DEFS:-}"
nice -n "${NICE:-19}" "$CLI" --config-file "$CFG" compile --fqbn "$FQBN" -j "$JOBS" --warnings default \
  --libraries "$libs" --build-property "compiler.cpp.extra_flags=$DEFS" \
  --build-path "$OUT/build" --output-dir "$OUT/out" "$OUT/src/ZigmonGateway" 2>&1 | tee "$OUT/compile.log" | \
  grep -E "error|Sketch uses|Global variables" | head -n "${MAXERR:-200}"
[ "${PIPESTATUS[0]}" = 0 ] || { echo "the compile failed ($OUT/compile.log)"; exit 1; }
echo "$OUT/out/ZigmonGateway.ino.uf2"
