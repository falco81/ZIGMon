#!/usr/bin/env bash
# (Pi) Install the ZIGMon Gateway on Raspberry Pi OS Lite (Bookworm, 64-bit), on the Pi itself or into an SD image.
#
#   sudo ./install.sh                                   on a running Pi: installs, enables and starts it
#   sudo ./install.sh --root /mnt/rootfs --boot /mnt/rootfs/boot/firmware     into a mounted image (image.sh does this)
#
# Puts in place: /opt/zigmon-gw/zigmon-gw (the program next to this script, or --bin), the first start reader
# (zigmon-gw-firstboot.py: the SD card's zigmon-gw.txt), their systemd units (enabled), the zigmon-gw system user, a
# udev rule giving it the green ACT LED, a polkit rule letting it ask NetworkManager to join a Wi-Fi network, the USB
# gadget serial console (dtoverlay=dwc2 in config.txt, g_serial), and the zigmon-gw.txt template on the boot partition
# when none is there. Running it again changes nothing that is already right (no duplicate lines).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
ROOT=/
BOOT=/boot/firmware
BIN="$here/zigmon-gw"
while [ $# -gt 0 ]; do
  case "$1" in
    --root) ROOT="$2"; shift 2 ;;
    --boot) BOOT="$2"; shift 2 ;;
    --bin) BIN="$2"; shift 2 ;;
    *) echo "unknown option $1"; exit 2 ;;
  esac
done
live=0
[ "$ROOT" = "/" ] && live=1
[ "$(id -u)" = 0 ] || { echo "run it as root (sudo)"; exit 1; }
[ -x "$BIN" ] || { echo "no program at $BIN (--bin <path>)"; exit 1; }
[ -d "$BOOT" ] || { echo "no boot partition at $BOOT (--boot <dir>)"; exit 1; }
R="${ROOT%/}"

install -d -m 0755 "$R/opt/zigmon-gw"
install -m 0755 "$BIN" "$R/opt/zigmon-gw/zigmon-gw"
install -m 0755 "$here/zigmon-gw-firstboot.py" "$R/opt/zigmon-gw/zigmon-gw-firstboot.py"
install -m 0755 "$here/zigmon-gw-helper.py" "$R/opt/zigmon-gw/zigmon-gw-helper.py"
# BlueZ for the zigmon-gw user (Raspberry Pi OS lets only root use org.bluez)
install -d -m 0755 "$R/etc/dbus-1/system.d"
install -m 0644 "$here/zigmon-gw-bluez.conf" "$R/etc/dbus-1/system.d/zigmon-gw-bluez.conf"
install -d -m 0755 "$R/etc/systemd/system/multi-user.target.wants"
install -m 0644 "$here/../zigmon-gw.service" "$R/etc/systemd/system/zigmon-gw.service"
install -m 0644 "$here/zigmon-gw-firstboot.service" "$R/etc/systemd/system/zigmon-gw-firstboot.service"
install -m 0644 "$here/zigmon-gw-helper.path" "$R/etc/systemd/system/zigmon-gw-helper.path"
install -m 0644 "$here/zigmon-gw-helper.service" "$R/etc/systemd/system/zigmon-gw-helper.service"
for u in zigmon-gw zigmon-gw-firstboot; do
  ln -sfn "/etc/systemd/system/$u.service" "$R/etc/systemd/system/multi-user.target.wants/$u.service"
done
ln -sfn /etc/systemd/system/zigmon-gw-helper.path "$R/etc/systemd/system/multi-user.target.wants/zigmon-gw-helper.path"

# the system user (useradd --root works on an image without running anything inside it)
if ! grep -q '^zigmon-gw:' "$R/etc/passwd"; then
  if [ "$live" = 1 ]; then
    useradd --system --home-dir /var/lib/zigmon-gw --no-create-home --shell /usr/sbin/nologin --user-group zigmon-gw
  else
    useradd --root "$R" --system --home-dir /var/lib/zigmon-gw --no-create-home --shell /usr/sbin/nologin --user-group zigmon-gw
  fi
fi
# its groups, those the image has: the USB console (dialout), Bluetooth (BlueZ's D-Bus policy), sound (ALSA), the header
for g in dialout bluetooth audio gpio i2c spi; do
  if grep -q "^$g:" "$R/etc/group" && ! grep -qE "^$g:[^:]*:[^:]*:(.*,)?zigmon-gw(,|$)" "$R/etc/group"; then
    if [ "$live" = 1 ]; then usermod -aG "$g" zigmon-gw; else usermod --root "$R" -aG "$g" zigmon-gw; fi
  fi
done
install -d -m 0700 "$R/var/lib/zigmon-gw"
uid="$(awk -F: '$1=="zigmon-gw"{print $3}' "$R/etc/passwd")"
gid="$(awk -F: '$1=="zigmon-gw"{print $4}' "$R/etc/passwd")"
chown "$uid:$gid" "$R/var/lib/zigmon-gw"
install -d -m 0700 -o "$uid" -g "$gid" "$R/var/lib/zigmon-gw/helper"
# a new install's program is the one that runs: the boot slot an update set is reset (its files stay until overwritten)
rm -f "$R/var/lib/zigmon-gw/fw/boot" "$R/var/lib/zigmon-gw/fw/valid" "$R/var/lib/zigmon-gw/fw/tries"

# the ACT LED for the zigmon-gw group (identify, the status, silent mode)
install -d -m 0755 "$R/etc/udev/rules.d"
cat > "$R/etc/udev/rules.d/90-zigmon-gw-led.rules" <<'RULES'
# ZIGMon Gateway: the green ACT LED is the gateway's status LED (identify, silent mode)
SUBSYSTEM=="leds", KERNEL=="ACT", RUN+="/bin/chgrp zigmon-gw /sys%p/brightness /sys%p/trigger", RUN+="/bin/chmod g+w /sys%p/brightness /sys%p/trigger"
RULES

# NetworkManager for the zigmon-gw user: joining a Wi-Fi network from the gateway's web page
install -d -m 0755 "$R/etc/polkit-1/rules.d"
cat > "$R/etc/polkit-1/rules.d/50-zigmon-gw.rules" <<'RULES'
// ZIGMon Gateway: its service may change Wi-Fi networks (the gateway's web page, Network)
polkit.addRule(function(action, subject) {
  if (subject.user == "zigmon-gw" && action.id.indexOf("org.freedesktop.NetworkManager.") == 0) {
    return polkit.Result.YES;
  }
});
// ... and reboot or power off the Pi (the gateway's Reboot and Shut down)
polkit.addRule(function(action, subject) {
  if (subject.user == "zigmon-gw" && (action.id == "org.freedesktop.login1.reboot" ||
      action.id == "org.freedesktop.login1.reboot-multiple-sessions" || action.id == "org.freedesktop.login1.power-off" ||
      action.id == "org.freedesktop.login1.power-off-multiple-sessions")) {
    return polkit.Result.YES;
  }
});
RULES

# Bluetooth audio: bluez-alsa as an A2DP source (to a speaker) and the audio gateway end of HFP/HSP (a headset's
# microphone); its packages are put in by apt on a running Pi, by image.sh --packages into an image
install -d -m 0755 "$R/etc/systemd/system/bluealsa.service.d"
cat > "$R/etc/systemd/system/bluealsa.service.d/zigmon-gw.conf" <<'CONF'
# ZIGMon Gateway: play to a Bluetooth speaker, record from a headset
[Service]
ExecStart=
ExecStart=/usr/bin/bluealsa -p a2dp-source -p hfp-ag -p hsp-ag
CONF

# the journal kept across reboots (/var/log/journal): what happened before a hang or a reboot can be read afterwards
install -d -m 2755 "$R/var/log/journal"
# Wi-Fi power saving off (NetworkManager): the Zero's shared Wi-Fi/Bluetooth chip keeps the link better while Bluetooth
# scans or plays
install -d -m 0755 "$R/etc/NetworkManager/conf.d"
printf "[connection]\nwifi.powersave = 2\n" > "$R/etc/NetworkManager/conf.d/zigmon-gw-wifi-powersave.conf"

# ping from the gateway's Network page (an unprivileged ICMP socket)
install -d -m 0755 "$R/etc/sysctl.d"
echo "net.ipv4.ping_group_range = 0 2147483647" > "$R/etc/sysctl.d/90-zigmon-gw-ping.conf"

# the USB gadget serial console: the Pi's USB data port plugged into a PC shows a serial port with the gateway's CLI
install -d -m 0755 "$R/etc/modules-load.d"
printf "g_serial\ni2c-dev\n" > "$R/etc/modules-load.d/zigmon-gw.conf"   # (Pi) the USB console; /dev/i2c-1 for the I2C module
cfg="$BOOT/config.txt"
touch "$cfg"
if ! grep -qE '^\s*dtoverlay=dwc2(,|\s*$)' "$cfg"; then
  printf '\n# ZIGMon Gateway: the USB gadget serial console\n[all]\ndtoverlay=dwc2\n' >> "$cfg"
fi
# no login prompt on that port: it is the gateway's CLI
ln -sfn /dev/null "$R/etc/systemd/system/serial-getty@ttyGS0.service"

# the first start settings template, unless the card already has a file
if [ ! -f "$BOOT/zigmon-gw.txt" ] && [ ! -f "$BOOT/zigmon-gw.applied.txt" ]; then
  sed 's/$/\r/' "$here/zigmon-gw.txt" > "$BOOT/zigmon-gw.txt"   # Windows line ends: Notepad shows it right
fi

if [ "$live" = 1 ]; then
  # the packages Bluetooth audio needs, when they are not there yet (and the network is)
  # and the font the Pirate Audio HAT's display draws with
  if ! command -v bluealsa >/dev/null 2>&1 || [ ! -f /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf ]; then
    apt-get update -qq && apt-get install -y -qq bluez bluez-alsa-utils libasound2-plugin-bluez fonts-dejavu-core \
      || echo "packages could not be installed now: sudo apt install bluez-alsa-utils libasound2-plugin-bluez fonts-dejavu-core"
  fi
  sysctl -q -p /etc/sysctl.d/90-zigmon-gw-ping.conf || true
  systemctl reload dbus 2>/dev/null || true       # the BlueZ policy above
  systemctl restart systemd-journald 2>/dev/null || true   # the persistent journal from now on
  iw dev wlan0 set power_save off 2>/dev/null || true      # now; NetworkManager keeps it off from its next start
  rfkill unblock bluetooth 2>/dev/null || true    # the radio starts soft-blocked on Raspberry Pi OS; systemd-rfkill keeps this
  bluetoothctl power on >/dev/null 2>&1 || true
  systemctl daemon-reload
  systemctl restart bluealsa.service 2>/dev/null || true
  udevadm control --reload || true
  udevadm trigger --subsystem-match=leds || true
  modprobe g_serial 2>/dev/null || true
  systemctl enable zigmon-gw.service zigmon-gw-firstboot.service
  systemctl enable --now zigmon-gw-helper.path
  [ -f "$BOOT/zigmon-gw.txt" ] && grep -qE '^\s*wifi_ssid\s*=\s*\S' "$BOOT/zigmon-gw.txt" && systemctl start zigmon-gw-firstboot.service || true
  systemctl restart zigmon-gw.service
  echo "ZIGMon Gateway installed and running: https://$(hostname).local  (the USB serial console needs a reboot the first time)"
else
  echo "ZIGMon Gateway installed into $ROOT"
fi
