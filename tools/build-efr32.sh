#!/bin/bash
# build-efr32.sh - the ZIGMon radio firmware for the EFR32MG26 of the SMLIGHT SLZB-06Mg26U, built
# from the Simplicity SDK sources without SLC or Simplicity Studio, into efr32/dist/, and embedded
# into the ESP32 gateway firmware (esp32/ZigmonGateway/efr32_fw.h).
#
#   tools/build-efr32.sh              fetch what is missing, run the native tests, build, write efr32/dist/
#   tools/build-efr32.sh --regen-phy  also run the SDK's radio configurator on efr32/radio/zigmon.radioconf
#                                     (rewrites efr32/radio/rail_config.c and .h)
#   tools/build-efr32.sh --check      only say whether efr32/dist/ and efr32_fw.h match a fresh build
#
# Everything is pinned below and cached OUTSIDE the repository (${ZIGMON_EFR32_CACHE:-~/.cache/zigmon-efr32}):
#   - the Simplicity SDK release zip from github.com (release assets), checked by its SHA-256;
#   - the Arm GNU toolchain: Ubuntu 24.04's gcc-arm-none-eabi package at the pinned version (apt
#     checks the packages' SHA-256 against the signed archive index; the expected ones are below);
#   - for --regen-phy only: Python 3.11 with the radio configurator's packages (uv), pinned.
# silabs.com is not needed (nor reachable from the build machine): no SLC, no Simplicity Commander -
# efr32/tools/gbl.py writes the .gbl.
set -euo pipefail

SDK_VERSION="v2025.6.2"
SDK_URL="https://github.com/SiliconLabs/simplicity_sdk/releases/download/${SDK_VERSION}/simplicity-sdk.zip"
SDK_SHA256="463021f42ab1b4eeb1ca69660d3e8fccda4db76bd95b9cccec2c2bcba87550de"
# Ubuntu 24.04 (noble) universe; the SHA-256 apt checks each .deb against
GCC_PKG="gcc-arm-none-eabi=15:13.2.rel1-2"               # 519a5d0e5292a4b4861f69ae96e8918149bfd1646072ca53451ccfb8c5a91948
BINUTILS_PKG="binutils-arm-none-eabi=2.42-1ubuntu1+23"   # 2aab2d6a7e4c21ce33462f8b52b972e2a8e4597e79b5add5502e2d1f3e543472
NEWLIB_PKG="libnewlib-arm-none-eabi=4.4.0.20231231-2"    # 9af508599193d07c9460897d01a36af46a2707765bd6941e27c6d0747859b0eb
GCC_VERSION="13.2.1"
# the radio configurator (platform/radio/efr32_multiphy_configurator) needs a Python with the
# 'imp' module (3.11) and these
RC_PY="3.11"
RC_PKGS=(numpy==2.4.6 scipy==1.17.1 lxml==6.2.0 jinja2==3.1.6 pyyaml==6.0.4 colorama==0.4.6 setuptools==69.5.1)

HERE="$(cd "$(dirname "$0")/.." && pwd)"
EFR="$HERE/efr32"
DIST="$EFR/dist"
CACHE="${ZIGMON_EFR32_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/zigmon-efr32}"
SDK="$CACHE/sdk/$SDK_VERSION"
EMBED="$HERE/esp32/ZigmonGateway/efr32_fw.h"

regen=0 check=0
for a in "$@"; do
    case "$a" in
        --regen-phy) regen=1 ;;
        --check) check=1 ;;
        *) echo "usage: $0 [--regen-phy] [--check]"; exit 2 ;;
    esac
done

fetch_sdk() {
    [[ -f "$SDK/platform/radio/rail_lib/autogen/librail_release/librail_efr32xg26_gcc_release.a" ]] && return
    mkdir -p "$CACHE/dl" "$CACHE/sdk"
    local zip="$CACHE/dl/simplicity-sdk-$SDK_VERSION.zip"
    if [[ ! -f "$zip" ]] || ! echo "$SDK_SHA256  $zip" | sha256sum -c --status; then
        echo "== downloading the Simplicity SDK $SDK_VERSION (~560 MB)"
        curl -fL --retry 3 -o "$zip.part" "$SDK_URL"
        mv "$zip.part" "$zip"
    fi
    echo "$SDK_SHA256  $zip" | sha256sum -c --status || { echo "the SDK zip's SHA-256 is not $SDK_SHA256"; exit 1; }
    echo "== unpacking the SDK into $SDK"
    rm -rf "$SDK.part"
    unzip -q "$zip" -d "$SDK.part" || [[ -d "$SDK.part/platform" ]]   # a few test files have odd names: warnings only
    mv "$SDK.part" "$SDK"
}

toolchain() {
    if command -v arm-none-eabi-gcc >/dev/null && [[ "$(arm-none-eabi-gcc -dumpversion)" == "$GCC_VERSION" ]]; then return; fi
    echo "== installing the pinned Arm GNU toolchain ($GCC_PKG)"
    local sudo=""
    [[ $(id -u) -eq 0 ]] || sudo="sudo"
    $sudo apt-get install -y --no-install-recommends "$GCC_PKG" "$BINUTILS_PKG" "$NEWLIB_PKG"
    [[ "$(arm-none-eabi-gcc -dumpversion)" == "$GCC_VERSION" ]] || { echo "arm-none-eabi-gcc is not $GCC_VERSION"; exit 1; }
}

regen_phy() {
    local venv="$CACHE/rcenv-$RC_PY"
    if [[ ! -x "$venv/bin/python" ]]; then
        command -v uv >/dev/null || { echo "--regen-phy needs uv (https://docs.astral.sh/uv/) for Python $RC_PY"; exit 1; }
        uv venv -p "$RC_PY" "$venv"
        uv pip install -p "$venv/bin/python" "${RC_PKGS[@]}"
    fi
    local out
    out="$(mktemp -d)"
    echo "== the radio configurator: efr32/radio/zigmon.radioconf"
    (cd "$SDK/platform/radio/efr32_multiphy_configurator" && \
        "$venv/bin/python" -W ignore Efr32RadioConfiguratorUcAdapter.py "$EFR/radio/zigmon.radioconf" -o "$out" >/dev/null)
    python3 -I - "$out/radioconf_generation_log.json" <<'PY'
import json, sys
for c in json.load(open(sys.argv[1])):
    if c['result_code'] != '0':
        sys.exit('%s: %s' % (c['channel_name'], c['error_message']))
    v = {l['name']: l['value'] for l in c['cfg_logs']}
    print('  %-28s %8.0f bps  deviation %8.0f Hz  h %.3f  bandwidth %s Hz' % (c['channel_name'], v['Actual TX Baudrate [baud]'],
          v['Actual Deviation [Hz]'], v['Actual Modulation Index'], v['Acquisition Channel Bandwidth']))
PY
    cp "$out/rail_config.c" "$out/rail_config.h" "$EFR/radio/"
    cp "$out/radioconf_generation_log.json" "$EFR/radio/"
    rm -rf "$out"
}

fetch_sdk
toolchain
[[ $regen -eq 1 ]] && regen_phy

echo "== native tests (efr32/tests)"
make -s -C "$EFR" test SDK="$SDK"

echo "== building ZIGMon radio"
make -s -C "$EFR" clean
make -s -C "$EFR" all SDK="$SDK"
ver="$(sed -n 's/^#define ZR_VER_MAJOR \([0-9]*\)/\1/p;s/^#define ZR_VER_MINOR \([0-9]*\)/.\1/p;s/^#define ZR_VER_PATCH \([0-9]*\)/.\1/p' "$EFR/src/zr_app.h" | tr -d '\n')"
gbl="zigmon-radio-$ver.gbl"

if [[ $check -eq 1 ]]; then
    cmp -s "$EFR/build/zigmon-radio.gbl" "$DIST/$gbl" || { echo "efr32/dist/$gbl is not what the sources build"; exit 1; }
    python3 -I "$EFR/tools/embed.py" "$DIST/$gbl" "$ver" --check "$EMBED"
    echo "efr32/dist and efr32_fw.h match the sources"
    exit 0
fi

mkdir -p "$DIST"
rm -f "$DIST"/zigmon-radio-*.gbl
cp "$EFR/build/zigmon-radio.gbl" "$DIST/$gbl"
(cd "$DIST" && sha256sum "$gbl" > SHA256SUMS)
python3 -I "$EFR/tools/embed.py" "$DIST/$gbl" "$ver" "$EMBED"
echo "== efr32/dist/$gbl ($(stat -c %s "$DIST/$gbl") bytes), embedded in esp32/ZigmonGateway/efr32_fw.h"
