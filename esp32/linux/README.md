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
| `src/audio_alsa.cpp` | the audio module's I2S calls on ALSA (libasound loaded at run time): the HAT's DAC, bluez-alsa's A2DP and SCO |
| `src/bt_bluez.cpp` | Bluetooth Classic through `bluetoothctl`: scan, pair (pair, trust, connect), forget, the paired list |
| `src/blescan_bluez.cpp`, `include/bluez_advparse.h` | the shared BLE scanner (core_blescan.h): a long-running `bluetoothctl` holds an LE discovery (transport le, duplicate data); its lines become each device's advertisement again for blesense, blepresence, blesniff and bleproxy |
| `src/att_client.cpp`, `src/nimble_bluez.cpp` | a GATT client on the LE L2CAP ATT channel (discovery, reads, writes, notifications, descriptors) behind NimBLE-Arduino 1.4's client API, for yeelock, tuyalock and bleproxy's connections |
| `src/hostinfo.cpp` | the Pi itself for the pages and `mem`: model, RAM, swap, CPU temperature, the SD card, uptimes, the time zone |
| `src/helper.cpp` | requests to the root helper (`pi/zigmon-gw-helper.py`, started by `zigmon-gw-helper.path`); (helper 3) the system files at start (`system-update`) and the System page's Root helper card |
| `pi/sysbundle.py` | (helper 3) the system bundle compiled into the program by build.sh: the helper, its units, the first start reader, the BlueZ policy - an update over the air brings them, the helper checks the program (the release key's signature on firmware.json) and puts them in place |
| `src/pi_hw.cpp`, `src/pi_gfx.cpp` | the Pirate Audio HAT: its buttons (GPIO character device), the ST7789 on spidev, drawing (stb_truetype) |
| `zigmon-gw.service` | the systemd unit: unprivileged, CAP_NET_BIND_SERVICE, the CLI on the USB gadget's serial port |

## Environment

| | |
|---|---|
| `ZGW_DATA` | the data folder (default `/var/lib/zigmon-gw`): `nvs.bin`, the reset reason, the running mark |
| `ZGW_HTTPS_PORT`, `ZGW_HTTP_PORT` | the ports (default 443 and 80; 0 = no redirect server) |
| `ZGW_IFACE` | the network interface (default: `wlan0`, else the default route's) |
| `ZGW_ACT_LED` | the ACT LED's sysfs folder (default `/sys/class/leds/ACT`; tests point it elsewhere) |
| `ZGW_AUDIO_SINK` | tests: sound goes to files in this folder instead of ALSA (`<device>.raw`, the microphone from `in.raw`) |
| `ZGW_BLE_FAKE` | tests: bluetoothctl's discovery lines are read from this file instead (no Bluetooth) |
| `ZGW_GATT_FAKE` | tests: a connection goes to this unix socket (a fake device speaking ATT, `test/fake_gatt.py`) |
| `ZGW_PI_FAKE` | tests: the Pirate Audio HAT faked in this folder (`frame.rgb565`, `backlight`, button lines in `buttons`) |
| `ZGW_REBOOT_SYSTEM` | 1 (the service): Reboot reboots the Pi, Shut down powers it off (logind; the polkit rule allows it) |
| `ZGW_FONT_DIR` | where DejaVuSans.ttf is (default `/usr/share/fonts/truetype/dejavu`) |

## What works, what is not there yet

Works: boot, settings, the certificate, HTTPS with the web UI, pairing, hello, describe, the long poll, commands and
their result events, config from ZIGMon, the log, the CLI (`mem` shows Linux's memory), identify and the status on the
ACT LED, silent mode, Reboot (the whole Pi), Restart the gateway service, Shut down, ping, the modules localrules,
health, led, deck, **audio** (Bluetooth speaker / headset through bluez-alsa, the HAT's DAC) and **pirateaudio**.

**Pirate Audio HAT** (module pirateaudio, on by itself when its DAC is found): switched on it puts
`dtparam=spi=on`, `dtoverlay=hifiberry-dac` and `gpio=25=op,dh` in config.txt through the root helper (reboot once).
Its 240x240 display shows Home (clock, name, Wi-Fi, ZIGMon), Now playing (volume ring), the deck's pages and Gateway
(firmware, RAM, SD card, temperature); A / B the page, X / Y volume or the deck's highlight and run, Y held 1.5 s stops
the sounds, A + Y held identifies. The buttons are the entity `pirateaudio.button` in ZIGMon.

**The 40-pin header**: the gpio module through the kernel's GPIO character device (/dev/gpiochip0, GPIO 0-27; 0/1 are
the HAT ID EEPROM's and refused), i2c on GPIO 2/3 as /dev/i2c-1 (dtoverlay=i2c1 through the root helper, i2c-dev
loaded at boot), onewire through the kernel's w1-gpio on a chosen GPIO (default 4; /sys/bus/w1/devices, w1_therm).
A config.txt change needs one reboot; the module says so.

**Updates**: two slots, $ZGW_DATA/fw/app0 and app1 (app0 is the installed program until an update writes it); the
Firmware page, ZIGMon and GitHub install the arm64 program ZigmonGateway-<version>-linux-rpi-zero2w.bin as on the
ESP: marker, chip linux, board, SHA-256, trial, rollback; the starter goes back after 3 failed starts of an update not
confirmed yet; install.sh resets the boot slot.

**Bluetooth LE** (BlueZ, the Zero 2 W's own radio): blesense (BTHome, Xiaomi, Shelly and the other decoders, as on the
ESP), blepresence, blesniff and bleproxy (Home Assistant's ESPHome API, raw advertisements and connections) hear the
advertisements of one LE discovery, held only while one of them wants it (never a classic inquiry: it starves the
Zero's Wi-Fi). yeelock and tuyalock connect over ATT (an unprivileged L2CAP socket) through the same NimBLE-shaped client
as on the ESP; the RSSI of a connection is the scan's. Not here: blehid and lightremote (they advertise as a peripheral).
ir, rf433 and the board button are left out on the Pi.
Not possible on the stock Pi: the Wi-Fi sniffer (brcmfmac has no monitor mode; nexmon's patched firmware might).

Tests: `test/review593_pizero.py` (paired with ZIGMon's real code), `review593_pizero_audio.py`,
`review593_pizero_sys.py`, `review593_pizero_pirate.py`, `review593_pizero_ble.py` (a BTHome sensor, the sniffer,
presence, a Yeelock and a Tuya lock against `test/fake_gatt.py`, the proxy's raw advertisements), `review593_pizero_firstboot.py`, `review593_pizero_update.py`, `review593_pizero_header.py`; host test `tests/test_pirate.cpp`.

## The SD card: installer, first start settings, image (`pi/`)

On Windows, ZIGMon Notifier writes the card itself (its menu: Raspberry Pi SD card; windows/README.md): the newest
image from the release (the CI's `.img.gz` asset) or a file, only to a microSD card in a USB reader, with zigmon-gw.txt.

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
