#!/usr/bin/env bash
# (Pi) Build the gateway for Linux: the Raspberry Pi Zero 2 W (aarch64) or this machine (tests).
#
#   esp32/linux/build.sh                 a native binary (x86_64 here) in $OUT (default: ${TMPDIR:-/tmp}/zigmon-gw-linux)
#   CROSS=aarch64-linux-gnu- esp32/linux/build.sh    the Pi's binary (needs g++-aarch64-linux-gnu)
#
# Needs: g++ (C++17), make; fetches and builds Mbed TLS (the version the ESP32 core ships) and uses ArduinoJson 7
# (ARDUINOJSON=<dir with ArduinoJson.h>, default: the Arduino library the firmware build uses).
# The sketch's own .cpp files are compiled unchanged with -DGW_BOARD=GW_BOARD_RPIZERO2W; esp32/linux/include has the
# Arduino and ESP-IDF headers the firmware includes, esp32/linux/src implements them on Linux.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
sketch="$here/../ZigmonGateway"
CROSS="${CROSS:-}"
CXX="${CXX:-${CROSS}g++}"
CC="${CC:-${CROSS}gcc}"
AR="${AR:-${CROSS}ar}"
arch="$($CXX -dumpmachine)"
OUT="${OUT:-${TMPDIR:-/tmp}/zigmon-gw-linux}/$arch"
mkdir -p "$OUT/obj"
# (1.15.0) the objects are reused by time stamp: another checkout built into the same folder (a second worktree, an
# older tree) left objects newer than this tree's sources - start afresh when the folder was last built from elsewhere
here_id="$(cd "$(dirname "$0")" && pwd -P)"
if [ "$(cat "$OUT/obj/.from" 2>/dev/null)" != "$here_id" ]; then rm -f "$OUT"/obj/*.o; printf '%s' "$here_id" > "$OUT/obj/.from"; fi
MBEDTLS_VER=3.6.7
deps="${DEPS:-${TMPDIR:-/tmp}/zigmon-gw-linux-deps}"
mkdir -p "$deps"
mb="$deps/mbedtls-$MBEDTLS_VER"
if [ ! -f "$mb/include/mbedtls/version.h" ]; then
  curl -sfL -o "$deps/mbedtls.tar.bz2" \
    "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$MBEDTLS_VER/mbedtls-$MBEDTLS_VER.tar.bz2"
  tar xjf "$deps/mbedtls.tar.bz2" -C "$deps"
fi
mblib="$deps/mbedtls-$MBEDTLS_VER-$arch"
if [ ! -f "$mblib/libmbedtls.a" ]; then
  rm -rf "$mblib.tmp"; cp -r "$mb" "$mblib.tmp"
  # the ESP-IDF configuration's extras the firmware relies on: the allocator hook (core_memdiag)
  cp "$here/mbedtls_user_config.h" "$mblib.tmp/include/zgw_user_config.h"
  make -C "$mblib.tmp/library" -j"$(nproc)" CC="$CC" AR="$AR" \
    CFLAGS="-O2 -fPIC -DMBEDTLS_USER_CONFIG_FILE='\"zgw_user_config.h\"'" libmbedtls.a libmbedx509.a libmbedcrypto.a >/dev/null
  mkdir -p "$mblib"
  cp "$mblib.tmp"/library/lib*.a "$mblib/"; cp -r "$mblib.tmp/include" "$mblib/"
  rm -rf "$mblib.tmp"
fi
AJ="${ARDUINOJSON:-/root/.cache/zigmon-fw/user/libraries/ArduinoJson/src}"
[ -f "$AJ/ArduinoJson.h" ] || { echo "ArduinoJson 7 not found: ARDUINOJSON=<dir with ArduinoJson.h>"; exit 1; }
DEFS="-DGW_BOARD=GW_BOARD_RPIZERO2W -DARDUINO=10819 -DARDUINO_ARCH_ESP32 -DGW_LINUX=1 \
  -DMBEDTLS_USER_CONFIG_FILE=\"zgw_user_config.h\" -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -DARDUINOJSON_ENABLE_ARDUINO_STREAM=0 -DARDUINOJSON_ENABLE_ARDUINO_PRINT=1 -DARDUINOJSON_ENABLE_PROGMEM=0"
INC="-I$here/include -I$mblib/include -I$AJ -I$sketch"
FLAGS="-std=gnu++17 -O2 -g -pthread -Wall -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable \
  -Wno-missing-field-initializers -Wno-sign-compare ${EXTRA_FLAGS:-}"
objs=()
build() {  # build <src> <obj>
  local src="$1" obj="$2"
  if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ] || [ -n "$(find "$here/include" "$sketch" -name '*.h' -newer "$obj" -print -quit)" ]; then
    $CXX $FLAGS $DEFS $INC -x c++ -include Arduino.h -c "$src" -o "$obj"
  fi
}
pids=(); fails=0
for f in "$sketch"/*.cpp "$sketch"/ZigmonGateway.ino "$here"/src/*.cpp; do
  o="$OUT/obj/$(basename "$f").o"; objs+=("$o")
  build "$f" "$o" &
  pids+=($!)
  if [ ${#pids[@]} -ge "$(nproc)" ]; then wait "${pids[0]}" || fails=$((fails+1)); pids=("${pids[@]:1}"); fi
done
for p in "${pids[@]}"; do wait "$p" || fails=$((fails+1)); done
[ "$fails" = 0 ] || { echo "$fails file(s) did not compile"; exit 1; }
# For the Pi (Raspberry Pi OS Bookworm: glibc 2.36, GCC 12's libstdc++): C++ runtime linked in, and C23's
# strtol/scanf names forwarded to the old ones (src/glibc_compat.c), so a build on a newer system runs there.
$CC -std=c99 -O2 -c "$here/src/glibc_compat.c" -o "$OUT/obj/glibc_compat.o"
# (helper 3) the system bundle (the root helper, its units, the first start reader, the BlueZ policy) inside the program:
# an update over the air brings them, the helper puts them in place (esp32/linux/pi/sysbundle.py, verb system-update)
python3 -I "$here/pi/sysbundle.py" --c "$OUT/obj/sysbundle.c"
if [ ! -f "$OUT/obj/sysbundle.o" ] || [ "$OUT/obj/sysbundle.c" -nt "$OUT/obj/sysbundle.o" ]; then
  $CC -std=c99 -O2 -c "$OUT/obj/sysbundle.c" -o "$OUT/obj/sysbundle.o"
fi
$CXX -pthread -static-libstdc++ -static-libgcc -o "$OUT/zigmon-gw" "${objs[@]}" "$OUT/obj/glibc_compat.o" "$OUT/obj/sysbundle.o" \
  "$mblib/libmbedtls.a" "$mblib/libmbedx509.a" "$mblib/libmbedcrypto.a" ${LDLIBS:-}
# the newest glibc symbol it needs: refused when above what the Pi has (GLIBC_MAX, default 2.36)
need="$(${CROSS}objdump -T "$OUT/zigmon-gw" | grep -oE 'GLIBC_[0-9.]+' | sed 's/GLIBC_//' | sort -uV | tail -1)"
max="${GLIBC_MAX:-2.36}"
if [ "$(printf '%s\n%s\n' "$need" "$max" | sort -V | tail -1)" != "$max" ]; then
  echo "the program needs glibc $need, Raspberry Pi OS Bookworm has $max:"; ${CROSS}objdump -T "$OUT/zigmon-gw" | grep -E "GLIBC_$need"
  exit 1
fi
echo "$OUT/zigmon-gw"
