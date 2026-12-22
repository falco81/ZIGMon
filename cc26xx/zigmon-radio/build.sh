#!/usr/bin/env bash
# Builds ZIGMon radio for the TI CC2652P (SMLIGHT SLZB-06U) with TI's tools: Code Composer Studio 20.1 (its TI Arm Clang
# and SysConfig 1.23) and the SimpleLink Low Power F2 SDK 8.30.01.01, installed from TI's servers as
# cc26xx/build-router.sh does (the same downloads, the same cache). Then the image is checked: an Intel hex inside the
# 352 KB flash, the stack pointer in SRAM, the reset vector in flash, the CCFG's BL_CONFIG at 0x57FD8 = 0xC5FE0FC5 (the
# ROM bootloader and its backdoor on DIO15, active low: the gateway's only way to install the chip again), and
# tools/ti-image.py turns it into the whole-flash binary (its size, SHA-256 and fingerprint printed).
# Run by .github/workflows/zigmon-radio-ti.yml on a Linux runner that reaches TI's download servers.
#
# Usage: cc26xx/zigmon-radio/build.sh <output dir>
set -euo pipefail

OUT=${1:?usage: build.sh <output dir>}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

TI=${TI_DIR:-$HOME/ti}
DL=${DL_DIR:-$HOME/ti-downloads}
mkdir -p "$TI" "$DL"

SDK_VER=8.30.01.01
SDK_NAME=simplelink_cc13xx_cc26xx_sdk_${SDK_VER//./_}
SDK_BASE=https://dr-download.ti.com/software-development/software-development-kit-sdk/MD-BPlR3djvTV/$SDK_VER
CCS_VER=20.1.0
CCS_BUILD=20.1.0.00006
CCS_BASE=https://dr-download.ti.com/software-development/ide-configuration-compiler-or-debugger/MD-J1VdearkvK/$CCS_VER

log() { printf '\n=== %s\n' "$*"; }

# fetch <dest> <url>...: the first URL that downloads wins
fetch() {
    local dest=$1; shift
    if [ -s "$dest" ]; then echo "have $dest"; return 0; fi
    local url
    for url in "$@"; do
        echo "trying $url"
        if curl -fL --retry 3 --retry-delay 5 -A 'Mozilla/5.0 (X11; Linux x86_64)' -o "$dest.part" "$url"; then
            mv "$dest.part" "$dest"; ls -l "$dest"; return 0
        fi
    done
    rm -f "$dest.part"
    echo "::error::could not download $(basename "$dest")"
    return 1
}

log "Code Composer Studio $CCS_BUILD (TI Arm Clang, SysConfig)"
CCS_DIR=$TI/ccs${CCS_VER//./}
if [ ! -d "$CCS_DIR/ccs" ]; then
    fetch "$DL/ccs.archive" \
        "$CCS_BASE/CCS_${CCS_BUILD}_linux.zip" \
        "$CCS_BASE/CCS_${CCS_BUILD}_linux-x64.zip" \
        "$CCS_BASE/CCS_${CCS_BUILD}_linux-x64.tar.gz" \
        "$CCS_BASE/CCS_${CCS_BUILD}_linux.tar.gz"
    rm -rf "$DL/ccs" && mkdir -p "$DL/ccs"
    if file "$DL/ccs.archive" | grep -qi zip; then unzip -q "$DL/ccs.archive" -d "$DL/ccs"; else tar -xf "$DL/ccs.archive" -C "$DL/ccs"; fi
    setup=$(find "$DL/ccs" -name 'ccs_setup_*.run' | head -n1)
    [ -n "$setup" ] || { find "$DL/ccs" -maxdepth 3; echo "::error::no ccs_setup_*.run in the CCS archive"; exit 1; }
    chmod +x "$setup"
    "$setup" --mode unattended --prefix "$CCS_DIR" --enable-components PF_WCONN \
        --install-BlackHawk false --install-Segger false || {
        echo "::error::CCS installer failed"; find /tmp -maxdepth 2 -name '*.log' -newer "$setup" -exec tail -n 60 {} \; ; exit 1; }
    rm -rf "$DL/ccs"
fi
CGT=$(find "$CCS_DIR/ccs/tools/compiler" -maxdepth 1 -name 'ti-cgt-armllvm_*' | sort | tail -n1)
SYSCONFIG=$(find "$CCS_DIR/ccs/utils" -maxdepth 2 -name 'sysconfig_cli.sh' | sort | tail -n1)
[ -x "$CGT/bin/tiarmclang" ] || { echo "::error::TI Arm Clang not found"; exit 1; }
[ -n "$SYSCONFIG" ] || { echo "::error::sysconfig_cli.sh not found"; exit 1; }
echo "TI Arm Clang: $CGT"
echo "SysConfig: $SYSCONFIG"

log "SimpleLink Low Power F2 SDK $SDK_VER"
SDK=$TI/$SDK_NAME
if [ ! -f "$SDK/imports.mak" ]; then
    if fetch "$DL/sdk.run" "$SDK_BASE/$SDK_NAME.run" "$SDK_BASE/${SDK_NAME}__linux.run"; then
        chmod +x "$DL/sdk.run"
        "$DL/sdk.run" --mode unattended --prefix "$TI"
    else
        fetch "$DL/sdk.zip" "$SDK_BASE/${SDK_NAME}__linux.zip"
        unzip -q "$DL/sdk.zip" -d "$TI"
    fi
fi
[ -f "$SDK/imports.mak" ] || { ls "$TI"; echo "::error::SDK not at $SDK"; exit 1; }

# the SDK's own NoRTOS RF example for this board, for reference when the build needs looking into
EX=$(find "$SDK/examples/nortos/CC1352P_2_LAUNCHXL" -path '*rfPacketRx*ticlang*' -name makefile 2>/dev/null | head -n1 || true)
if [ -n "$EX" ]; then
    echo "::group::reference: $(dirname "$EX")"
    cat "$EX"; ls "$(dirname "$EX")" "$(dirname "$EX")/.."
    cat "$(dirname "$EX")"/../*.syscfg 2>/dev/null | head -n 80 || true
    cat "$(dirname "$EX")"/*.cmd 2>/dev/null | head -n 80 || true
    echo "::endgroup::"
fi

log "Build (SysConfig, TI Arm Clang)"
B=$OUT/build
make -C "$HERE" SDK="$SDK" SYSCONFIG="$SYSCONFIG" CGT="$CGT" B="$B" 2>&1 | tee "$OUT/build.log"
ver() { sed -n "s/^#define ZR_VER_$1 \\([0-9]*\\)/\\1/p" "$REPO/efr32/src/zr_app.h"; }
VERSION=$(ver MAJOR).$(ver MINOR).$(ver PATCH)
NAME=zigmon-radio-cc2652p-$VERSION
HEX=$B/$NAME.hex
[ -s "$HEX" ] || { echo "::error::no $NAME.hex"; exit 1; }

echo "::group::SysConfig's outputs"
ls -l "$B/syscfg"
cat "$B/syscfg/ti_radio_config.h"
grep -nE 'BL_CONFIG|SCLK_LF|DCDC' "$B/syscfg/ti_devices_config.c" || true
grep -nE 'DIO|IOID|CONFIG_RF_|UART2' "$B/syscfg/ti_drivers_config.h" | head -n 60 || true
echo "::endgroup::"
echo "::group::the map: memory, sections, no heap in use"
MAP=$B/$NAME.map
sed -n '/MEMORY CONFIGURATION/,/SEGMENT ALLOCATION MAP/p' "$MAP" | head -n 20
grep -nE -A1 '^\.(TI\.noinit|ramVecs|stack|sysmem|bss|data|ccfg|resetVecs)\b' "$MAP" || true
grep -nE '\bmalloc\b' "$MAP" || echo "no malloc"
# the crash record must be in .TI.noinit (kept through a reset), not in .bss
"$CGT/bin/tiarmnm" -S "$B/$NAME.out" | grep -E ' g_cr$' || true
echo "::endgroup::"

log "Check the image"
python3 - "$HEX" <<'PY'
import struct, sys
FLASH = 0x58000
mem, base, used = bytearray(b'\xff' * FLASH), 0, 0
for no, line in enumerate(open(sys.argv[1]), 1):
    line = line.strip()
    if not line:
        continue
    b = bytes.fromhex(line[1:])
    assert line[0] == ':' and len(b) == b[0] + 5 and sum(b) & 0xFF == 0, 'line %d: not Intel hex' % no
    n, addr, kind, data = b[0], (b[1] << 8) | b[2], b[3], b[4:4 + b[0]]
    if kind == 0:
        at = base + addr
        assert at + n <= FLASH, 'line %d: %#x is outside the flash' % (no, at)
        mem[at:at + n] = data
        used += n
    elif kind == 1:
        break
    elif kind == 4:
        base = ((data[0] << 8) | data[1]) << 16
    elif kind == 2:
        base = ((data[0] << 8) | data[1]) << 4
sp, reset = struct.unpack('<II', mem[0:8])
bl = struct.unpack('<I', mem[0x57FD8:0x57FDC])[0]
print('bytes %d, SP %#010x, reset %#010x, BL_CONFIG %#010x' % (used, sp, reset, bl))
assert 0x20000000 < sp <= 0x20014000, 'the stack pointer is not in SRAM'
assert 0 < reset < 0x58000 and reset & 1, 'the reset vector is not a Thumb address in flash'
assert bl == 0xC5FE0FC5, 'BL_CONFIG is not 0xC5FE0FC5 (bootloader and backdoor DIO15 active low)'
print('image ok')
PY
python3 "$REPO/tools/ti-image.py" "$HEX" "$OUT/$NAME.bin" | tee "$OUT/$NAME.json"

cp "$HEX" "$B/$NAME.out" "$B/$NAME.map" "$OUT/"
(cd "$OUT" && sha256sum "$NAME.hex")
ls -l "$OUT"
echo "hex=$OUT/$NAME.hex" >> "${GITHUB_OUTPUT:-/dev/null}"
echo "name=$NAME" >> "${GITHUB_OUTPUT:-/dev/null}"
