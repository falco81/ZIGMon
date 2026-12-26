#!/usr/bin/env bash
# (Pi) An SD card image with the ZIGMon Gateway in it: Raspberry Pi OS Lite (Bookworm, 64-bit) as Raspberry Pi
# publishes it, with install.sh run into it (nothing runs inside the image, so no emulation is needed).
#
#   sudo esp32/linux/pi/image.sh --base raspios-bookworm-arm64-lite.img.xz --bin zigmon-gw --out zigmon-gw-pi.img.xz
#
# Needs root (a loop device and an ext4 mount for the root partition), losetup, sfdisk, mtools (the FAT boot
# partition is written without mounting it), xz. The CI workflow (.github/workflows/pi-image.yml)
# runs it on the official image it downloads; the zigmon-gw.txt template sits on the boot partition, empty.
set -euo pipefail
export MTOOLS_SKIP_CHECK=1
here="$(cd "$(dirname "$0")" && pwd)"
BASE= BIN= OUT=
while [ $# -gt 0 ]; do
  case "$1" in
    --base) BASE="$2"; shift 2 ;;
    --bin) BIN="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    *) echo "unknown option $1"; exit 2 ;;
  esac
done
[ -f "$BASE" ] && [ -x "$BIN" ] && [ -n "$OUT" ] || { echo "usage: image.sh --base <.img[.xz]> --bin <zigmon-gw> --out <.img.xz>"; exit 2; }
work="$(mktemp -d)"
img="$work/zigmon-gw-pi.img"
case "$BASE" in
  *.xz) xz -dc "$BASE" > "$img" ;;
  *) cp "$BASE" "$img" ;;
esac
# the two partitions by their offsets (no partition scanning needed: containers and CI runners alike)
part() {  # part <n> -> "<start bytes> <size bytes>"
  sfdisk --dump "$img" | awk -v n="$1" '/start=/{i++; if (i==n) {gsub(/[,=]/," "); for (k=1;k<=NF;k++) {if ($k=="start") s=$(k+1); if ($k=="size") z=$(k+1)}; print s*512, z*512}}'
}
read -r bs bz <<< "$(part 1)"
read -r rs rz <<< "$(part 2)"
[ -n "$bs" ] && [ -n "$rs" ] && [ -n "$bz" ] || { echo "$BASE: not a two-partition Raspberry Pi OS image"; exit 1; }
lroot="$(losetup --find --show --offset "$rs" --sizelimit "$rz" "$img")"
cleanup() {
  set +e
  umount "$work/root" 2>/dev/null
  losetup -d "$lroot" 2>/dev/null
}
trap cleanup EXIT
mkdir -p "$work/root" "$work/boot"
mount "$lroot" "$work/root"
# the FAT boot partition through mtools (no vfat mount needed): its config.txt out, the changed files back in
fat="$img@@$bs"
mcopy -n -i "$fat" ::config.txt "$work/boot/config.txt" 2>/dev/null || touch "$work/boot/config.txt"
for f in zigmon-gw.txt zigmon-gw.applied.txt; do mcopy -n -i "$fat" "::$f" "$work/boot/$f" 2>/dev/null || true; done
"$here/install.sh" --root "$work/root" --boot "$work/boot" --bin "$BIN"
mcopy -o -i "$fat" "$work/boot/config.txt" ::config.txt
[ -f "$work/boot/zigmon-gw.txt" ] && mcopy -o -i "$fat" "$work/boot/zigmon-gw.txt" ::zigmon-gw.txt
sync
cleanup
trap - EXIT
xz -T0 -6 -c "$img" > "$OUT"
rm -rf "$work"
sha256sum "$OUT" | tee "$OUT.sha256"
