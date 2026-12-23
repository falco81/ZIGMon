#!/usr/bin/env bash
# Builds Koenkk's Z-Stack router for CC1352P-2 / CC2652P boards (launchpad variant, LAUNCHPAD_CONFIG 1), exactly as
# Koenkk's coordinator/Z-Stack_3.x.0/COMPILE.md describes (SIMPLELINK-LOWPOWER-F2-SDK 8.30.01.01, Code Composer
# Studio 20.1, project zr_genericapp_CC1352P_2_LAUNCHXL_tirtos7_ticlang, Koenkk's firmware.patch), with one change:
# router-64children.patch (NWK_MAX_DEVICE_LIST 64 instead of 50). Run by .github/workflows/ti-router.yml on a Linux
# runner with internet access (TI's download servers); see cc26xx/README.md.
#
# Usage: cc26xx/build-router.sh <output dir>
set -euo pipefail

OUT=${1:?usage: build-router.sh <output dir>}
HERE=$(cd "$(dirname "$0")" && pwd)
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

# Koenkk's repository, pinned; firmware.patch must have this sha256
KOENKK_REPO=https://github.com/Koenkk/Z-Stack-firmware.git
KOENKK_COMMIT=4636f78b8827f7a8d924e814a7480c7aa1d1563d
KOENKK_PATCH_SHA256=019796c811e26993217c32e6b06a905da02c39b8ba53dc8568aeaebcf26b0d8e

BOARD=CC1352P_2_LAUNCHXL
PROJ=zr_genericapp_${BOARD}_tirtos7_ticlang
ZNP=znp_${BOARD}_tirtos7_ticlang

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

log "Koenkk's patch ($KOENKK_COMMIT)"
if [ ! -d "$DL/koenkk" ]; then
    git init -q "$DL/koenkk"
    git -C "$DL/koenkk" fetch -q --depth 1 "$KOENKK_REPO" "$KOENKK_COMMIT"
    git -C "$DL/koenkk" checkout -q FETCH_HEAD
fi
KPATCH=$DL/koenkk/coordinator/Z-Stack_3.x.0/firmware.patch
echo "$KOENKK_PATCH_SHA256  $KPATCH" | sha256sum -c -

log "Code Composer Studio $CCS_BUILD"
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
    # PF_WCONN = SimpleLink CC13xx/CC26xx wireless MCUs (installs TI Arm Clang and SysConfig with it)
    "$setup" --mode unattended --prefix "$CCS_DIR" --enable-components PF_WCONN \
        --install-BlackHawk false --install-Segger false || {
        echo "::error::CCS installer failed"; find /tmp -maxdepth 2 -name '*.log' -newer "$setup" -exec tail -n 60 {} \; ; exit 1; }
    rm -rf "$DL/ccs"
fi
ls "$CCS_DIR/ccs" "$CCS_DIR/ccs/tools/compiler" "$CCS_DIR/ccs/utils" || true
CLI=$(find "$CCS_DIR/ccs" -maxdepth 3 -name 'ccs-server-cli.sh' | head -n1)
[ -n "$CLI" ] || { echo "::error::ccs-server-cli.sh not found"; exit 1; }
echo "headless CLI: $CLI"
TICLANG=$(find "$CCS_DIR/ccs/tools/compiler" -maxdepth 1 -name 'ti-cgt-armllvm_*' | sort | tail -n1)
echo "TI Arm Clang: $TICLANG"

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
SPEC=$(find "$SDK/examples/rtos/$BOARD/zstack/zr_genericapp/tirtos7/ticlang" -name '*.projectspec' | head -n1)
[ -n "$SPEC" ] || { echo "::error::no router projectspec in the SDK"; exit 1; }
echo "projectspec: $SPEC"

log "Import $PROJ into $SDK/workspace (File -> Import Projects)"
WS=$SDK/workspace
rm -rf "$WS" && mkdir -p "$WS"
"$CLI" -noSplash -workspace "$WS" -application com.ti.ccs.apps.importProject \
    -ccs.location "$SPEC" 2>&1 | tail -n 40
[ -f "$WS/$PROJ/.project" ] || { find "$WS" -maxdepth 2; echo "::error::import did not create $WS/$PROJ"; exit 1; }
ls -la "$WS/$PROJ"

log "Apply Koenkk's patch (SDK sources, this router project, and the shared CC1352P-2 sysconfig outputs)"
cd "$SDK"
SYSCFG=workspace/$PROJ/zr_genericapp.syscfg
INC=(--include='source/*' --include="workspace/$PROJ/*"
     --include="workspace/$ZNP/ti_devices_config.c" --include="workspace/$ZNP/ti_drivers_config.h"
     --include="workspace/$ZNP/ti_radio_config.c" --include="workspace/$ZNP/ti_radio_config.h")
# zr_genericapp.syscfg: COMPILE.md has it opened in CCS, "Minimal Poll Period" touched and saved, which makes SysConfig
# rewrite the SDK's file in its own layout; the patch's hunks for it are against that layout. Headless there is no
# such save, so the same four changes are made below by setting the same properties in the SDK's file.
git apply --ignore-space-change --ignore-whitespace --verbose --exclude="$SYSCFG" "${INC[@]}" "$KPATCH" || {
    echo "::error::Koenkk's patch did not apply; with --reject:"
    git apply --ignore-space-change --ignore-whitespace --reject --verbose --exclude="$SYSCFG" "${INC[@]}" "$KPATCH" || true
    find . -name '*.rej' -exec sh -c 'echo "--- $1"; cat "$1"' _ {} \;
    exit 1; }

log "Koenkk's zr_genericapp.syscfg changes"
cp "$SYSCFG" /tmp/zr_genericapp.syscfg.orig
grep -nE '^(CCFG|NVS1|zstack\.rf)\.|scripting\.(addModule|excludeFromBuild)|^ \* @' "$SYSCFG" || true
# The SDK's file is a script (CCFG is the variable "device", the internal NVS instance "NVS1", Z-Stack "zstack"); the
# saved file Koenkk patched is the flat result of running it. Setting the same properties at the end of the script
# gives the same configuration.
for v in device NVS1 zstack; do
    grep -qE "(var|const|let) +$v *=" "$SYSCFG" || { echo "::error::$SYSCFG has no top-level $v"; exit 1; }
done
cat >> "$SYSCFG" <<'JS'

/* Koenkk's firmware.patch (Z-Stack-firmware coordinator/Z-Stack_3.x.0), its zr_genericapp.syscfg changes: */
/* 1. use the CC1352P-2 SysConfig outputs Koenkk ships (linked from the znp project by the patch) */
scripting.excludeFromBuild("ti_devices_config.c");
scripting.excludeFromBuild("ti_radio_config.c");
scripting.excludeFromBuild("ti_radio_config.h");
scripting.excludeFromBuild("ti_drivers_config.h");
/* 2. DC/DC off */
device.enableDCDC = false;
/* 3. internal NV at 0x50000, 0x6000 bytes (NVOCMP_NVPAGES 3) */
NVS1.internalFlash.regionBase = 0x50000;
NVS1.internalFlash.regionSize = 0x6000;
/* 4. 20 dBm, every channel */
zstack.rf.txPower = "20";
zstack.rf.primaryChannels = [11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26];
JS
diff -u /tmp/zr_genericapp.syscfg.orig "$SYSCFG" || true

log "Apply ZIGMon's change: router-64children.patch"
git apply --verbose "$HERE/router-64children.patch"
grep -n 'NWK_MAX_DEVICE_LIST' source/preinclude.h

log "NWK_MAX_DEVICE_LIST as the router's compile sees it (-DIS_ROUTER -include source/preinclude.h, then nwk_globals.h)"
printf '#include "nwk_globals.h"\nNWK_MAX_DEVICE_LIST_IS NWK_MAX_DEVICE_LIST\n' > /tmp/nwkchk.c
"$TICLANG/bin/tiarmclang" -mcpu=cortex-m4 -E -DIS_ROUTER -DRTR_NWK -DDeviceFamily_CC13X2 -DCC1352P_2 \
    -include source/preinclude.h -I source/ti/zstack/stack/nwk -I source/ti/zstack/stack/sys \
    -I source/ti/zstack/osal -I source/ti/zstack/stack/af -I source/ti/zstack/mac -I source/ti/zstack/stack/zdo \
    -I source/ti/ti154stack/hal/common -I source/ti/ti154stack/common/heapmgr -I source/ti/ti154stack/mac -I source \
    -I "workspace/$PROJ" -I "workspace/$PROJ/Stack/Config" /tmp/nwkchk.c 2>/dev/null | grep NWK_MAX_DEVICE_LIST_IS \
    || "$TICLANG/bin/tiarmclang" -E -dM -DIS_ROUTER -include source/preinclude.h -x c /dev/null | grep NWK_MAX_DEVICE_LIST

if [ -n "${PEEK_FILES:-}" ]; then
    log "Peek (PEEK_FILES): the sources the router CLI is written against"
    cd "$SDK"
    set +e +o pipefail
    timeout 60 find "workspace/$PROJ/Application" "workspace/$PROJ/Common" -maxdepth 3 | sort | head -n 80
    grep -o '<locationURI>[^<]*</locationURI>' "workspace/$PROJ/.project" | sed 's/.*INSTALL_DIR//; s/<.*//' | grep -iE 'zdiag|diag|uart|nwk|zd_|assoc|mt_|zcl_port|zcl_sampleapps|stats' | head -n 80
    grep -o '<listOptionValue[^>]*value="[^"]*"' "workspace/$PROJ/.cproject" | sed 's/.*value="//; s/"$//' | grep -E '^[A-Z_][A-Z0-9_]*(=.*)?$' | sort -u | head -n 120
    for f in $PEEK_FILES; do
        for g in $(timeout 120 find source/ti/zstack source/ti/common examples/rtos/CC1352P_2_LAUNCHXL/zstack/zr_genericapp -name "$f" 2>/dev/null | sort -u | head -n 3); do
            echo "##### FILE $g"; cat -n "$g"
        done
    done
    for pat in $PEEK_GREP; do echo "##### GREP $pat"; timeout 60 grep -rn --include='*.h' --include='*.c' "$pat" source/ti/zstack source/ti/drivers/UART2.h 2>/dev/null | head -n 30; done
    echo "##### ZSTACK.H STRUCTS"
    Z=$(find source/ti/zstack -name zstack.h | head -n1)
    awk '/typedef struct/{buf=""; on=1} on{buf=buf"\n"$0} on && /^} *zstack_(sysNwkInfoReadRsp|ZdoMgmtLqiReq|zdoMgmtLqiRspInd|ZdoMgmtLqiRsp|zdoNeighborLqiItem|devZDOCBReq|bdbZclIdentifyCmdIndReq|bdbStartCommissioningReq|ZdoMgmtLeaveReq|sysResetReq|DevState|LongAddr|zdoNeighborLqiList|bdbResetLocalActionReq)[A-Za-z_]*;/{print buf; on=0} on && /^} *[a-z_A-Z]*;/{on=0}' "$Z"
    grep -n "zstack_DevState\|DevState_\|zstack_ZStatusValues_ZSuccess" "$Z" | head -n 30
    exit 0
fi


log "Build $PROJ (Project -> Build)"
cd "$WS"
"$CLI" -noSplash -workspace "$WS" -application com.ti.ccs.apps.buildProject \
    -ccs.projects "$PROJ" -ccs.buildType full 2>&1 | tee "$OUT/build.log" | tail -n 200
HEX=$(find "$WS/$PROJ" -name "$PROJ.hex" | head -n1)
[ -n "$HEX" ] || { echo "::error::no $PROJ.hex built"; grep -nE 'error|Error' "$OUT/build.log" | head -n 80; exit 1; }
MAP=$(find "$WS/$PROJ" -name "$PROJ.map" | head -n1)

log "Built"
grep -c 'preinclude.h' "$OUT/build.log" | sed 's/^/compile lines using preinclude.h: /' || true
if [ -n "$MAP" ]; then
    grep -nE 'AssociatedDevList|gNWK_MAX_DEVICE_LIST' "$MAP" | head -n 20 || true
    cp "$MAP" "$OUT/"
fi
NAME=CC1352P2_CC2652P_launchpad_router_64children_$(date -u +%Y%m%d)
cp "$HEX" "$OUT/$NAME.hex"
ls -l "$OUT"
sha256sum "$OUT/$NAME.hex"
echo "hex=$OUT/$NAME.hex" >> "${GITHUB_OUTPUT:-/dev/null}"
echo "name=$NAME" >> "${GITHUB_OUTPUT:-/dev/null}"
