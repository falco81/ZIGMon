# The gateway for Linux: Raspberry Pi Zero 2 W

The same firmware as the ESP32 boards (`esp32/ZigmonGateway`, compiled unchanged) built as a Linux program, with a thin
platform layer for the Arduino and ESP-IDF calls it makes. Board id `rpi-zero2w` ("Raspberry Pi Zero 2 W",
`GW_BOARD_RPIZERO2W`, `GW_IS_LINUX`). The same web UI, the same ZIGMon protocol (pairing, signed requests, the long
poll), the same CLI.

    esp32/linux/build.sh                               # a native binary (tests): ${TMPDIR:-/tmp}/zigmon-gw-linux/<arch>/zigmon-gw
    CROSS=aarch64-linux-gnu- esp32/linux/build.sh      # the Pi's (64-bit Raspberry Pi OS)

Cross-compiling on Debian/Ubuntu: `apt install g++-aarch64-linux-gnu`. The build fetches Mbed TLS 3.6.7 (what the
ESP32 core ships) from GitHub and builds it once per architecture; ArduinoJson 7 comes from the Arduino library folder
the firmware build uses (`ARDUINOJSON=<dir>` to point elsewhere).

## Layout

| | |
|---|---|
| `include/` | the Arduino and ESP-IDF headers the firmware includes (started from `esp32/tests/stubs`; String is real here) |
| `src/platform.cpp` | `main()` (setup, loop), the data folder, the reset reason, a restart (the process replaces itself), the MAC |
| `src/arduino.cpp` | String, Print, the serial console (stdin/stdout), time, GPIO (the ACT LED), EspClass, IPAddress, mDNS, I2C |
| `src/freertos.cpp` | tasks (POSIX threads), queues, mutexes, notifications, critical sections |
| `src/nvs.cpp` | NVS and Preferences over one file, `$ZGW_DATA/nvs.bin` (written whole: temporary file, fsync, rename) |
| `src/httpd.cpp` | ESP-IDF's HTTP(S) server API: a thread per connection, keep-alive, LRU purge, chunked answers, the async hand-off |
| `src/client.cpp` | WiFiClient, WiFiClientSecure (Mbed TLS, the system's CA store), esp_http_client (redirects, chunked) |
| `src/wifi.cpp` | WiFi: the interface NetworkManager runs (addresses, routes, `iw`, `/proc/net/wireless`), scans and joins by `nmcli` |
| `src/esp_misc.cpp` | timers, randomness, memory (Linux's), errors, partitions/OTA (not this way), ping, SNTP (the system's), promiscuous mode (none) |
| `zigmon-gw.service` | the systemd unit: unprivileged, CAP_NET_BIND_SERVICE, the CLI on the USB gadget's serial port |

## Environment

| | |
|---|---|
| `ZGW_DATA` | the data folder (default `/var/lib/zigmon-gw`): `nvs.bin`, the reset reason, the running mark |
| `ZGW_HTTPS_PORT`, `ZGW_HTTP_PORT` | the ports (default 443 and 80; 0 = no redirect server) |
| `ZGW_IFACE` | the network interface (default: `wlan0`, else the default route's) |
| `ZGW_ACT_LED` | the ACT LED's sysfs folder (default `/sys/class/leds/ACT`; tests point it elsewhere) |

## What works, what is not there yet

Works: boot, settings, the certificate, HTTPS with the web UI, pairing, hello, describe, the long poll, commands and
their result events, config from ZIGMon, the log, the CLI, identify and the status on the ACT LED, silent mode, a
restart, the modules that need no ESP hardware (led, gpio, i2c, onewire, localrules, button, health; ir, rf433 and the
Wi-Fi sniffer are listed and cannot be switched on).

Not yet (each a later milestone): Bluetooth (BlueZ) for the audio module, the BLE modules and the locks; GPIO, I2C and
1-Wire on the 40-pin header; updates (a signed package, from ZIGMon and GitHub); the installer and the SD image.
Not possible on the stock Pi: the Wi-Fi sniffer (brcmfmac has no monitor mode; nexmon's patched firmware might).

Test: `test/review593_pizero.py` builds it and pairs ZIGMon's real code with it.

## The SD card: installer, first start settings, image (`pi/`)

| | |
|---|---|
| `pi/install.sh` | installs it on Raspberry Pi OS Lite (Bookworm, 64-bit): on the Pi itself (`sudo ./install.sh`) or into a mounted image (`--root`, `--boot`) |
| `pi/zigmon-gw.txt` | the first start settings template on the card's boot partition: only `wifi_ssid` and `wifi_password` required, every setting with an example |
| `pi/zigmon-gw-firstboot.py` | reads it as root before the gateway starts (CRLF, BOM, ANSI), applies Wi-Fi (a root-only NetworkManager keyfile), host name, time zone, SSH; hands the gateway its own values (`firstboot.json`, 0600); rewrites the file as `zigmon-gw.applied.txt` with every password blanked |
| `pi/image.sh` | an SD image: Raspberry Pi OS Lite's `.img.xz` with `install.sh` run into it (the root partition on a loop device, the FAT boot partition through mtools) |
| `.github/workflows/pi-image.yml` | builds the image in GitHub Actions from the official image, checked against Raspberry Pi's SHA-256 |

ZIGMon: Settings → Devices → **Raspberry Pi SD card** makes `zigmon-gw.txt` in the browser (nothing typed is sent).
Tests: `test/review593_pizero_firstboot.py` (the reader, the checks, applying into a fake root, install.sh, image.sh on
a small image), `test/review593_pizero_sd_ui.py` (the dialog).
