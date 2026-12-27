#!/usr/bin/env bash
# (Pi, 1.15.0) Host tests of the Linux layer alone (esp32/linux/src), without the gateway: so far WiFiClient's state used
# from many threads at once (client_threads.cpp). Needs what esp32/linux/build.sh needs (it builds Mbed TLS first).
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
bash "$here/build.sh" >/dev/null   # Mbed TLS and the include set, as the gateway uses them
arch="$(g++ -dumpmachine)"
deps="${DEPS:-${TMPDIR:-/tmp}/zigmon-gw-linux-deps}"
MB="$deps/mbedtls-3.6.7-$arch"
AJ="${ARDUINOJSON:-/root/.cache/zigmon-fw/user/libraries/ArduinoJson/src}"
out="${TMPDIR:-/tmp}/zigmon-gw-linux-hosttests"
mkdir -p "$out"
DEFS="-DGW_BOARD=GW_BOARD_RPIZERO2W -DARDUINO=10819 -DARDUINO_ARCH_ESP32 -DGW_LINUX=1 -DMBEDTLS_USER_CONFIG_FILE=\"zgw_user_config.h\" \
  -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -DARDUINOJSON_ENABLE_ARDUINO_STREAM=0 -DARDUINOJSON_ENABLE_ARDUINO_PRINT=1 -DARDUINOJSON_ENABLE_PROGMEM=0"
g++ -std=gnu++17 -O1 -g -pthread ${SAN:--fsanitize=address} $DEFS -I"$here/include" -I"$MB/include" -I"$AJ" -I"$here/../ZigmonGateway" \
  -x c++ -include Arduino.h "$here/tests/client_threads.cpp" "$here/src/client.cpp" "$here/src/arduino.cpp" \
  -x none "$MB/libmbedtls.a" "$MB/libmbedx509.a" "$MB/libmbedcrypto.a" -o "$out/client_threads"
"$out/client_threads"
g++ -std=gnu++17 -O1 -g -pthread ${SAN:--fsanitize=address} $DEFS -I"$here/include" -I"$MB/include" -I"$AJ" -I"$here/../ZigmonGateway" \
  -x c++ -include Arduino.h "$here/tests/wifi_ssid.cpp" "$here/src/wifi.cpp" "$here/src/arduino.cpp" -o "$out/wifi_ssid"
"$out/wifi_ssid"
# (1.15.2) the Pirate Audio display's screens from ZIGMon drawn: the new kinds and looks (PSCR_DUMP=dir writes the images)
g++ -std=gnu++17 -O1 -g -pthread ${SAN:--fsanitize=address} $DEFS -I"$here/include" -I"$MB/include" -I"$AJ" -I"$here/../ZigmonGateway" \
  -x c++ -include Arduino.h "$here/tests/pirate_screens_draw.cpp" "$here/../ZigmonGateway/pirate_screens.cpp" \
  "$here/src/pi_gfx.cpp" "$here/src/arduino.cpp" -o "$out/pirate_screens_draw"
"$out/pirate_screens_draw"
echo "linux host tests ok"
