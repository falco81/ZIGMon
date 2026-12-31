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
BASE= BIN= OUT= PKGS= GROW=0
while [ $# -gt 0 ]; do
  case "$1" in
    --packages) PKGS="$2"; shift 2 ;;   # Debian packages put in by apt inside the image (needs qemu-user-static)
    --grow) GROW="$2"; shift 2 ;;       # MB more for the root partition (apt needs room; the Pi grows it to the card later)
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
[ -n "$PKGS" ] && [ "$GROW" = 0 ] && GROW=768
if [ "$GROW" != 0 ]; then
  truncate -s "+${GROW}M" "$img"
  echo ", +" | sfdisk -q --no-reread -N 2 "$img"
fi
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
  for d in dev/pts dev sys proc; do umount "$work/root/$d" 2>/dev/null; done
  umount "$work/root" 2>/dev/null
  losetup -d "$lroot" 2>/dev/null
}
trap cleanup EXIT
mkdir -p "$work/root" "$work/boot"
if [ "$GROW" != 0 ]; then
  e2fsck -fy "$lroot" >/dev/null || true
  resize2fs "$lroot" >/dev/null
fi
mount "$lroot" "$work/root"
if [ -n "$PKGS" ]; then
  # apt inside the image: arm64 binaries run through qemu-user-static (binfmt), resolv.conf for the network
  [ -e /proc/sys/fs/binfmt_misc/qemu-aarch64 ] || { echo "--packages needs qemu-user-static (binfmt qemu-aarch64)"; exit 1; }
  for d in proc sys dev dev/pts; do mount --bind "/$d" "$work/root/$d"; done
  cp --remove-destination /etc/resolv.conf "$work/root/etc/resolv.conf.zgw"
  mv "$work/root/etc/resolv.conf" "$work/root/etc/resolv.conf.keep" 2>/dev/null || true
  cp "$work/root/etc/resolv.conf.zgw" "$work/root/etc/resolv.conf"
  # shellcheck disable=SC2086
  chroot "$work/root" /bin/sh -c "export DEBIAN_FRONTEND=noninteractive; apt-get update -qq && apt-get install -y -qq --no-install-recommends $PKGS && apt-get clean"
  rm -f "$work/root/etc/resolv.conf" "$work/root/etc/resolv.conf.zgw"
  mv "$work/root/etc/resolv.conf.keep" "$work/root/etc/resolv.conf" 2>/dev/null || true
  for d in dev/pts dev sys proc; do umount "$work/root/$d"; done
fi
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
(cd "$(dirname "$OUT")" && sha256sum "$(basename "$OUT")") | tee "$OUT.sha256"
