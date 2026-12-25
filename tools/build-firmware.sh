#!/bin/bash
# build-firmware.sh - the ESP32 gateway firmware, compiled, into esp32/dist/ (only the latest).
#
#   tools/build-firmware.sh            install what is missing, compile, write esp32/dist/
#   tools/build-firmware.sh --check    only say whether esp32/dist/ matches the sources
#
# Everything the build needs is pinned below and installed into a cache OUTSIDE the repository
# (${ZIGMON_FW_CACHE:-${XDG_CACHE_HOME:-~/.cache}/zigmon-fw}): arduino-cli, the esp32 Arduino
# core and the libraries. Nothing of the system is touched. Network: downloads.arduino.cc,
# espressif.github.io and github.com release downloads (the core's toolchains); HTTPS_PROXY is
# honoured.
#
# It writes:
#   esp32/dist/ZigmonGateway-<ver>-esp32s3.bin  the OTA app image ("Export Compiled Binary"), generic board
#   esp32/dist/ZigmonGateway-<ver>-esp32s3-<board>.bin          the same for a board profile (core_board.h):
#                                                              the SMLIGHT SLZB-06Mg26U
#   esp32/dist/ZigmonGateway-<ver>-esp32s3-<board>-factory.bin  ... and its first flash over USB:
#                                                              bootloader, partitions and app, at 0x0
#   esp32/dist/ZigmonGateway-<ver>.zip          the source package for Arduino IDE (the folder
#                                               ZigmonGateway/ with exactly the sketch's files)
#   esp32/dist/zigmon-radio-<rver>.gbl          (1.3.0) the EFR32's ZIGMon radio (tools/build-efr32.sh, efr32/dist):
#                                               radio_builds of firmware.json, also embedded into the SLZB image
#   esp32/dist/firmware.json                    versions, sizes, SHA-256s, what it was built with; (radio modes) the
#                                               third-party images of efr32/third_party_images.json as radio_third_party
# It never touches the third-party EFR32 images shipped in esp32/dist/ (slzb06Mg26_*.gbl and their licence note: not
# built here, see tools/pin-radio-image.py); --check refuses them unless each is exactly its pin.
# tools/make-release.sh signs firmware.json into firmware.json.sig with the release key and
# refuses a build that is older than the sources (tools/esp32_fw_dist.py check).
set -euo pipefail

# ---- the pins -----------------------------------------------------------------------------
CLI_VERSION="1.6.0"
CLI_SHA256="321ee249f44c78053234fec0f36101092bc6021bf24939e15e0cc2449c5ed250"   # Linux_64bit.tar.gz
CORE="esp32:esp32"
CORE_VERSION="3.3.13"
CORE_INDEX="https://espressif.github.io/arduino-esp32/package_esp32_index.json"
LIBS=(
    "NimBLE-Arduino@2.6.0"
    "ArduinoJson@7.4.3"
    "IRremoteESP8266@2.9.0"             # 2.9.0: the first release that builds on core 3.x
    "rc-switch@2.6.4"
    "SmartRC-CC1101-Driver-Lib@2.5.7"
    "RF24@1.4.11"                       # (1.2.0) the Light remotes module's nRF24L01+ (GW_WITH_RF24)
)
# chip | board profile (core_board.h; "generic" = no -DGW_BOARD) | FQBN with the board menu (ids from
# the core's boards.txt) | the same in IDE words
#   generic       an ESP32-S3-N16R8: OPI PSRAM, QIO flash, USB CDC On Boot DISABLED on purpose (the CLI on
#                 the UART port of the board's second USB socket)
#   esp32c5       (1.7.0) an ESP32-C5-WIFI6-N16R8 (ESP32-C5-DevKitC-1 and its clones): RISC-V, one core, Wi-Fi 6
#                 on 2.4 and 5 GHz, BLE 5; 16 MB QIO flash, 8 MB quad PSRAM (PSRAM=enabled), USB CDC On Boot
#                 disabled as on the S3 (the CLI on the UART port); its bootloader sits at 0x2000
#   ws-c5-wifi6-kit  (1.7.0) the Waveshare ESP32-C5-WIFI6-KIT: the same chip and menu as esp32c5, its board profile
#                 (the WS2812B on GPIO 27, BOOT 28, the battery's voltage on GPIO 6); a factory image for its first flash
#                 (its bootloader at 0x2000 is in it: the image is written at 0x0)
#   slzb-06u      (1.8.0) the SMLIGHT SLZB-06U: the same board and menu as slzb-06mg26u, a TI CC2652P radio (tiradio)
#   esp32-wroom32 (1.12.0) a classic ESP32-WROOM-32 DevKit: 4 MB DIO flash, no PSRAM, 240 MHz; Bluetooth Classic audio, no
#                 BLE. Its own partition table (esp32/ZigmonGateway/partitions_esp32-wroom32.csv, put in place of
#                 partitions.csv for this build only): the updater (esp32/ZigmonUpdater, built here too with the shared files
#                 tools/esp32_fw_dist.py updater-src copies in) at 0x10000 and one 2.9 MB app slot at 0x120000; its
#                 factory image holds both (PROTOCOL.md 24.7)
#   slzb-06mg26u  the SMLIGHT SLZB-06Mg26U: an ESP32-S3R2, 2 MB QSPI PSRAM (PSRAM=enabled), DIO flash (as
#                 its stock bootloader), USB CDC On Boot ENABLED: its only port is the USB-C on the native
#                 USB (its GPIO 43/44, UART0, are wired to the board's I2C)
# The partition table of both is the sketch's own esp32/ZigmonGateway/partitions.csv (2 x 6 MB app slots,
# FAT, coredump; NVS and otadata where they always were): core 3.x copies {build.source.path}/partitions.csv
# over the one of the PartitionScheme menu (platform.txt, recipe.hooks.prebuild.3). PartitionScheme=custom
# (boards.txt: build.partitions empty, upload.maximum_size 16 MB) sets no limit of its own, so app-size
# below refuses an image over the 6 MB slot (esp32_fw_dist.py OTA_MAX) and warns, without failing, over 3 MB:
# a gateway still on the old layout (2 x 3 MB) keeps its table over the air and must be moved first.
BUILDS=(
    'esp32s3|generic|esp32:esp32:esp32s3:FlashMode=qio,FlashSize=16M,PartitionScheme=custom,PSRAM=opi,CDCOnBoot=default|{"board":"ESP32S3 Dev Module","flash_mode":"QIO 80MHz","flash_size":"16MB (128Mb)","partition_scheme":"Custom (the sketch'\''s partitions.csv: 2 x 6 MB app slots)","psram":"OPI PSRAM","usb_cdc_on_boot":"Disabled","usb_mode":"Hardware CDC and JTAG","cpu_frequency":"240MHz (WiFi)","core_debug_level":"None"}'
    'esp32c5|generic|esp32:esp32:esp32c5:FlashMode=qio,FlashSize=16M,PartitionScheme=custom,PSRAM=enabled,CDCOnBoot=default|{"board":"ESP32C5 Dev Module","flash_mode":"QIO","flash_freq":"80MHz","flash_size":"16MB (128Mb)","partition_scheme":"Custom (the sketch'\''s partitions.csv: 2 x 6 MB app slots)","psram":"Enabled","usb_cdc_on_boot":"Disabled","cpu_frequency":"240MHz (WiFi)","core_debug_level":"None"}'
    'esp32c5|ws-c5-wifi6-kit|esp32:esp32:esp32c5:FlashMode=qio,FlashSize=16M,PartitionScheme=custom,PSRAM=enabled,CDCOnBoot=default|{"board":"ESP32C5 Dev Module","flash_mode":"QIO","flash_freq":"80MHz","flash_size":"16MB (128Mb)","partition_scheme":"Custom (the sketch'\''s partitions.csv: 2 x 6 MB app slots)","psram":"Enabled","usb_cdc_on_boot":"Disabled","cpu_frequency":"240MHz (WiFi)","core_debug_level":"None","defines":"GW_BOARD=GW_BOARD_WS_C5KIT (or in gw_config.h)"}'
    'esp32s3|slzb-06mg26u|esp32:esp32:esp32s3:FlashMode=dio,FlashSize=16M,PartitionScheme=custom,PSRAM=enabled,CDCOnBoot=cdc,USBMode=hwcdc|{"board":"ESP32S3 Dev Module","flash_mode":"DIO 80MHz","flash_size":"16MB (128Mb)","partition_scheme":"Custom (the sketch'\''s partitions.csv: 2 x 6 MB app slots)","psram":"QSPI PSRAM","usb_cdc_on_boot":"Enabled","usb_mode":"Hardware CDC and JTAG","cpu_frequency":"240MHz (WiFi)","core_debug_level":"None","defines":"GW_BOARD=GW_BOARD_SLZB06MG26U (or in gw_config.h)"}'
    'esp32s3|slzb-06u|esp32:esp32:esp32s3:FlashMode=dio,FlashSize=16M,PartitionScheme=custom,PSRAM=enabled,CDCOnBoot=cdc,USBMode=hwcdc|{"board":"ESP32S3 Dev Module","flash_mode":"DIO 80MHz","flash_size":"16MB (128Mb)","partition_scheme":"Custom (the sketch'\''s partitions.csv: 2 x 6 MB app slots)","psram":"QSPI PSRAM","usb_cdc_on_boot":"Enabled","usb_mode":"Hardware CDC and JTAG","cpu_frequency":"240MHz (WiFi)","core_debug_level":"None","defines":"GW_BOARD=GW_BOARD_SLZB06U (or in gw_config.h)"}'
    'esp32|esp32-wroom32|esp32:esp32:esp32:FlashMode=dio,FlashFreq=40,FlashSize=4M,PartitionScheme=custom,PSRAM=disabled,CPUFreq=240|{"board":"ESP32 Dev Module","flash_mode":"DIO","flash_freq":"40MHz","flash_size":"4MB (32Mb)","partition_scheme":"Custom (this folder'\''s partitions.csv: the updater and one 2.9 MB app slot)","psram":"Disabled","cpu_frequency":"240MHz (WiFi/BT)","core_debug_level":"None","defines":"GW_BOARD=GW_BOARD_WROOM32 (or in gw_config.h)"}'
)
# (1.12.0) the boards with their own partition table and an updater (tools/esp32_fw_dist.py LAYOUTS)
layout_table() { case "$1" in esp32-wroom32) echo "partitions_esp32-wroom32.csv" ;; *) echo "" ;; esac; }
# the -D of a board profile
board_define() { case "$1" in generic) echo "" ;; slzb-06mg26u) echo "-DGW_BOARD=GW_BOARD_SLZB06MG26U" ;; slzb-06u) echo "-DGW_BOARD=GW_BOARD_SLZB06U" ;; ws-c5-wifi6-kit) echo "-DGW_BOARD=GW_BOARD_WS_C5KIT" ;; esp32-wroom32) echo "-DGW_BOARD=GW_BOARD_WROOM32" ;; *) return 1 ;; esac; }

HERE="$(cd "$(dirname "$0")/.." && pwd)"
SKETCH="$HERE/esp32/ZigmonGateway"
DIST="$HERE/esp32/dist"
if [[ "${1:-}" == "--check" ]]; then
    exec python3 -I "$HERE/tools/esp32_fw_dist.py" check "$DIST" "$SKETCH"
fi
[[ $# -eq 0 ]] || { echo "usage: $0 [--check]"; exit 2; }

CACHE="${ZIGMON_FW_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/zigmon-fw}"
case "$CACHE/" in "$HERE"/*) echo "the cache ($CACHE) must be outside the repository"; exit 1 ;; esac
mkdir -p "$CACHE/bin"
CLI="$CACHE/bin/arduino-cli-$CLI_VERSION"
if [[ ! -x "$CLI" ]]; then
    echo "== arduino-cli $CLI_VERSION"
    tgz="$CACHE/arduino-cli_${CLI_VERSION}.tar.gz"
    curl -fsSL --retry 3 -o "$tgz" "https://downloads.arduino.cc/arduino-cli/arduino-cli_${CLI_VERSION}_Linux_64bit.tar.gz"
    echo "$CLI_SHA256  $tgz" | sha256sum -c --quiet - || { rm -f "$tgz"; echo "arduino-cli: wrong SHA-256"; exit 1; }
    tmp="$(mktemp -d)"
    tar xzf "$tgz" -C "$tmp" arduino-cli
    mv "$tmp/arduino-cli" "$CLI"
    rm -rf "$tmp" "$tgz"
fi
CFG="$CACHE/arduino-cli.yaml"
{
    echo "board_manager:"
    echo "  additional_urls: [$CORE_INDEX]"
    echo "directories:"
    echo "  data: $CACHE/data"
    echo "  downloads: $CACHE/staging"
    echo "  user: $CACHE/user"
    echo "updater:"
    echo "  enable_notification: false"
    px="${HTTPS_PROXY:-${https_proxy:-}}"
    if [[ -n "$px" ]]; then
        echo "network:"
        echo "  proxy: $px"
    fi
} > "$CFG"
ac() { "$CLI" --config-file "$CFG" "$@"; }

echo "== $CORE@$CORE_VERSION"
if ! ac core list 2>/dev/null | grep -q "^$CORE  *$CORE_VERSION "; then
    ac core update-index
    ac core install "$CORE@$CORE_VERSION"
fi
echo "== libraries"
have="$(ac lib list 2>/dev/null || true)"
for l in "${LIBS[@]}"; do
    n="${l%@*}" v="${l#*@}"
    if ! grep -q "^$n  *$v " <<<"$have"; then
        ac lib install "$l"
    fi
done
# nothing else in the user's library folder: an extra library could be picked instead
extra="$(ac lib list --format json 2>/dev/null | python3 -I -c '
import json, sys
want = set(sys.argv[1:])
d = json.load(sys.stdin)
rows = d.get("installed_libraries", d) if isinstance(d, dict) else d
for r in rows or []:
    lib = r.get("library") or {}
    if lib.get("location") == "user" and lib.get("name") not in want:
        print(lib.get("name"))
' "${LIBS[@]%@*}")"
[[ -z "$extra" ]] || { echo "the cache holds libraries that are not pinned: $extra (remove them from $CACHE/user/libraries)"; exit 1; }

# (1.3.0) the EFR32's radio firmware first: it is embedded into the sketch (efr32_fw.h), so it must be current before
# the sketch is compiled. --check builds it afresh and compares; only when that differs is it built and written.
if [[ -f "$HERE/efr32/src/zr_app.h" ]]; then
    echo "== the EFR32 radio firmware (tools/build-efr32.sh)"
    bash "$HERE/tools/build-efr32.sh" --check || bash "$HERE/tools/build-efr32.sh"
fi
V="$(python3 -I -c 'import sys; sys.path.insert(0, sys.argv[1]); import esp32_fw_dist as d; print(d.gw_version())' "$HERE/tools")"
[[ "$V" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "no GW_FW_VERSION in gw_config.h"; exit 1; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
# the sketch as the source package has it: a folder named like the .ino
mkdir -p "$WORK/src"
cp -r "$SKETCH" "$WORK/src/ZigmonGateway"
NEW="$WORK/dist"
mkdir -p "$NEW"
specs=()
for b in "${BUILDS[@]}"; do
    IFS='|' read -r chip prof fqbn ide <<<"$b"
    def="$(board_define "$prof")" || { echo "unknown board profile $prof"; exit 1; }
    tag="$chip" && [[ "$prof" == generic ]] || tag="$chip-$prof"
    table="$(layout_table "$prof")"
    src="$WORK/src/ZigmonGateway" want_pt="$SKETCH/partitions.csv"
    if [[ -n "$table" ]]; then
        # (1.12.0) its own partition table: a copy of the sketch with that table as partitions.csv
        src="$WORK/src-$prof/ZigmonGateway" want_pt="$SKETCH/$table"
        mkdir -p "$WORK/src-$prof"
        cp -r "$SKETCH" "$src"
        cp "$SKETCH/$table" "$src/partitions.csv"
    fi
    echo "== compiling $V for $chip, board $prof ($fqbn${def:+ $def})"
    rc=0
    ac compile --fqbn "$fqbn" --warnings all --build-property "compiler.cpp.extra_flags=$def" \
        --build-path "$WORK/build-$tag" --output-dir "$WORK/out-$tag" \
        "$src" > "$WORK/compile-$tag.log" 2>&1 || rc=$?
    # the sketch's own warnings and errors (the libraries' warnings are theirs)
    grep -E "(src[^/]*/ZigmonGateway/[^:]*:[0-9]+:[0-9]+: (warning|error))|error:|Sketch uses|Global variables" \
        "$WORK/compile-$tag.log" | sed -E "s#$WORK/src[^/]*/##" || true
    [[ "$rc" -eq 0 ]] || { tail -n 40 "$WORK/compile-$tag.log"; echo "the compile failed"; exit 1; }
    if grep -qE "src[^/]*/ZigmonGateway/[^:]*:[0-9]+:[0-9]+: warning" "$WORK/compile-$tag.log"; then
        echo "the sketch has warnings (above): fix them"; exit 1
    fi
    # the sketch's partitions.csv is what the build took, and the app fits its 6 MB slots (a warning over 3 MB)
    cmp -s "$want_pt" "$WORK/build-$tag/partitions.csv" \
        || { echo "the build did not take $want_pt"; exit 1; }
    if [[ -n "$table" ]]; then
        python3 -I "$HERE/tools/esp32_fw_dist.py" app-size-board "$prof" "$WORK/out-$tag/ZigmonGateway.ino.bin" || exit 1
    else
        python3 -I "$HERE/tools/esp32_fw_dist.py" app-size "$WORK/out-$tag/ZigmonGateway.ino.bin" || exit 1
    fi
    cp "$WORK/out-$tag/ZigmonGateway.ino.bin" "$NEW/ZigmonGateway-$V-$tag.bin"
    # its first flash over USB (every build, 1.7.1: ZIGMon's Flash over USB writes it from the browser):
    # bootloader + partition table + boot_app0 (the first 64 KB of the core's merged image) and the app at
    # 0x10000 - not padded to 16 MB
    merged="$WORK/build-$tag/ZigmonGateway.ino.merged.bin"
    [[ -f "$merged" ]] || { echo "no merged image ($merged)"; exit 1; }
    factory="$NEW/ZigmonGateway-$V-$tag-factory.bin"
    if [[ -n "$table" ]]; then
        # (1.12.0) the updater (esp32/ZigmonUpdater + the shared files), with the same board settings; no warning allowed
        updsrc="$WORK/upd-$tag/ZigmonUpdater"
        mkdir -p "$updsrc"
        python3 -I "$HERE/tools/esp32_fw_dist.py" updater-src "$SKETCH" "$updsrc"
        echo "== compiling the updater for $chip, board $prof"
        rc=0
        ac compile --fqbn "$fqbn" --warnings all --build-path "$WORK/build-upd-$tag" --output-dir "$WORK/out-upd-$tag" \
            "$updsrc" > "$WORK/compile-upd-$tag.log" 2>&1 || rc=$?
        grep -E "(ZigmonUpdater/[^:]*:[0-9]+:[0-9]+: (warning|error))|error:|Sketch uses" "$WORK/compile-upd-$tag.log" \
            | sed "s#$WORK/upd-$tag/##" || true
        [[ "$rc" -eq 0 ]] || { tail -n 40 "$WORK/compile-upd-$tag.log"; echo "the updater's compile failed"; exit 1; }
        if grep -qE "ZigmonUpdater/[^:]*:[0-9]+:[0-9]+: warning" "$WORK/compile-upd-$tag.log"; then
            echo "the updater has warnings (above): fix them"; exit 1
        fi
        cmp -s "$want_pt" "$WORK/build-upd-$tag/partitions.csv" || { echo "the updater's build did not take $want_pt"; exit 1; }
        updbin="$NEW/ZigmonGateway-$V-$tag-updater.bin"
        cp "$WORK/out-upd-$tag/ZigmonUpdater.ino.bin" "$updbin"
        python3 -I "$HERE/tools/esp32_fw_dist.py" updater-size "$prof" "$updbin" || exit 1
        python3 -I "$HERE/tools/esp32_fw_dist.py" factory-updater "$merged" "$NEW/ZigmonGateway-$V-$tag.bin" "$factory" "$updbin" "$prof"
        specs+=("updater|$prof|$updbin")
    else
        python3 -I "$HERE/tools/esp32_fw_dist.py" factory "$merged" "$NEW/ZigmonGateway-$V-$tag.bin" "$factory"
    fi
    specs+=("$chip|$prof|$NEW/ZigmonGateway-$V-$tag.bin|$factory|$fqbn|$ide")
done
python3 -I "$HERE/tools/esp32_fw_dist.py" src-zip "$SKETCH" "$NEW/ZigmonGateway-$V.zip"
# (1.3.0) the radio image beside them (radio_builds)
for g in "$HERE"/efr32/dist/zigmon-radio-*.gbl; do
    [[ -f "$g" ]] || continue
    cp "$g" "$NEW/"
    specs+=("radio|$NEW/$(basename "$g")")
done
libs_json="$(ac lib list --format json | python3 -I -c '
import json, sys
d = json.load(sys.stdin)
rows = d.get("installed_libraries", d) if isinstance(d, dict) else d
out = {}
for r in rows or []:
    lib = r.get("library") or {}
    if lib.get("location") == "user":
        out[lib.get("name")] = lib.get("version")
print(json.dumps(out, sort_keys=True))')"
python3 -I -c 'import json, sys
print(json.dumps({"core": sys.argv[1], "arduino_cli": sys.argv[2], "libs": json.loads(sys.argv[3])}))' \
    "$CORE@$CORE_VERSION" "$CLI_VERSION" "$libs_json" > "$WORK/built_with.json"
python3 -I "$HERE/tools/esp32_fw_dist.py" manifest "$NEW" "$SKETCH" "$V" "$WORK/built_with.json" "${specs[@]}"
# esp32/dist/: only the latest - the old build and its signature go
mkdir -p "$DIST"
find "$DIST" -maxdepth 1 -type f \( -name 'ZigmonGateway-*' -o -name 'zigmon-radio-*.gbl' -o -name 'firmware.json' -o -name 'firmware.json.sig' \) -delete
cp "$NEW"/* "$DIST/"
python3 -I "$HERE/tools/esp32_fw_dist.py" check "$DIST" "$SKETCH"
echo "== esp32/dist/"
ls -l "$DIST"
echo "now: git add esp32/dist && git commit; tools/make-release.sh signs firmware.json"
