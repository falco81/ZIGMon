# ZIGMon ESP32 Gateway

An ESP32 on your Wi-Fi that ZIGMon pairs with, detects and controls. Its features come as
**modules**; the first one is **Yeelock**, which opens Xiaomi Yeelock drawer and cabinet locks
over Bluetooth LE, several locks per gateway. The second is the **Status LED**: the board's RGB
LED, off by default, a status signal or a colour from ZIGMon, and **Identify** to find the board
(section 8a). Firmware 1.0.2: network, time and the network tests (section 8b). Firmware
**1.0.3**: updates over the network, from ZIGMon or the web UI, with an automatic rollback, and
every setting set from ZIGMon (section 8c). Firmware **1.1.0**: every module can be switched on
or off, and four new modules, all off until you switch them on: **BLE sensors** (thermometers and
plant sensors read passively) and **BLE presence** (who is home, by tags and iBeacons, section
8d); **Infrared** (AC units as thermostats, learned remote buttons) and **433 MHz** (remote
sockets, doorbells, PIR and door sensors; a CC1101 or a plain OOK pair, section 8e). Yeelock
commands react much sooner (section 11). **Board profiles:** the same firmware for the SMLIGHT
**SLZB-06Mg26U** - on Ethernet (W5500, PoE), its Zigbee radio kept in reset (section 16). Firmware **1.2.0**: **Light remotes** - lamps of 2.4 GHz remotes, cloned (the original remote
keeps working and updates the state) or paired with an ID of the gateway's own; BLE lamps with the
ESP32 alone, Mi-Light and other 2.4 GHz remotes with an nRF24L01+ (section 8f). Firmware **1.3.0** also brings GPIO (relays,
contacts, buttons, a dimmer, an analog input, meter pulses), I2C sensors, 1-Wire thermometers and local rules,
all off until switched on (section 8h); up to five Wi-Fi networks, a full backup and restore of the configuration,
a weekly reboot, a connectivity watchdog and safe mode (section 8i).

- **Secure:** HTTPS only, with a certificate the ESP makes for itself (ZIGMon pins its
  fingerprint); every ZIGMon request and every answer is signed (HMAC-SHA256, replay-proof);
  the web page has a PBKDF2-hashed admin password, sessions, CSRF tokens and a lockout.
- **Modular, with autodetect:** ZIGMon asks the gateway what it has (`/zigmon/v1/describe`) and
  shows whatever entities its modules expose, with no change in ZIGMon for a new module.
- **Everything on board:** a phone-friendly web UI, a serial CLI, settings in flash (NVS).

The wire protocol is [`PROTOCOL.md`](PROTOCOL.md) (protocol v1). Czech instructions:
[`NAVOD.md`](NAVOD.md).

> The Yeelock protocol is unofficial (community reverse engineering, credited below). Test the
> locks with the gateway before you rely on it, and keep a key.

Contents: [1 Hardware](#1-hardware) · [2 Arduino IDE](#2-arduino-ide-board-and-libraries) ·
[3 Flash](#3-flash) · [4 Wi-Fi from the CLI](#4-wi-fi-from-the-serial-cli) ·
[5 Password](#5-the-admin-password) · [6 Web UI](#6-open-the-web-ui) ·
[7 Locks](#7-add-the-locks) · [8 ZIGMon](#8-pair-with-zigmon) ·
[8a Status LED](#8a-the-status-led-and-identify) ·
[8c Updates](#8c-firmware-updates-and-remote-configuration-103) ·
[8d BLE sensors and presence](#8d-modules-on-and-off-ble-sensors-and-ble-presence-110) ·
[8e IR and 433 MHz](#8e-infrared-and-433-mhz-110) ·
[8g Firmware 1.3.0](#8g-firmware-130-the-board-button-health-the-data-partition-downloads-the-core-dump-ble-complete) ·
[8h GPIO, I2C, 1-Wire, local rules](#8h-gpio-i2c-sensors-1-wire-and-local-rules-130) ·
[8i Wi-Fi networks, backup, recovery](#8i-more-wi-fi-networks-backup-and-restore-restarts-and-recovery-130) · [9 CLI](#9-the-serial-cli) ·
[10 Factory reset](#10-factory-reset) · [11 Troubleshooting](#11-troubleshooting) ·
[12 Security](#12-security-notes) · [13 New modules](#13-writing-a-new-module) ·
[14 Developing](#14-developing-and-tests) · [14a The released build](#14a-the-released-build-esp32dist) ·
[15 Credits](#15-credits) · [16 SLZB-06Mg26U](#16-the-smlight-slzb-06mg26u-ethernet-poe) ·
[17 The EFR32 as a second radio](#17-the-efr32-as-a-second-radio-slzb-06mg26u-module-efr32radio)

## 1. Hardware

| | |
|---|---|
| **Primary target** | **ESP32-S3-N16R8** dev board: 16 MB flash, 8 MB octal PSRAM, BLE 5 |
| Also works | classic ESP32 with PSRAM (WROVER), ESP32-C3 (anything with BLE and 4 MB+ flash), built from the sources |
| Power | USB 5 V, permanently; place it within ~5-10 m of the locks |

The S3 and C3 have **BLE 5 only (no Classic Bluetooth)**. That is all the gateway needs: Yeelock
is a BLE device and NimBLE is a BLE-only stack. The firmware uses the PSRAM for its big buffers
(event and log history, JSON) and falls back to internal RAM on boards without it.

## 2. Arduino IDE: board and libraries

1. Arduino IDE 2.x: *File > Preferences > Additional boards manager URLs*:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
2. *Tools > Board > Boards Manager*: install **esp32 by Espressif Systems**, version **3.x**
   (3.0.0 or newer; the firmware targets the ESP-IDF 5 APIs of core 3.x). Core 2.x is not
   supported (see the notes in `core_https.h`, `core_cert.cpp`). The released builds are made
   with **3.3.13** (section 14a).
3. *Tools > Manage Libraries* (Library Manager), install exactly:

   | Library Manager name | Version | Why |
   |---|---|---|
   | **NimBLE-Arduino** by h2zero | **2.x** (the current one) or **1.4.x** | BLE. Both work: the calls that differ go through `core_nimble.h`. |
   | **ArduinoJson** by Benoit Blanchon | **7.4.2** (any 7.x) | JSON with size caps and filters |
   | **IRremoteESP8266** by David Conran, Sebastien Warin, Mark Szabo, Ken Shirriff | **2.9.0** (not 2.8.6, **see the note**) | (1.1.0) the `ir` module: IRsend, IRrecv, IRac |
   | **rc-switch** by sui77 | **2.6.4** | (1.1.0) the `rf433` module: 433 MHz fixed codes |
   | **SmartRC-CC1101-Driver-Lib** by LSatan | **2.5.7** (any 2.5.x) | (1.1.0) the `rf433` module's CC1101 |
   | **RF24** by TMRh20 | **1.4.11** (any 1.4.x) | (1.2.0) the `lightremote` module's nRF24L01+. **No longer used since 1.3.0** (the module has its own driver, `lr_nrf24.h`); still pinned so that an older checkout builds |

   **IRremoteESP8266 and core 3.x.** The library supports the ESP32-S3 (IRsend bit-bangs the
   carrier, IRrecv uses a GPIO interrupt and a hardware timer). **2.8.6 does not build on core
   3.x** (checked with 3.3.13: *Verify* stops in `IRrecv.cpp` at `timerAlarmEnable`,
   `timerBegin`, `timerAlarmWrite`, `timerAttachInterrupt` - the timer API changed in core 3).
   **2.9.0** builds and is what the released firmware is built with: in the Library Manager pick
   2.9.0 (or newer) in the version list. Nothing else in the firmware depends on the version.
   **Flash size:** IRac brings in every AC protocol (about 300-400 KB). The S3's 6 MB app slot
   has room; on a classic ESP32 or a C3 with 1.9 MB app slots it may not fit - set
   `GW_WITH_IR 0` in `gw_config.h` (the `ir` module is then listed but cannot be switched on),
   or trim the library's protocols (`_IR_ENABLE_DEFAULT_` in `IRremoteESP8266.h`).
   `GW_WITH_RF433 0` likewise builds without rc-switch and the CC1101 library.

   Everything else comes with the core: WiFi, Preferences, ESPmDNS, mbedTLS,
   esp_https_server / esp_http_server, esp_http_client and the certificate bundle, esp_random.
4. *Tools* menu for the **ESP32-S3-N16R8**:

   | Setting | Value |
   |---|---|
   | Board | **ESP32S3 Dev Module** |
   | Flash Size | **16MB (128Mb)** |
   | PSRAM | **OPI PSRAM** |
   | Partition Scheme | **Custom**: it uses the sketch's partitions.csv (2 × 6 MB app slots); the IDE then allows any size up to the flash (our build keeps the images ≤ 6 MB, the slot). The 4 MB default's 1.2 MB says "Sketch too big" |
   | USB CDC On Boot | **Enabled** if you use the native USB port for the CLI, **Disabled** if you use the UART port (see below). The released build (section 14a) is **Disabled**: after an update from GitHub or ZIGMon's built-in firmware the CLI is on the UART port |
   | Upload Speed | **921600** |
   | CPU Frequency | 240 MHz |
   | Core Debug Level | None |

   **The partition table is the sketch's own `partitions.csv`** (in `esp32/ZigmonGateway/`, next to
   the `.ino`; the source package for Arduino IDE has it too). Arduino core 3.x takes a
   `partitions.csv` in the sketch folder over the *Partition Scheme* menu, so every upload over USB
   writes this table: NVS and otadata where they always were, `app0`/`app1` 6 MB each, a FAT
   partition (not used by the firmware) and the coredump. The release images stay ≤ 6 MB (the
   slot); they may be over 3 MB, so a gateway still on the old 2 × 3 MB layout must be moved to
   this one once over USB (section 8c).

   Other boards: classic ESP32 = "ESP32 Dev Module", ESP32-C3 = "ESP32C3 Dev Module". **Delete
   `partitions.csv` from the sketch folder first**: it is for a 16 MB flash, and the core would
   write it over whatever the menu says. Then choose
   Partition Scheme **"Minimal SPIFFS (1.9MB APP with OTA)"** (two app slots: updates over the
   network work, section 8c); the firmware is about 1.6-1.9 MB, more than the default 1.2 MB app
   slot. "Huge APP (3MB No OTA/1MB SPIFFS)" fits too, but then the gateway cannot update itself.
   **Keep the scheme you chose:** an update over the network never changes it.

**The two USB ports of an S3 board.** Most N16R8 boards have two USB-C sockets:

- **"USB"** (native USB of the S3, GPIO 19/20). The serial CLI appears here only with
  *USB CDC On Boot: Enabled*. Uploading works here too (if an upload fails, hold BOOT, tap
  RESET, release BOOT, upload again).
- **"COM"** / **"UART"** (a USB-serial chip wired to UART0). The CLI appears here with
  *USB CDC On Boot: Disabled*. This is the simplest choice: flash and use the CLI on the same
  port, no BOOT button needed.

Pick one and set *USB CDC On Boot* to match; with the wrong setting the board runs fine but the
serial monitor stays silent.

## 3. Flash

1. Open `esp32/ZigmonGateway/ZigmonGateway.ino` in the Arduino IDE (the folder's other `.h` /
   `.cpp` files open as tabs; `web/` holds the web UI's sources, already embedded in
   `web_assets.h`).
2. Choose the board settings above and the port, then **Upload**.
3. Open *Tools > Serial Monitor* at **115200** baud, line ending **"Newline"** (or "Both NL &
   CR"). On the first boot the gateway generates its key and certificate (a few seconds), then
   prints the CLI prompt `zgw>`.

## 4. Wi-Fi from the serial CLI

```
zgw> wifi scan
zgw> wifi set "My Home Wi-Fi" mypassword
zgw> status
```

Quote an SSID with spaces. The password is echoed as `*` while you type it and never printed.
`status` shows the IP address and the name `zigmon-gw-xxxxxx.local`. A fixed address:
`wifi static 192.168.1.50 255.255.255.0 192.168.1.1 [dns]`; back to DHCP: `wifi dhcp`. DNS, NTP,
the time zone and the rest: section 8b.

## 5. The admin password

The web UI does nothing until a password is set. Either in the CLI:

```
zgw> password
New admin password: ************
Repeat it: ************
```

or on the web UI's first-run page, which is open only for **10 minutes after a boot** (or after
the CLI command `webinit`). 8-64 characters; it is stored only as PBKDF2-HMAC-SHA256
(10 000 rounds, random salt).

## 6. Open the web UI

1. Browse to `https://zigmon-gw-xxxxxx.local/` (or `https://<IP>/`). `http://` redirects.
2. The browser warns that the certificate is not trusted: the gateway made it itself. Before
   you accept it, **compare the fingerprint**: run `fingerprint` in the CLI and compare it
   with the certificate's SHA-256 fingerprint in the browser (click the warning / the padlock >
   certificate details). If they match, accept.
3. Log in. Five wrong passwords lock the login for 60 s, doubling up to an hour.
4. (1.15.5, ZIGMon 5.94.0) From ZIGMon you need no password: **Web page** on a paired gateway's tile or in its
   sheet (Settings → Devices, an administrator's) opens this page already signed in. ZIGMon asks the gateway over
   its signed API for a one-time sign-in (32 random bytes, valid 30 s, used once, kept in RAM only) and opens
   `https://<address>/#sso=<token>`; the page takes it out of the address bar at once and trades it for an ordinary
   session (the log says `web login via ZIGMon`). Typing the address yourself still asks for the password, and a
   used or expired sign-in shows the password login with a note. Wrong sign-ins count as wrong passwords.
   PROTOCOL.md section 27.

Pages: **Overview** (Wi-Fi, time, ZIGMon, modules, recent activity), **Wi-Fi** (scan,
choose), **Network** (address, DNS, hostname, radio, time, network tests: section 8b), **ZIGMon**
(pair, fingerprint, unpair), one page per **module**, and **System** (memory, names, password,
log, reboot, factory reset). (1.1.1) System's **Storage** card shows the flash (size, mode, speed),
a map of its partitions and the partition table (label, type/subtype, offset, size), each app slot
(running, next update, the version and the image's size against the slot, valid / on trial /
invalid), NVS entries used of total and the namespaces, and the data partition's size (the FAT
partition is "not used": the firmware mounts no file system); ZIGMon gets the same in
`GET /zigmon/v1/firmware` (PROTOCOL.md 10.5). The layout fills a wide screen (up to 1400 px, centred) and becomes a
single column on a phone. On a module's page each entity has a control of its type: a choice
for a `select`, a slider for a `number`, a toggle for a `switch`.

## 7. Add the locks

Each lock needs its **serial number** (S/N: on its label, and in its BLE name `EL_<SN>`) and its
**`ble_sign_key`**, a secret the Yeelock app gets from the Yeelock cloud when the lock is added
to your account. Whoever has the key and is in BLE range can open the lock, so treat it like a
physical key. On the **Yeelock** page, *Add lock* offers four ways:

- **Account: import from my Yeelock account.** Enter the phone's country code (e.g. `420`,
  without `+`), the phone number (without the country code) and the Yeelock password. The
  gateway logs in to `api.yeeloc.com` **once, from the ESP**, over verified HTTPS (the
  certificate bundle of the core; there is no insecure fallback), lists your locks with
  "in range" / "not in range", and saves only the ones you tick. The password and the access
  token live only in RAM for the two requests and are wiped; the fetched keys are wiped from
  RAM after 10 minutes. Rate-limited to 5 tries per 10 minutes. CLI:
  `yeelock fetch 420 123456789` (asks the password without echo), then
  `yeelock import <SN>... | all`.
- **Scan:** a BLE scan lists nearby `EL_*` locks with their signal, marks those already added
  and those found in your account. Pick one to fill the S/N, then paste the key.
- **By hand:** name, S/N and the key in hex (8-32 bytes; spaces or `:` are fine). CLI:
  `yeelock add "Front drawer" <SN> <signkeyhex>`.
- **Key file** (Yeelock 1.2.0): `zigmon-yeelock-keys.json`, made on a computer by
  `python tools/yeelock_key_dump.py` (it asks for the dialling code, the phone number and the password, logs in to
  `api.yeeloc.com` exactly as the gateway's import does and writes each lock's name, S/N and sign key; it installs
  what it needs by itself). The tab is the Tuya locks' one: drop the file on its drop zone, click it, or paste the
  text; the page reads it in the browser and sends only each lock's name, S/N and key. A record that is not a lock
  (a bad S/N or key) refuses the file and says which. The locks are listed to tick; one already added is not ticked
  (tick it to replace its key). The Yeelock cloud's own lock list (`lock_name`, `lock_sn`, `ble_sign_key`) is read
  too. The file holds the keys: keep it like a key and delete it once the locks are added.

The manual way never contacts any cloud. If you prefer to fetch the key on a PC, the tool this
firmware's protocol knowledge comes from does it:
[aso824/yeehack](https://github.com/aso824/yeehack): `python3 yeehack.py fetch`, and it can
test the key from the PC (`yeehack.py do unlock <SN> <key>`).

**Every new lock (or new key) is checked right away:** the gateway connects, reads the battery
and sends only a time-sync packet. It never unlocks as a test. A wrong key shows as a red
*"Wrong sign key"* banner on the lock's card (the lock answered `TX_SIGN_INVALID`); "reachable,
key OK" means all is well. The *Check* button repeats it.

Each lock card shows the state (derived from the lock's own `UNLOCK_CMP` / `LOCK_CMP`
notifications), battery, signal, the last action and its result, and the buttons **Open**
(unlock, then the lock re-locks itself), **Unlock**, **Lock** and **Refresh** (battery). Open
and Unlock ask for confirmation. Settings: scan time, connect timeout, battery check interval.

The clock must be set for Yeelock commands: NTP sets it when there is internet; otherwise ZIGMon
sets it with its first signed request, or *Use this browser's time* on the Overview page.

**A lock's own switch** (Yeelock 1.2.0, Tuya locks 1.3.0): each lock card has a switch (and *Edit* an *On* field).
Off, the gateway leaves the lock alone - no command, no check, no battery reading, no scan for it, a connection kept
open for it is closed - and ZIGMon does not see it: it is not described, has no state, and a command to it is
answered 404. Its card stays, greyed, with *Off*, *Edit* and *Delete*; its settings and keys are kept (NVS), across
restarts. ZIGMon keeps the lock's device, marked switched off - no alert, no "gone" warning; Detect lists it under
*No longer on* as switched off - and switched on again it is the same device, with its history, deck keys, rules and
scenes. CLI: `yeelock item <id> on|off`, `tuyalock item <id> on|off`.

### Tuya locks (`tuyalock`, firmware 1.4.0, imports 1.4.1)

A module of its own beside Yeelock, **off until you switch it on** (Modules). It drives the Bluetooth furniture
and cabinet locks sold for the **Smart Life / Tuya Smart** app, up to 10 per gateway, **locally**: no Tuya
cloud, no Tuya gateway. To ZIGMon and the Stream Deck each is a lock like a Yeelock (`tuyalock.<id>`, type
`lock`): the same lock card, the same **Control** key, the same confirmation for Open and Unlock.

Each lock needs three things:

- its **uuid** - *Scan* on the Tuya locks page reads it from the lock's advertisement (touch the lock to wake it
  first) and fills it in;
- its **local_key** and its **device id** - Tuya keeps them in its cloud. *Add lock* offers four ways
  (firmware 1.4.1):
  - **Tuya cloud** - the import, like Yeelock's. Once, at [iot.tuya.com](https://iot.tuya.com): *Cloud →
    Development → Create Cloud Project* (the data centre of your Smart Life account, e.g. Central Europe; the
    API services *IoT Core* and *Authorization*), then *Devices → Link App Account → Add App Account* and scan
    its **QR code** with the Smart Life app's scanner. Put the project's **Access ID** and **Access
    Secret** (*Overview*) into the *Tuya cloud* tab: the gateway asks Tuya's documented OpenAPI (verified HTTPS)
    for the linked account's devices, lists the locks first, and you tick the ones to add. The secret is used for
    these requests only and never stored; the fetched keys stay in RAM for 10 minutes at most, only the ones you
    add are saved. At most 5 fetches per 10 minutes.
  - **Key file** - a file made on a computer: `devices.json` from `python -m tinytuya wizard`, the JSON the API
    Explorer shows (*Device Management → Query device details*), or the Tuya lock kit's cloud dump. The page reads
    it in the browser and sends only each device's name, id, local_key, uuid and category. Drop the file on the
    tab's drop zone, click it to choose the file, or paste the file's text (firmware 1.4.2).
  - **Scan** fills in the uuid, **By hand** takes the rest.
  - Not a way: listening to the lock over Bluetooth. The local_key never crosses the air - the app and the lock
    only send what it encrypts - so a capture can't give it. (The Tuya lock kit's capture tools decrypt a capture
    when you already have the key: for diagnosis, not to get it.)

  The lock stays paired in Smart Life and works from the app and from the gateway alike. Bluetooth takes one
  connection at a time: while the gateway talks to the lock (a few seconds) the phone waits, and the other way
  round. Removing the lock from Smart Life and adding it again gives it a new local_key: a check then says
  *Wrong key* - import it again. The gateway never unbinds, resets or updates a lock - those commands are not in
  the firmware at all.

Whoever has the local_key and is in Bluetooth range can open the lock: treat it like a physical key. It is kept
in the gateway's NVS, shown as its last two characters at most, never logged, and goes into a backup only in its
sealed part.

**Opens with.** Which datapoint opens a lock differs per product:

- **Auto** (as it comes): the first check reads what the lock reports and picks one of the two below;
- **ble_unlock_check** (DP 71 = true): the furniture locks that lock themselves again - *Open* and *Unlock* do
  the same, there is no *Lock*;
- **automatic_lock** (DP 33, its state in DP 47 `lock_motor_state`): locks that are locked and unlocked by
  command; *Open* unlocks, waits 5 s and locks again;
- **Custom**: the unlock and lock datapoints, their type and values, a state datapoint, set by hand.

**Every new lock (or new key) is checked right away:** the gateway connects, logs in with the keys, asks for the
lock's status and lists the datapoints it reported (`8=95 47=1 ...`) - it never unlocks as a test. A wrong
local_key shows as *Wrong key*; the check's message also says what Auto chose. The battery comes from DP 8
(`residual_electricity`; another one can be set).

CLI: `tuyalock add "Bedroom drawer" <uuid> <device_id> <local_key>`, `tuyalock list`, `tuyalock scan`,
`tuyalock check <id>`, `tuyalock do <id> open|unlock|lock|battery`, `tuyalock del <id>`.

> The Tuya BLE protocol is not published as such: the module follows
> [PlusPlus-ua/ha_tuya_ble](https://github.com/PlusPlus-ua/ha_tuya_ble) and its forks (MIT). It was tested
> against byte vectors of that implementation, not against a lock of every product: when a lock refuses
> the command, *Check* shows the datapoints it has, and **Custom** sets the right one.

## 8. Pair with ZIGMon

1. Web UI > **ZIGMon** > **Pair with ZIGMon** (or the CLI `pair`): a **6-digit code**, valid
   10 minutes, single use.
2. In ZIGMon: **Settings > Devices > ESP32 gateways > Add**: the gateway's address and the code.
3. ZIGMon shows the certificate fingerprint: check it matches the one on the gateway's ZIGMon
   page (or `fingerprint` in the CLI), then confirm.
4. ZIGMon detects the modules and their entities (the locks) and controls them. A lock's Open
   and Unlock are marked sensitive: ZIGMon asks for confirmation (hold-to-confirm on a Stream
   Deck).

A wrong code is spent anyway; five wrong codes lock pairing for 15 minutes. **Unpair** on the
ZIGMon page (or `unpair`) makes the gateway forget ZIGMon's key.

### When its address changes (PROTOCOL.md section 15)

ZIGMon knows the gateway by its certificate (pinned at pairing), its id and the pairing key - never by its address
alone. When the gateway gets another address (a new DHCP lease, Ethernet instead of Wi-Fi), ZIGMon shows it Offline
("nothing listens…", "No route to host") with a hint on its card, and there are three ways back - no new pairing:

- **Change address…** on the gateway's card in ZIGMon (Settings → Devices → ESP32 gateways): its new IP or name
  (`zigmon-gw-xxxxxx.local` where ZIGMon's machine resolves mDNS names) and the port. ZIGMon connects there and takes
  it only if the same certificate answers and a hello signed with the key comes back with the gateway's id; else it
  says why ("a different device answers there", or "it made a new certificate - pair it again"). This always works.
- **ZIGMon finds it again by itself** (on by default, the switch is in the same dialog): after 2 minutes offline it
  asks for `<hostname>.local` and browses mDNS for `_zigmon-gw._tcp` with the gateway's id, at most every 5 minutes,
  and takes an address only after the same check. mDNS reaches one network segment: across VLANs it needs an mDNS
  reflector (Avahi's `enable-reflector`, a router's mDNS repeater).
- **"Tell ZIGMon when my address changes"** on the gateway's ZIGMon page (off by default): with ZIGMon's address set
  there (it suggests where ZIGMon last asked from), the gateway sends ZIGMon a notice signed with the pairing key on
  boot and whenever its address changes; ZIGMon checks the new address the same way before it takes it. **It needs the
  gateway to reach ZIGMon** (HTTPS, 443 unless ZIGMon's address says otherwise) - in a separate VLAN an extra firewall
  rule. Without it the gateway never opens a connection to ZIGMon.

If ZIGMon's own address changes, nothing changes for the gateway (ZIGMon asks it); set ZIGMon's new address on the
gateway's ZIGMon page only if the notices are on.

### How it talks: every connection

| From → to | Port | When |
|---|---|---|
| ZIGMon → gateway | TCP 443 | always (required): every request and the long poll; ZIGMon always starts it |
| browser → gateway | TCP 443, 80 | the web UI (80 only redirects to 443; it can be switched off) |
| gateway → DNS | UDP/TCP 53 | host names |
| gateway → NTP | UDP 123 | optional: where there is no NTP, ZIGMon's signed timestamp sets the clock |
| gateway → raw.githubusercontent.com | TCP 443 | only with *Updates from GitHub* on |
| gateway → ZIGMon | TCP 443 (or the port of ZIGMon's address) | only with *Tell ZIGMon when my address changes* on |
| mDNS | UDP 5353 multicast | the local segment: `<hostname>.local`, `_zigmon-gw._tcp`; ZIGMon finding it again |

So a gateway in a VLAN of its own needs one rule: ZIGMon → gateway TCP 443 (plus the browser's, for its web UI).

## 8a. The Status LED and Identify

Most ESP32-S3-N16R8 boards (the ESP32-S3-DevKitC-1 and its clones) carry an addressable RGB LED
(WS2812). The **Status LED** module drives it. **It is off by default**: the firmware writes it
dark as the very first thing at boot (some boards light it at power-up), and it stays dark until
you choose otherwise.

| Mode | The LED |
|---|---|
| `off` (default) | dark, except while Identify blinks it |
| `status` | a quiet signal of how the gateway is (the legend below) |
| `manual` | one colour, set from ZIGMon, the web UI or the CLI |

**Brightness** 1-255 (default 32) scales every colour and signal. Mode, brightness and colour
are kept in flash (NVS, namespace `m_led`), whether they were set from the CLI, the web UI
(*Modules > Status LED*) or ZIGMon; ZIGMon's changes are written at most once every 2 s and
always after the last one, so dragging the brightness slider does not wear the flash.

The status legend (in order of priority; all scaled by the brightness):

| Signal | Means |
|---|---|
| red, solid | no certificate, or the HTTPS server is down |
| white pulse | a pairing code is open |
| amber blink (4 s) | a job failed, e.g. a lock rejected its sign key |
| blue blink | Wi-Fi connecting |
| a short magenta flash | a BLE job is running (a lock being opened) |
| slow cyan breath | Wi-Fi up, not paired with ZIGMon |
| dim green, slow breath | paired, but ZIGMon has not been heard for 2 minutes |
| dim green, solid | paired, ZIGMon talking to it |

**Which GPIO.** The LED's data pin is **GPIO 48** on the ESP32-S3-DevKitC-1 and most N16R8
boards, and **GPIO 38** on some board revisions and clones. The default is the board's own
`RGB_BUILTIN` when the board definition names one, else 48. **If the LED does not respond**
(`led test` shows nothing), set the other pin:

```
zgw> led pin 38
zgw> led test
```

or on the web UI's *Status LED* page: enter the *GPIO* in the Status LED card and *Save pin* (it
shows white for 3 s); *Test (3 s)* shows the current colour again.
`-1` means no LED. Pins the board needs for something else are refused: the strapping pins, the
flash and PSRAM pins (on an N16R8, GPIO 35-37 belong to the octal PSRAM) and the USB/serial
console pins.

**On the web UI's Status LED page** the RGB LED has one card: the mode (Off / Status / Manual),
the colours as swatches (picking one switches to Manual), a brightness slider, its GPIO,
*Identify* and *Test*. Changes apply at once.

**In ZIGMon** the gateway's card (Overview, and *Settings > Devices > ESP32 gateways*) has a
**Status LED** block: the mode (Off / Status / Manual), a brightness slider, the colours while
manual, and **Identify**. The module's entities also show up like any other device:
`led.status` (a switch), `led.mode` and `led.color` (choices), `led.brightness` (a number).

**Identify** blinks the LED bright white/cyan for 10 seconds (1-120 can be asked), then the LED
goes back to what it showed: to find which board is which. From ZIGMon (the Identify button, or
`Hall.identify(10)` in a script; ZIGMon writes it into its events), the web UI (*System >
Identify*, or *Identify* on the Status LED page) or the CLI (`identify [s]`). It works in every
mode, `off` included.

### The second LED (a plain GPIO LED, 1.0.2)

Many boards have a second, single-colour LED, usually red. **Most often it cannot be switched:**
on the ESP32-S3-DevKitC-1 and most N16R8 clones the red LED is the **power LED**, wired straight
to 3V3, lit whenever the board has power; no GPIO reaches it, so no firmware can turn it off. A
red LED that flickers while data goes over the serial port is a UART TX/RX activity light: not
switchable either. Some clones do put a user LED on a GPIO (often **GPIO 2**, sometimes 21).

The Status LED module can drive such a LED as a second output. It is **off and without a pin by
default**. To find out whether your board has one, run the **pin finder**:

```
zgw> led red find
Blinking 24 GPIOs one by one, 2 s each (about 48 s); watch the LED. `led red find` again stops.
Skipped: strapping, flash/PSRAM, USB and console pins, and the RGB LED's pin.
GPIO  1  (1 of 24) blinking...
GPIO  2  (2 of 24) blinking...
...
done. If one blinked, set it: led red pin <gpio> (add `low` if it lit when LOW).
If none lit it, the red LED is the power LED and cannot be switched.
```

or *Find the pin* in the web UI's *Second LED (GPIO)* card, which shows the GPIO being tried as it
goes. Each allowed GPIO blinks for 2 s (HIGH and LOW in turn, so either wiring blinks), then is
let go. It skips the pins the board needs (strapping, flash/PSRAM, USB and console pins) and the
RGB LED's pin. If the red LED blinked, note the GPIO shown at that moment and set it:

```
zgw> led red pin 2          (add `low` if the LED is wired from 3V3 to the pin: lit when LOW)
zgw> led red test           (blinks it for 3 s)
zgw> led red status
```

Its modes: `off` (dark, always), `on`, `status` (slow blink: Wi-Fi connecting; a short flash: a
BLE job; fast blink: an error such as a failed job or HTTPS down; a blip every 3 s: not paired;
steady: paired and ZIGMon talking) and `identify` (dark, blinking along with Identify). Identify
blinks it in every mode but `off`. The web UI card has the same: an on/off toggle, the mode,
the GPIO with *Active low*, *Test (3 s)* and *Find the pin*. ZIGMon sees it as `led.red` (a
switch) and `led.red_mode` (a choice). The pin is kept in NVS with the other LED settings.

## 8b. Network, time and the network tests (1.0.2)

Everything is on the web UI's **Network** page and in the CLI (`net`), and stored in NVS.

**Address and DNS.** DHCP or a static address (IP, mask, router). DNS is *automatic* (what DHCP
hands out; with a static address, the router) or *manual* with DNS 1 and an optional DNS 2;
manual DNS works with DHCP too and replaces the DHCP servers. The checks (a contiguous mask
/8-/30, the router in the same subnet, no network or broadcast address, unicast DNS) are the
same in the web UI and the CLI.

**Safe apply.** A change of the Wi-Fi network, the address, DNS or the TX power is *tried*: the
gateway reconnects with it and saves it only once it is connected again. If it is not connected
within **60 seconds**, it goes back to the previous settings by itself (they were never
overwritten in NVS, so a reboot in between also brings them back). The web UI shows "Reverting in
N s unless the gateway is reachable"; when a new static address was set it also shows the link to
it. While a change is being tried, other network changes wait. When the gateway was not
connected before the change (first setup), the change is simply saved.

**Name and radio.** Hostname (`<name>.local`), Wi-Fi TX power (automatic = maximum, or 19.5 down
to 2 dBm), Wi-Fi power save, and the plain-HTTP redirect on port 80 (off: no server on :80 at all,
which also frees its memory). Power save **off** holds only until the first BLE job: Wi-Fi and
BLE on one radio need modem sleep, so the gateway turns it back on when NimBLE starts (until
the next reboot).

**Time.** Up to three NTP servers (host names or IPv4 addresses; default `pool.ntp.org`,
`time.cloudflare.com`, `time.google.com`), the sync interval (5-1440 minutes, default 60) and
**Sync now**. The time zone is a POSIX TZ string, picked from a list of common zones or typed
(Europe/Prague, the default, is `CET-1CEST,M3.5.0,M10.5.0/3`: the offset is written *west* of
UTC, then the summer-time rules). The date format (DMY `28.11.2026`, MDY `11/28/2026`, YMD
`2026-11-28`) and the 12/24-hour clock apply to the web UI, the CLI and the log lines (which show
the local time once the clock is set, the uptime before). Inside, every clock stays UTC epoch
seconds: signatures, Yeelock and ZIGMon are not affected by the zone.

**Network tests.** Each runs on the gateway, one at a time, with a timeout, and shows its result:

| Test | CLI | Shows |
|---|---|---|
| DNS | `net test dns <host>` | the addresses, the DNS servers in use, the time (8 s) |
| TCP | `net test tcp <host> <port>` | connected / refused / no answer (5 s) |
| HTTPS | `net test https <url>` | a verified GET (the ESP-IDF certificate bundle): the HTTP status, or the esp_tls error name, the mbedTLS code and the certificate verify flags in words, and the free RAM (12 s) |
| NTP | `net test ntp` (= `net ntp sync`) | synced or not, the correction (10 s) |
| Ping | `net ping [ip]` | ICMP echo x4 to the router (or the address): replies, min/avg/max |

`net` alone shows what the gateway has now (IP, mask, router, DNS, RSSI, channel, BSSID) and every
setting. Default test host: `api.yeeloc.com`, the Yeelock cloud.

**Memory.** TLS sessions are the gateway's biggest memory users (~40 KB each). With PSRAM (the
N16R8 has 8 MB; Arduino IDE: *PSRAM: OPI PSRAM*) the firmware moves mbedTLS's allocations to PSRAM
at boot; the web UI is a single file, so a browser needs only one TLS session; the cloud import
and the tests run on a worker whose stack is in PSRAM where the core allows it. The **System**
page's *Memory* block and the CLI command `mem` show internal RAM free / largest block / lowest
since boot, PSRAM free, where mbedTLS allocates, and how much of each task's stack was never used.
The log has a `mem ...` line at each boot step, around the NimBLE start and before each outgoing
TLS call, and a warning when internal RAM is low.

(1.3.0) Internal RAM is kept for what only it can hold (the Wi-Fi and BLE controllers' buffers, task
stacks): the modules' objects, the big tables and scratch buffers are made in PSRAM on first use (the
sketch keeps ~11 KB of `.bss`/`.data`, was ~62 KB), and from the end of the boot every `malloc()` above
256 bytes goes to PSRAM first. With the priority `eth_first` the Wi-Fi radio is switched off while
Ethernet carries the network (*Radio idle*) and comes back by itself when Wi-Fi is needed (Ethernet
without an address for 12 s, the sniffer, a Wi-Fi scan). Internal RAM is sampled every 5 s: the
*Memory* block shows the lowest point and when, failed allocations (size and task, also logged) and a
fall over 6 hours in a row. Switching on what would not fit is refused with the numbers (409): the
first Bluetooth module (NimBLE takes ~40 KB), the BLE HID remote, the Wi-Fi sniffer - each must leave
32 KB free; what a start really took on this boot replaces the estimate.

## 8c. Firmware updates and remote configuration (1.0.3)

From 1.0.3 the gateway updates itself over the network: from ZIGMon (its firmware repository,
several gateways at once, a downgrade too) or from its own web UI (*Firmware*). **Firmware 1.0.2
and older have no update API:** flash 1.0.3 by USB once (Arduino IDE, Upload), and every later
version can come over the network (ZIGMon says so for an older gateway).

**Prepare an update file.** In Arduino IDE, with the same board settings as for flashing
(section 2), choose *Sketch > Export Compiled Binary*. The IDE writes the files into
`esp32/ZigmonGateway/build/<board>/`; for the S3 that is
`build/esp32.esp32.esp32s3/ZigmonGateway.ino.bin`. **Use only that file.** The same folder
also has `ZigmonGateway.ino.merged.bin`, `.bootloader.bin` and `.partitions.bin`: those are for
a cable flash, and the gateway refuses them. Every image carries a marker
(`ZGWFW1|<version>|<chip>|<protocol>|<build time>|`), so the gateway and ZIGMon see its version
and chip before installing it; an image for another chip, or without the marker, is refused.

**The partition table stays.** An update only replaces the app; the partition table stays as it
was flashed over USB. It must have two app slots (OTA). On the ESP32-S3 the sketch's
`partitions.csv` has them (`app0`/`app1`, 6 MB each); a gateway flashed before it came with the
sketch has the old **16M Flash (3MB APP/9.9MB FATFS)** (3 MB each). **Images may now be over
3 MB** (`tools/build-firmware.sh` keeps them ≤ 6 MB and warns when one is over 3 MB), and such a
gateway refuses an image bigger than its free slot by itself, before writing anything (*Firmware*
says the image does not fit the app partition): **move it to the 2 × 6 MB layout once over USB**
(below) before installing a release over 3 MB. On the classic
ESP32 and the C3 (without `partitions.csv`, section 2) choose **Minimal SPIFFS (1.9MB APP with
OTA)**; "Huge APP (3MB No OTA)" has a single slot, so the gateway cannot update itself
(*Firmware* says so) - flash once by cable with an OTA scheme to change that, then keep it.

**Moving a gateway to the 2 × 6 MB layout** (once, over USB; needed for every image over 3 MB -
the old layout keeps running what it has, but cannot take those). An upload from Arduino IDE over USB writes the new table by itself (with *Erase All
Flash Before Sketch Upload* **Disabled**, the default: the settings stay). Without the IDE, with
esptool (v4.8 or newer):

1. Wait until the running firmware is confirmed (*Firmware* shows no update on trial).
2. Back up the whole flash first:
   `esptool.py --chip esp32s3 --port /dev/ttyUSB0 read_flash 0 0x1000000 gateway-backup.bin`
   (to undo everything: `write_flash 0 gateway-backup.bin`).
3. *Sketch > Export Compiled Binary* with the board settings of section 2; the folder
   `build/esp32.esp32.esp32s3/` then has `ZigmonGateway.ino.partitions.bin`, `boot_app0.bin` and
   `ZigmonGateway.ino.bin`.
4. Write the table, boot_app0 (it points the boot at `app0`) and the app - nothing else:

```
esptool.py --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 write_flash 0x8000 ZigmonGateway.ino.partitions.bin 0xe000 boot_app0.bin 0x10000 ZigmonGateway.ino.bin
```

NVS (0x9000: Wi-Fi, the password, the pairing, the modules' settings) is not touched, so the
gateway comes back as it was. **Never `erase_flash` for this**: it takes the settings and the
pairing with it. Afterwards the *Storage* card on the *System* page shows `app0`/`app1` with 6 MB each; the other slot
is empty until the next update (so there is nothing to roll back to until then). On the
SLZB-06Mg26U the port is `/dev/ttyACM0` and the files are those of its build (section 16).

**Install it:**
- **From ZIGMon:** add the `.bin` to ZIGMon's firmware repository and install it on one gateway
  or several (ZIGMon also offers a downgrade). ZIGMon tells each gateway which versions it has;
  the gateway's *Firmware* page lists them, and *Install* there asks ZIGMon to send that version
  (if ZIGMon allows install requests from gateways). For an older version the page warns first
  (a downgrade), and that click is the confirmation ZIGMon goes by.
- **On the gateway:** *Firmware > Install from a file*: drop the `.bin` (or click to pick it).
  The page shows its version, chip, build time and SHA-256 and checks it before anything is
  sent; an older version asks for a confirmation (a downgrade). Then it is sent in 16 KB pieces
  with a progress bar, and the gateway restarts into it; the page reloads by itself.
- The gateway writes the image into the other app slot, checks its SHA-256 against the one
  announced, the image header, the marker, and ESP-IDF's own image check. Only then does it
  switch slots and restart. Nothing changes if any check fails. An update is refused while a
  BLE job runs, and ZIGMon sends at most 1 MB a minute.

**Updates straight from GitHub (1.1.0, off by default).** Every ZIGMon release carries the
compiled firmware (`esp32/dist/`, section 14a), and the gateway can take it from there itself:
*Firmware > Updates from GitHub* (or `fw github on` in the CLI, or *Updates* in ZIGMon's
*Configure* dialog). *Check GitHub* fetches `firmware.json` and its signature, checks the
signature with the **ZIGMon release key compiled into the firmware** (Ed25519) and shows the
newest version and whether it is newer than the running one. *Install* does the same afresh,
then downloads the image for its chip straight into the other app slot, checking its size and
the SHA-256 the signed `firmware.json` names as it streams, then the image header and the marker
as for any update; an older version asks for a confirmation (a downgrade). Then the usual trial
and rollback follow. On any failure the partial image is discarded and the running firmware is
untouched. The source defaults to the ZIGMon repository
(`https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/`); another `https://` folder
with the same files can be set (*Source* on the page, `fw github url <...>`), but it must still
carry a signature by the release key. The gateway needs its clock set (NTP) to check GitHub's
certificate, follows no redirects, and opens one TLS connection at a time. It is not looked at
by itself: only when you press *Check GitHub* or *Install*.

*When a fetch fails* (1.3.0): each GET (`firmware.json`, `firmware.json.sig`, an image) gets a client of its own,
cleaned up before the next one opens; a connection that breaks, times out or closes before answering is tried once more
after 1.5 s (a TLS set-up out of memory once after the web server's sessions are dropped; a refused certificate or an
HTTP answer such as 404 never). The error names the cause rather than "HTTP -1" (what esp_http_client reports when no
status line was read): `no answer from raw.githubusercontent.com: it closed the connection`, `: nothing within 20 s`,
`: TLS read failed (mbedTLS -0x0050: connection reset; errno 104)`, `no connection to ... (ESP_ERR_...)`, with the
internal RAM free at that moment. The same for the Firmware page's and the EFR32 radio page's *Check GitHub* and
*Check pinned images*.

**ZIGMon's built-in firmware (5.60).** ZIGMon's *Settings > Devices > Firmware* has **Get latest
from GitHub**: ZIGMon fetches the same signed `firmware.json` from the repository its own
upgrades come from, checks the signature with its release keys, downloads each image and keeps
it in its firmware repository as the *built-in* entry (tagged *from GitHub, signed*). The next
fetch replaces it; uploaded files are never touched. From there the usual *Update...*, automatic
updates and install requests work on it. *Look on GitHub every day* (off by default) does the
fetch daily. **Download source for Arduino IDE** gives `ZigmonGateway.zip` - the folder
`ZigmonGateway/` of exactly these sources, checked against the signed `firmware.json` - to open
in Arduino IDE (section 2 for the board and libraries).

**The trial and the rollback.** The new firmware starts *on trial*. It confirms itself once
Wi-Fi and its HTTPS server have run for 10 s, or at once when ZIGMon calls it, or when you press
*Keep this version* (or `fw mark-valid` in the CLI). If none of that happens within **120 s**,
or it restarts before (a crash), the gateway goes back to the previous firmware by itself. With
the bootloader's rollback (ESP-IDF's app rollback, when the Arduino core has it) the bootloader
does it; otherwise an NVS flag does the same job (*Firmware* shows which). The previous firmware
stays in the other slot: *Roll back to x.y.z* (or `fw rollback`) boots it again any time - it
goes through the same trial. Settings are kept across updates, rollbacks and downgrades (an
older firmware ignores a setting it does not know).

**Remote configuration from ZIGMon** (`PROTOCOL.md` 10.3): ZIGMon reads every setting the web UI
has - Wi-Fi, network, time, system (name, hostname, log level) and each module's settings - and
sets them through the same checks as the web UI and the CLI. Network and Wi-Fi changes go
through the safe apply (back after 60 s unless the gateway is connected again). Secrets (the
Wi-Fi password, the admin password) are write-only: ZIGMon sees only "set" and the last two
characters. ZIGMon can also reboot the gateway, sync its clock, factory-reset it (it must name
the gateway's id), set a new admin password or have one generated (all web sessions are logged
out), read the log, and run a network test (DNS, TCP, HTTPS, NTP, ping) as the Network page does.

## 8d. Modules on and off; BLE sensors and BLE presence (1.1.0)

**Every module has a switch** (*Module on*): on each module's page, on the Overview's module
cards, from ZIGMon (the first field of the module's section in its *Configure* dialog), and in
the CLI (`<module> on|off`; for the LED, whose `led off` is its mode, `led enable|disable`). A
module that is off does not run at all - no task, no radio time, no memory beyond its settings -
and ZIGMon sees no entities of it; its settings and its list (sensors, tags, locks) stay and can
be edited. The new modules are **off** until you switch them on; Yeelock and the Status LED stay
on, as before. Most switches act at once; switching Yeelock off restarts the gateway (it may be in
the middle of a lock job): the page says so and comes back by itself.

### BLE sensors (`blesense`)

Thermometers and plant sensors are read **passively** from what they broadcast anyway: the
gateway never connects to them or pairs, so their batteries don't notice it. One BLE scan feeds
this module and BLE presence; a lock command always comes first (the scan stops for it at once).

| Sensor | Works | Notes |
|---|---|---|
| Xiaomi LYWSD03MMC with **ATC1441** or **PVVX** firmware | yes | the best choice: cheap, every 10 s or so; temperature, humidity, battery, voltage |
| Xiaomi LYWSD03MMC, stock firmware | no | its packets are encrypted (MiBeacon v5); *Find sensors* lists it as "encrypted" |
| Xiaomi MiJia LYWSDCGQ (round, AAA), CGG1 and others with unencrypted MiBeacon | yes | temperature, humidity, battery (each in its own packet) |
| Xiaomi Mi Flora (HHCCJCY01) | yes, by its broadcasts | temperature, moisture, fertility (conductivity), light; no battery (that needs a connection) |
| SwitchBot Meter, Meter Plus, Outdoor Meter | yes | temperature, humidity, battery |
| Govee H5072, H5074, H5075, H5101, H5102, H5174, H5177, H5179 | yes | temperature, humidity, battery; for an H5101/H5102/H5177 that does not send its name, choose the format *Govee* by hand |
| Anything with **BTHome v2**, unencrypted (Shelly BLU, PVVX's BTHome option, ESPHome) | yes | whatever it reports of temperature, humidity, battery, voltage, moisture, conductivity, light |

**Add sensors:** switch the module on, then *Find sensors*: it listens for 30 s and lists every
device it can read, with its signal and values; *Add* takes one in (rename it later), or *Add by
hand* with its MAC address. Each sensor is an entity `blesense.<id>` (type `sensor`): its value is
the temperature, its attrs what it reports plus `rssi`; it shows as unavailable after 15 minutes
without a packet. *Scan for* / *Scan every* set how much of the time the radio listens (30 s every
60 s by default; the same number twice = all the time).

**ATC / PVVX firmware on the LYWSD03MMC.** The stock firmware encrypts its broadcasts; the
community firmwares by atc1441 and pvvx send them readable (and often last longer on a battery).
Flashing them is **your choice and your responsibility**: it replaces Xiaomi's firmware (you can
flash the original back, but the Mi Home app pairing is lost). It is done over the air from a
browser with Bluetooth (Chrome or Edge on a computer or Android): open pvvx's **Telink Flasher**
web page (`TelinkMiFlasher.html` in the pvvx/ATC_MiThermometer project on GitHub), *Connect* to
the thermometer, *Do Activation*, then flash the PVVX (or ATC) firmware it offers. Choose the
"custom" or "ATC1441" advertising format, or BTHome: the gateway reads all three. Nothing of this
is done by the gateway.

**Placement.** BLE reaches about 10 m indoors, less through walls, metal and water (a fridge,
an aquarium, a person). Keep sensors within a room or two of the gateway, not inside metal boxes;
a sensor at -90 dBm or weaker will miss packets. The gateway itself: high up, in the open, not
behind a TV or a router. The signal of each sensor is on its card (and in `blesense list`).

### BLE presence (`blepresence`)

Who is home, by things that broadcast over BLE. Each **tag** is an entity `blepresence.<id>`
(type `binary_sensor`, true = here) with the attrs `rssi` (smoothed) and `last_seen`.

- **Tags, beacons, bands:** anything with a **fixed** address - a key-finder tag, a fitness band,
  an iBeacon. *Find nearby* lists what is around, strongest first; hold the tag next to the
  gateway to see which one it is, then *Add*. (1.1.1) It scans actively for its 20 s (each device
  is asked for its scan response, where most names are; the presence tracking itself stays
  passive) and says what each device is: its name, the maker (from the Bluetooth SIG company id or
  service UUID), what it was recognised as (iBeacon, Eddystone, AirPods / Beats, AirTag / Find My,
  an Apple device's nearby info or Handoff, a Windows PC or Swift Pair accessory, Google Fast Pair,
  Samsung SmartTag, Tile, Chipolo, the Exposure Notification of a phone, and every sensor format
  *Find sensors* reads, with its values), the Appearance and services, the TX power and the
  address type with an icon per category. A **rotating** (resolvable private) address - phones,
  watches, earbuds - is listed dimmed: as a tag it would be gone in 15 minutes, so *Add* warns
  first; *Hide unnamed and rotating* leaves them out. *Add* takes the name shown as the tag's
  name. *Find sensors* shows the same for the sensors it reads.
- **Already in ZIGMon** (PROTOCOL.md 11.11): ZIGMon tells the gateway what it already has by another
  route, and *Find sensors* / *Find nearby* (and the sensors' and tags' cards) say so: a Shelly BLU ZB
  sensor or button that ZIGMon has as a **Zigbee** device (its Zigbee address is its Bluetooth MAC with
  FF:FE in the middle) - "Already in ZIGMon as Temp-Obyvak (Zigbee) - its Bluetooth is still on":
  switch Bluetooth off on the device (Shelly app / device settings) to save its battery; a **Shelly
  Wi-Fi** device (its Bluetooth is its Wi-Fi MAC + 2; + 1 / + 3 say "probably"); a sensor or tag added on
  **another gateway**; a ZIGMon **gateway** itself (no Add). *Add* becomes *Add anyway* and asks first. In
  ZIGMon, Settings → Devices → ESP32 gateways → *Heard over Bluetooth* lists such devices, the Devices
  tab says "also heard over Bluetooth by ...", and an optional notice (off by default) reports Zigbee
  devices with Bluetooth still on.
- **Phones** (PROTOCOL.md 11.13): a phone's own Bluetooth address is random and changes every few
  minutes, so it is recognised by its **identity key** (IRK) instead, which it hands over once, when it
  pairs. *Add a phone* (next to *Find nearby*) walks through it:
  1. switch on the **Bluetooth remote** module (section 19) - the phone pairs with the gateway through it;
  2. *Open pairing (2 min)*, then on the phone: **Settings → Bluetooth**, tap **ZIGMon Remote** and
     confirm (the phone may list it as a keyboard);
  3. the phone appears in the guide: *Use for presence* makes it a tag (here / away, threshold and *Away
     after* as any tag). Leave *Then forget it as a remote* on: the gateway forgets the pairing, so the
     phone never connects as a keyboard; the tag keeps its copy of the key. You may then also *Forget*
     "ZIGMon Remote" on the phone. Switch the Bluetooth remote off again if you do not use it otherwise.
  Already have the key (Home Assistant's Private BLE Device, ESPresense, an iPhone keychain export)?
  *Enter a key by hand*: 32 hex digits, or the base64 the keychain shows. The key is write-only (shown as
  ••xx, never logged). It stays valid until the phone resets its Bluetooth (factory reset; some Android
  phones on "Reset network settings"): then pair again. An iBeacon app on the phone still works as before.
  Cost: each new address is checked once against the phone keys (one AES block per phone), then
  remembered; the phone's packets afterwards cost a table lookup.
- **Privacy:** only what you added is followed and kept. What *Find nearby* / *Find sensors* heard is held
  in memory for the dialog and forgotten 10 minutes after the scan; it is never logged or sent to ZIGMon.
- **Here from** (default -85 dBm): the smoothed signal a tag must reach to count as here; once
  here it stays so down to 4 dB weaker (no flapping at the edge). -70 dBm is roughly the same
  room, -85 a room or two. **Away after** (default 120 s): nothing in range this long = away;
  tags that broadcast rarely need more.
- The scan listens all the time by default (arrivals show in seconds); *Scan for* / *Scan every*
  as for the sensors.

The CLI: `blesense list|learn|found|add <MAC> <name>|del <id>|scan <window> <period>` and
`blepresence list|learn|found|add <name> ibeacon <UUID> [major] [minor]|add <name> mac <MAC>|set <id> <thr> <away>|del <id>`;
phones: `blepresence phones|phone <host> [name]|addphone <name> <IRK>`.
ZIGMon's *Configure* dialog edits the sensors and tags as lists too (PROTOCOL.md 11.5).

## 8e. Infrared and 433 MHz (1.1.0)

Two modules, **both off by default**: while off, no pin is touched, no task or radio runs, no
memory is taken, and they have no entities (ZIGMon sees them in `describe` as
`"enabled": false`). Switch one on with the toggle on its page, `ir on` / `rf433 on` in the CLI,
or from ZIGMon (its remote configuration: the `enabled` field). Everything below can be set the
same three ways; ZIGMon's remote configuration also carries the AC units (add, edit, remove)
and the learned buttons and 433 MHz codes (rename, regroup, remove) as lists of objects
(PROTOCOL.md 11.5/11.6).

**Pins.** The gateway keeps a pin registry (PROTOCOL.md 11.4): every module records the GPIOs it
uses, and a module refuses a pin another one holds ("GPIO 4 is used by ir (IR send)"), besides the
usual rules (no flash/PSRAM 26-37, no USB 19/20, no console 43/44, no strapping 0/3/45/46 on an
S3). The Status LED's pin finder skips pins in use. Free S3 pins: 1, 2, 4-18, 21, 38-42, 47.

### Infrared (`ir`)

Wiring (the web page draws it too):

```
Send: an IR LED (940 nm) through an NPN (2N2222, BC337, S8050)
  5V ─[47 Ω]─ LED+ ▷| LED- ──── collector
  GPIO 4 ─[1 kΩ]─┬───────────── base
                 └─[10 kΩ]─ GND
  GND ─────────────────────────── emitter

Receive: a TSOP38238 / VS1838B (38 kHz)
  OUT ── GPIO 5
  GND ── GND
  VS  ── 3V3   (the pin order differs between parts: check yours)
```

A GPIO alone gives an IR LED ~10 mA and a range of a metre; the transistor gives it ~70 mA
pulses (the duty cycle is low) and several metres. The 10 kΩ keeps the LED dark while the GPIO
floats at boot. Several LEDs in series (with a smaller resistor, from 5 V) cover a room.
The receiver must run on 3.3 V (its output goes straight to the GPIO).

**Settings:** enabled, send GPIO, receive GPIO, carrier (kHz, for learned raw codes: a receiver
cannot measure it; 38 for most remotes, 36 for RC5/RC6, 40 for Sony), report received codes.

**AC units** (*Add AC unit*): a name, the **brand/protocol** (the dropdown is the list of the
installed IRremoteESP8266's `IRac`, filtered as you type), the model (`-1` = the protocol's
default; some protocols - Panasonic, Fujitsu, Gree, LG, Whirlpool, Mitsubishi Heavy... - have
model variants, numbered as in the library's model enums), and the temperature range. Brands the
library sends (2.8.x): Airton, Airwell, Amcor, Argo, Bosch, Carrier, Coolix (many Midea-made
units: Beko, Toshiba, Kaisai...), Corona, Daikin (all its variants), Delonghi, Ecoclim, Electra
(AUX), Fujitsu, Goodweather, Gree, Haier, Hitachi, Kelon, Kelvinator, LG, Midea, Mirage,
Mitsubishi (AC, 112, 136, Heavy 88/152), Neoclima, Panasonic, Rhoss, Samsung, Sanyo, Sharp, TCL,
Technibel, Teco, Teknopoint, Toshiba, Transcold, Trotec, Truma, Vestel, Voltas, Whirlpool, York.
Not sure which one? Learn a button of the unit's remote (below): the capture names the protocol.

Each unit is a **`climate` entity** (PROTOCOL.md 11.2): mode (off, cool, heat, dry, fan, auto),
target °C, fan (auto, low, medium, high), swing (off, on), on/off. IR is one-way, so the
gateway keeps what it last sent as the unit's state, saved in NVS (so a reboot keeps it).
Changes while the unit is off are kept and sent with the next "on". If someone used the unit's
own remote, **Send again** (`resend`) sends the whole state and re-syncs it. The page shows a
control card per unit: power, mode, target −/+, fan, swing.

**Learn** (*Start learning*, 5 minutes; or `ir learn` in the CLI): point a remote at the receiver
and press a button. Each code caught shows its protocol and bits with the value (NEC, SONY,
SAMSUNG, RC5, ...), an AC remote's whole state (GREE, DAIKIN, ...), or, for a protocol the
library does not know, the raw marks and spaces. *Test* sends it back, *Save as button* keeps it:
a **`button` entity** (`press`) with a name and a **remote** (the group it shows in, e.g.
"Living room TV"). Raw codes are packed (a TV code takes ~60 bytes) and capped (400 marks and
spaces, 256 bytes); learned codes may take 6 KB of NVS in all (40 buttons at most).

**Received codes:** with *Report received codes* on, every code received is an `ir_received`
event for ZIGMon's rules, named after the learned button when it matches one (PROTOCOL.md 11.5).

### 433 MHz (`rf433`)

Two kinds of radio:

```
CC1101 (3.3 V only)    ESP32-S3          Plain OOK pair
  VCC ──────────────── 3V3                 FS1000A DATA ── GPIO 6, VCC 5V, GND
  GND ──────────────── GND                 RXB6 DATA ─[10 kΩ]─┬─ GPIO 7
  SCK ──────────────── GPIO 12                                └[20 kΩ]─ GND
  MISO (SO) ────────── GPIO 13             RXB6 VCC 5V, GND
  MOSI (SI) ────────── GPIO 11
  CSN ──────────────── GPIO 10             Antennas: 17.3 cm wires
  GDO0 ─────────────── GPIO 6  data
  GDO2 ─────────────── GPIO 7  optional
```

- **CC1101** on SPI: sends and receives, on any frequency it tunes (300-348, 387-464, 779-928
  MHz; 433.92 by default, 868.30 works for 868 MHz devices that use these simple codes). The
  S3's FSPI defaults 10-13 are safe. GDO0 carries the data both ways; GDO2 (optional) is a
  separate receive line. **Its pins are not 5 V tolerant.**
- **A plain OOK pair**: an FS1000A-style transmitter and a superheterodyne receiver (RXB6,
  SRX882; the cheap regenerative ones hear little). A 5 V receiver's DATA goes through a
  divider. Either one may be left out (send only, receive only).

**Settings:** enabled, radio, its pins, frequency (kHz), repeats per send (most sockets want
5-10), report received codes (on by default).

**Learn** (5 minutes, or `rf433 learn`): press the remote's buttons, ring the doorbell, walk past
the PIR. Each code shows its protocol, bits, value and pulse length (rc-switch's protocols 1-12:
PT2262, EV1527, HT6P20B and the like; rolling codes - car keys, most gate remotes - cannot be
replayed and are not decoded). Keep a code as:

- a **button** (`press` sends it): a doorbell chime, a gate with a fixed code;
- a **switch** (a remote socket): choose its ON and its OFF code (the page suggests two codes
  that look like a pair). The state is **assumed**: the last code sent, or heard from the
  socket's own remote;
- a **sensor** - a `binary_sensor`: **true for N seconds** after its code (5 s by default; a PIR,
  a door contact, a doorbell button).

Every new code received is also an `rf_received` event (PROTOCOL.md 11.5). Codes can be typed
in too, in the CLI: `rf433 add lamp | Lamp | switch | 1:24:5393:350 | 1:24:5396:350`.

## 8f. Light remotes (1.2.0)

The module **`lightremote`** ("Light remotes") drives lamps that come with a small 2.4 GHz wireless
remote - the common Chinese ceiling lights, Mi-Light / MiBoxer bulbs and strips, lamps of the
"LampSmart Pro", "FanLamp Pro" and "ZhiJia" apps - so that **the original remote keeps working**:

- **Clone** the remote: the gateway uses the remote's own ID, the lamp takes both, and every key of
  the original remote the gateway hears **updates the state** in ZIGMon (an `lr_received` event too).
- Or **pair an ID of its own**: the gateway becomes one more remote of the lamp (power the lamp off
  and on, press *Pair* within 3 s).
- Or, for a remote of an unknown protocol, **learn its keys raw** and replay them.

It is **off by default**, like the other modules. Each zone of a remote is a `light` entity in
ZIGMon: on/off, brightness, colour temperature, colour, night/white - as the remote's family can.

### Which lamps need what

| Lamps | Needs | How |
|---|---|---|
| LampSmart Pro / FanLamp Pro / ZhiJia style lamps and their remotes (BLE advertisements) | **the ESP32 alone** (its own BLE radio) | *Add a light → BLE lamp*, pair directly; or Detect and clone the BLE remote |
| Mi-Light / MiBoxer remotes (FUT092, FUT096, FUT089, FUT091, FUT007, RGBW, RGB) | an **nRF24L01+** | Detect and clone by protocol, or an ID of its own |
| Other proprietary 2.4 GHz remotes (PL1167, XN297, nRF24 / Enhanced ShockBurst style chips) | an **nRF24L01+** | Sniff, then learn and replay the keys raw |
| (1.3.0) IKK / EYLM **SN-RF002** "2.4G Smart Light Remote" | an **nRF24L01+** | **Receive only**: Find, add, name its keys - its presses drive ZIGMon, the lamp's state is followed. It can not be sent (below) |

Not sure which yours is? Switch BLE on (and the nRF24 if you have one), press **Detect** on the
module's page and press the remote's keys: what the gateway hears tells you.

The nRF24L01+ is **optional**: without one the module enables and works with BLE alone, and Detect
skips that radio. `GW_WITH_RF24 0` (gw_config.h) builds without the nRF24 support; `GW_WITH_LIGHTREMOTE 0`
leaves the module out. (1.3.0) The nRF24 is driven by the module's own driver (`lr_nrf24.h`), modelled on a
minimal driver proven on the same board and wiring, no longer by the RF24 library (see *The nRF24 heard
nothing* below).

### Wiring the nRF24L01+ to an ESP32-S3-DevKitC-1

The common small black module (PCB antenna, a 2×4 header, a 16 MHz crystal; often a clone such as
the Si24R1 - the gateway accepts those and says "nRF24L01+ (or compatible)"). The header seen from
the top with the antenna pointing up:

```
         antenna
   ┌───────────────┐
   │  1 GND  2 VCC │
   │  3 CE   4 CSN │
   │  5 SCK  6 MOSI│
   │  7 MISO 8 IRQ │
   └───────────────┘
```

| Module pin | ESP32-S3 | Note |
|---|---|---|
| 1 GND | GND | |
| 2 VCC | **3V3** (never 5 V) | a **10 µF** capacitor (or 10-47 µF) between VCC and GND **right at the module** |
| 3 CE | **GPIO 16** | its own |
| 4 CSN | **GPIO 17** | its own (not GPIO 10: that is the CC1101's CSN) |
| 5 SCK | **GPIO 12** | may be shared with the 433 MHz CC1101 |
| 6 MOSI | **GPIO 11** | shared likewise |
| 7 MISO | **GPIO 13** | shared likewise |
| 8 IRQ | not connected | optional; any free GPIO if you want it |

These are the module's defaults. The SPI lines (12/13/11) may be the same wires as a CC1101 of the
`rf433` module: each radio has its own CSN, and the pin registry accepts the shared lines (and
refuses a pin taken for anything else).

**Test radio** on the settings card checks the module end to end, step by step (about 2 s; also in
*Download diagnostics* as `radio_test`):

1. **SPI** - a register written and read back, and the chip variant: "nRF24L01+ (or compatible)
   found on SCK12/MISO13/MOSI11 CE16 CSN17", or what to check when nothing answers. This proves
   CSN, SCK, MOSI and MISO only - **never CE**.
2. **CE and transmitter** - one test packet: TX mode (auto-ack off, no retries, ch 100), the payload
   into the TX FIFO with CE low, then a 15 µs CE pulse and STATUS polled for TX_DS. TX_DS proves CE,
   the PLL and the transmitter. The packet still in the TX FIFO says **CE (module pin 3) does not
   reach the chip**; a packet that goes before the pulse says CE is high on its own (pin 3 on 3.3 V).
3. **Receiver** - about 1 s on the nRF24 channels of the gateway's own Wi-Fi channel (±10 MHz; the
   gateway sends a few packets to its router meanwhile) counting RPD hits, then about 1 s of the
   promiscuous trick counting any capture (noise included: a working receiver demodulates noise
   into "packets" now and then). RPD hits: it hears. No RPD hit but noise captures: a clone without
   a working power detector - **Channel activity** then counts noise captures per channel instead
   (*Auto*; *RPD* / *Noise* choose by hand). Neither: the receiver hears nothing, not even the
   gateway's own Wi-Fi a few cm away. On Ethernet without Wi-Fi the own-Wi-Fi part is skipped (and
   says so); it then listens on all channels.
4. **Power supply** - nothing is measured, a hint: it transmits but does not receive usually means a
   noisy or weak 3.3 V.

Channel activity says the same from the other side: when after the baseline every one of the 126
channels is 0, the own Wi-Fi's included, it shows a red **"The receiver hears nothing at all - run
Test radio"** instead of an empty chart.

| Symptom (Test radio / Channel activity) | Cause | Fix |
|---|---|---|
| SPI: nothing answers | CSN and CE swapped, MISO/MOSI crossed, no 3.3 V, a loose wire | the wiring table above; 3V3 and GND at the module |
| SPI found, **CE: the packet stays in the TX FIFO** (no TX_DS); the receiver hears nothing; activity all 0 | CE (module pin 3) does not reach the chip: a loose Dupont wire, the wrong GPIO, pin 3 and 4 confused | the wire from pin 3 to the CE GPIO set (16); measure continuity; set the CE field to where it really goes |
| CE: sent **before the pulse** | CE wired to 3.3 V or shorted to VCC | CE to its GPIO; the module can not leave RX for standby otherwise |
| CE works, **the receiver hears nothing** (not even the own Wi-Fi) | a noisy or weak 3.3 V: the PLL / LNA fail while SPI still works | a 10 µF (to 47 µF) capacitor across VCC-GND **right at the module**; short supply wires; another 3V3 pin |
| The same with a **PA+LNA** module (external antenna) | it draws more than the DevKit's 3.3 V gives | its own 3.3 V regulator (AMS1117-3.3 from 5 V, 10 µF on both sides), *Transmit power* High not Max |
| No RPD hit, but noise captures | a clone (Si24R1 and others) without a working power detector | nothing to fix: Channel activity counts noise captures (*Auto*) |
| SETUP_AW reads 01 after the set-up | a clone without the 2-byte address of the promiscuous trick | the XN297 and Mi-Light variants still work |
| CE broken or deaf after every fix | a dead or fake module | another module (a clone of another maker) |

- **3.3 V only**: its pins are not 5 V tolerant.
- **The capacitor** matters: the radio draws short peaks the DevKit's 3.3 V regulator does not
  follow; without it the module answers SPI but drops packets. Clones need it even more.
- **Transmit power**: *High* by default, not *Max* - a plain module on a weak 3.3 V browns out at
  Max. A **PA+LNA** module (with the external antenna) reaches much further but wants its own
  3.3 V regulator (an AMS1117-3.3 from 5 V with 10 µF on both sides) and a capacitor.
- **Range**: the PCB-antenna module covers a room or two; the PA+LNA one a flat.

### Detect, clone, pair

On the module's page:

1. **Detect** (3 minutes): press the keys of your remote, a few times each. Each remote heard is a
   row: its protocol (Mi-Light RGB+CCT, CCT, a BLE lamp variant...), its ID, the keys and zones
   heard. **Clone this remote** makes it a remote of the gateway with that ID: its zones become
   lights; the original keeps working and what it sends updates them.
2. **Add a light** (own ID): choose the protocol (a BLE lamp works with the ESP32 alone); the
   gateway makes an ID and shows the pairing: switch the lamp off at the wall, wait 5 s, switch it on,
   and press **Pair now** within 3 s. The lamp blinks when it takes the ID. A BLE lamp's family is
   not always known: **Try the next variant** sends the pairing of the next one (the gateway knows six:
   LampSmart Pro v1/v3, FanLamp Pro v2/v3, ZhiJia v1/v2). **Unpair** the same way.
3. **Sniff unknown** (nRF24): the nRF24 listens on every channel at 1, 2 and 250 kbps with the
   "promiscuous" trick; what it hears is grouped by channel, rate and address, recognised where it can
   be (a PL1167 sync word, an XN297 preamble, a valid Enhanced ShockBurst CRC), with the last payloads
   (the bytes that changed from one press to the next in bold). **Listen here** tunes to one of
   them; the keys caught can be **Saved as keys**: give each a name, its remote, its zone and what it
   does (on, off, brighter, dimmer, warmer, cooler, night, full, half...). Keys with on/off make a light;
   the others are buttons. A byte that counts up per press is found by itself (press the same key
   three times) and advanced on replay.

### Radio diagnostics: when nothing is heard

For a remote that Detect and Sniff show nothing of, the module's page has a **Radio diagnostics** card
(nRF24 only). It tells "nothing on the air" from "on the air, but not decoded":

1. **Channel activity** sweeps channels 0-125 again and again with the nRF24's Received Power
   Detector (RPD: more than -64 dBm on the channel; 1 ms per channel as receive periods of 170 µs -
   130 µs PLL settling + 40 µs AGC - each ended by CE low and RPD read as the chip latches it then) - or, for a clone whose RPD does not work (Test radio says so), with the
   promiscuous trick's captures per channel (*Channel activity measures*: Auto, RPD, Noise). Every
   channel 0 after the baseline is a deaf receiver (red banner): run **Test radio**. The first 6 s are a **baseline** - do not touch the remote - then **press and
   hold a key**, the remote 10-50 cm from the module's antenna. Channels that light up only while
   pressing (amber) are the remote's; Wi-Fi 1/6/11 (nRF24 channels 12/37/62 ±11, your own Wi-Fi
   marked) and the BLE advertising channels (2, 26, 80) are drawn so they are not mistaken for it.
   Nothing has to decode for this: it shows the channels of any 2.4 GHz remote, nRF24-compatible or not.
2. Pick up to four of those channels and **Sniff** them: every rate (1M, 2M, 250k) and every
   listening variant takes 150 ms in turn - promiscuous 00 AA / 00 55 (Travis Goodspeed's trick: the
   2-byte address width, CRC and auto-ack off, 32-byte payloads), the XN297's preamble 71 0F 55 as the
   address (the payload then is the XN297's scrambled address and data, shown descrambled too) and the
   Mi-Light PL1167 sync words on their own channels. Every capture is kept raw: a **table** says how
   many each variant caught per second before and while pressing (more while pressing is the
   remote, even when nothing decodes), and captures that **repeat** while pressing are listed with the
   bytes that differ between keys highlighted and where the packet ends (the captures stop agreeing).
   **Save as key** learns one.
3. **Download diagnostics** saves a JSON file with everything: the nRF24's registers read back after
   the set-up (a clone that does not take the 2-byte address shows here), the activity per channel,
   the raw captures, Detect's counters and the BLE devices - no passwords, keys or Wi-Fi names.

RPD activity on a channel but **no packet that repeats** means the remote's chip is probably not
nRF24-compatible at these settings: another modulation or deviation, a longer preamble or sync word
(Telink TLSR, Panchip, some LT8910 / BK set-ups) or an address the promiscuous trick does not catch.
Send the diagnostics file.

Detect itself now says what it listens on and with which settings, and counts what each radio
heard, decoded or not (nRF24 packets at the Mi-Light sync words, Sniff's captures, BLE adverts and
devices); it also lists **any BLE advertiser that bursts** while you press (appears, or advertises 3x
faster than in its 6 s baseline) with its address, RSSI, manufacturer / service data and the bytes
that change, with **Save as key (raw BLE)**.

**A new ID from a learned remote** (remote of learned keys → *Layout / new ID*): from two or more
learned keys the module finds the bytes that are the same in every key (the suggested **ID**), the
**command** bytes, a **counter** and a **checksum** if one of the common ones fits (sum8, xor8,
negated sum8, CRC-8, CRC-16 CCITT big- or little-endian). *Make a new remote from this layout* copies
every key with a random ID in those bytes and the checksum recomputed (also after the counter moves).
Pair it as one more remote: switch the lamp off and on at the wall, then within 5 s press the new
remote's On key (or a zone key). Not yet verified on a real lamp.

### IKK / EYLM SN-RF002: receive only (1.3.0)

The **IKK / EYLM SN-RF002 "2.4G Smart Light Remote"** (a white oval CCT ceiling-light remote: on, off,
full, half, sun, night, brighter/dimmer, warmer/cooler, groups A-D on/off) was decoded by a user with an
nRF24L01+ on the gateway's own hardware:

- GFSK **1 Mbps**, the standard preamble, a 4-byte sync word **`41 44 29 54`** (first byte first on the
  air; the same for every remote of the family as far as is known - a setting, *SN-RF002 sync word*, in
  case yours differs), hopping over the nRF24 channels **12, 28, 44, 60, 76, 92, 108, 124** (2412-2524 MHz).
- 18 bytes after it: the remote's **ID** (10 bytes, constant), the **key** (2 bytes), a **40-bit rolling
  code** (new at every press, the same in the repeats of one press, ~9 ms apart), and `0x40`.

**Why receive only.** The lamp checks the rolling code and **rejects any code it has already seen**: a
captured frame sent back within milliseconds - same code, right channel, right timing - is ignored (proved
by an immediate echo: one press of "brighter" moved the lamp one step, not two). New codes would need the
remote's unknown algorithm and key. So the gateway **follows** the remote - who pressed what, and what the
lamp therefore likely is - but **can never send** as it: Clone, an ID of its own, Layout / new ID and
replaying keys are switched off for this family, with that reason. To drive the lamp from ZIGMon, put a
smart relay (Shelly, Zigbee) before its driver; the remote keeps working beside it.

**How.** *Radio diagnostics* is not needed: on the module's page, card **IKK / EYLM SN-RF002 remotes** →
**Find the remote** and press any key: the remote is listed by its ID → **Add** (its name, 1-4 lamps for
groups A-D). Then **Name the keys**: the gateway asks for each key of the set (on, off, full, half, sun,
night, up, down, left, right, a_on … d_off) and you press it once; *Skip* the ones your remote has not.
A key not named yet still reports, as `key_<code>`.

**In ZIGMon** the remote is a **button pressed elsewhere** (an input button, like the board button): its
presses are the keys' names - the Buttons editor offers them (bindings), the rules and the action history
see each press, the Stream Deck shows the last one. All repeats of one press are **one** press (the same
rolling code within 150 ms). Its lamp (one per group) is a **light with no actions** whose state is
**assumed** from the presses: on/off, brighter/dimmer in 10 % steps, warmer/cooler, night, full, half,
sun (white). A command to it is refused with "receive only".

The receiver parks on one channel of the hop set (a press is heard on any of them), moves on every 1.5 s
while nothing comes and stays where the remote is heard (a channel under a busy Wi-Fi is left again).
The rolling code is **never stored, logged or reported**: a frame is reduced to the ID, the key and a
32-bit hash that only groups the repeats of one press, in RAM.

### The nRF24 heard nothing (fixed in 1.3.0)

Firmware 1.2.0 and the first 1.3.0 builds left an nRF24L01+ deaf that a minimal firmware on the **same
board and wiring** used without trouble (spectrum, sniffing, transmitting): RPD 0 on every channel, no
packet. The module's own receive path was at fault:

- **RPD was read while CE was still high**, once, at the end of a 1 ms dwell. The chip **latches** RPD at
  the end of a receive period (CE low, or a packet); read during the period, the user's chip said 0 - every channel
  silent, the own Wi-Fi's too, and Test radio's receiver step "deaf". 1.3.0 ends each receive period
  (≥ 170 µs) with CE low and reads RPD then, several periods per dwell (any one counts).
- The RF24 library drove the chip with state it **cached** (its CONFIG copy: a chip that reset after a
  supply dip was powered up again without the 1.5-5 ms start-up), pipe 1 beside pipe 0, 10/4 MHz SPI.
  1.3.0 has its own driver (`lr_nrf24.h`) modelled on the proven one: SPI mode 0 at 8 MHz, every register
  written with **CE low** and nothing cached, PWR_UP waited for (Tpd2stby), FIFOs flushed and STATUS
  cleared before CE goes high, pipe 0 only, the chip's power-on reset waited for once after boot.
- The SPI bus is **begun again on the module's pins at every start** (a bus begun before by someone else
  or on the core's default pins would leave them unattached), and CE/CSN are made GPIO outputs again.

`esp32/tests/test_lightremote.cpp` runs the driver byte for byte against a model of the chip (CE as a
wire, the RPD latch, power-up, the FIFOs, packets on the air): the old order reads 0 on a carrier, the new
one finds it. If Test radio still says "deaf" with 1.3.0, it is the hardware: the table above.

### What to expect

- **The state is assumed.** These lamps never say what they do: the state is what the gateway sent
  and what it heard the lamp's own remote send. Brighter/dimmer keys move the assumed value in steps.
  A lamp switched at the wall, or a key pressed out of the gateway's reach, is not seen.
- A light of a CCT remote has no brightness "by value": a value becomes steps from the assumed one
  (all the way down first when nothing is known).
- **What is verified**: the Mi-Light, PL1167, BLE-lamp and sniffer formats are implemented from the
  community's public descriptions and checked by unit tests (`esp32/tests/test_lightremote.cpp`), not
  against real lamps. A cloned Mi-Light remote keeps the last packet heard as a template, so a byte
  the description gets wrong comes from the real remote. If a lamp does not answer, learn its keys
  raw: that needs no knowledge of the format.
- Rolling-code remotes whose counter is protected by a checksum or encryption cannot be replayed. The
  SN-RF002 is one: it is followed, receive only (above).

**Settings** (also ZIGMon's Configure and the CLI): enabled, nRF24 on/off, BLE on/off, the pins,
transmit power, repeats per command, report heard keys, (1.3.0) the SN-RF002 sync word, the remotes (`objects`: name, protocol,
remote ID - read-only once cloned -, BLE variant, zones and their names, an "all zones" light,
repeats) and the learned keys (`objects`: name, remote, zone, what it does, counter byte).
CLI: `lightremote info|on|off`, `lightremote detect|sniff [stop]`, `lightremote pair <entity> [unpair]`,
`lightremote do <entity> <action> [attr value]`.

## 8g. Firmware 1.3.0: the board button, health, the data partition, downloads, the core dump, BLE complete

Everything new is **off by default**; nothing changes until it is switched on. ZIGMon 5.62 knows all of it
(`PROTOCOL.md` 5.2, 10.6 and 11.10); an older ZIGMon shows the new entities as they are.

### The board button (`button`)

The button of the board (GPIO 0: the SLZB-06Mg26U's, the DevKitC's **BOOT** button - keep it released while the
board powers up, held it starts the ROM's download mode). Switched on (*Board button* page):

- **An entity for ZIGMon**: `button.boot`, a button pressed on the gateway (`"input": true`). Its presses -
  **press**, **double press**, **triple press**, **long press** (0.8 s) - are events; ZIGMon 5.62 takes each as an
  action of the button's device: a binding in the Buttons editor ("a double press on the gateway's button switches
  the hall light"), a rule, the history.
- **On the gateway itself**, per press kind: *Nothing*, *Identify (blink)* or *Toggle the status LED* (by default a
  long press identifies).
- **Held 10 s and let go: restart** (on by default once the module is on). **Held 20 s and let go: factory reset**
  (off by default: switch *Factory reset on a 20 s hold* on). From 10 s on the LEDs count down (a blink a second),
  past 20 s they flash fast; the action is taken on release, so holding on to 20 s never restarts first.
- The presses are also **local events** on the gateway (`core_localevents.h`): code on the gateway (its own rules)
  can react to them without ZIGMon.

### Gateway health (`health`)

`health.temperature`: the chip's own temperature (ESP32-S3, ESP32-C3; the classic ESP32 has no sensor) as a
sensor ZIGMon records and graphs - the die's temperature, some 10-20 °C above the air in a closed case; an event
when it moves 0.5 °C. *Diagnostics* adds `health.diag`: uptime, free internal RAM (and its lowest), free PSRAM,
the Wi-Fi signal or the Ethernet link speed, every 5 minutes.

### BLE: the whole of BTHome, encrypted sensors, buttons and motion as entities

- **BTHome v2 complete**: every object of the format - temperature, humidity, pressure, illuminance, CO₂, TVOC,
  PM2.5/PM10, power, energy, voltage, current, distance, rotation, mass, dew point, counts, volume, gas, water,
  UV index, ... - are attrs of the sensor; its **binary sensors** (motion, window, door, opening, smoke, moisture,
  occupancy, presence, vibration, tamper, battery low, ...) are entities of their own (`blesense.<id>_motion`);
  its **buttons and dimmer** (a Shelly BLU Button, a Wall Switch 4 - four buttons -, an RC Button 4) are buttons
  pressed on the gateway (`blesense.<id>_button`, `_button1`..`_button4`, `_dimmer`): press, double, triple, long,
  long double, hold, rotate left/right. They appear when the device first sends them. A repeated frame (the same
  packet id) counts once.
- **Encrypted BTHome and Xiaomi MiBeacon v4/v5** (newer LYWSD03MMC stock firmware, door sensors, ...): give the
  sensor its **key** (32 hex digits; BTHome: the Shelly app shows it under the device's security settings;
  Xiaomi: the *bindkey* from the Mi Home cloud). The key is write-only: shown only as set (••a8), never again, never
  logged; `-` removes it. A wrong key shows on the sensor's card ("the key does not fit").
- **Find sensors** listens **actively** for its 30 s: the devices send their names with the scan response, so a
  Shelly BLU is listed as *Shelly BLU H&T* (`SBHT-003C`), *Door/Window*, *Motion*, *Button1*, *Wall Switch 4*,
  *RC Button 4*, *TRV* instead of "BTHome v2"; an encrypted one has *Add with key*.
- **The radio's time**: the ESP32 has one radio for Wi-Fi and BLE, so the scan listens 40 ms of every 100. While
  **Ethernet** carries the gateway and Wi-Fi is idle (*Ethernet only*, or *Ethernet first* with the cable in), it
  may listen all the time: switch on *Full radio time on Ethernet* (BLE sensors or BLE presence; shared). The scan
  line of both pages shows the share now (*radio 100 % (Ethernet)*).
- **A tag several gateways see** (BLE presence): its entity carries the tag's identity; ZIGMon 5.62 can follow it
  from room to room (Settings > Devices > ESP32 gateways: give each gateway its room under Rename, then switch the
  tag on under *BLE tags: which room*): the gateway that hears it best has it, until another is 6 dB stronger.
  The tag gets a device of its own with `room` (history, rules: `{Jan's phone.room} is Kitchen`).
  (phones) A person in ZIGMon (Settings → People → *BLE tag / phone*) is home while **any** gateway that has the
  same tag or phone sees it - one entry on their list is enough - and out once none does and their *Gone after* has
  passed; with UniFi Wi-Fi presence too, home while either says so. A person's presence is a rule condition
  ("only when Jan is home") and drives the presence triggers (arrives, leaves, first home, last left).

### The data partition: a log that survives restarts, events kept for ZIGMon, room for codes

The 16 MB flash has a data partition this firmware never used: the 9.9 MB `ffat` of our own builds, SLZB OS's
3.4 MB `spiffs` on an SLZB-06Mg26U flashed through SMLIGHT's web page. **System > Storage > Data partition >
Use the data partition**, then type **erase** (CLI: `datafs on erase`): **its current contents are erased**
(on the SLZB: SLZB OS's settings - SLZB OS starts afresh if you ever go back to it). It is then formatted
(LittleFS, or FAT for a FAT partition) and holds:

- **the log** of every line with its date, across restarts (two files of 256 KB): *Log* downloads it;
- **store-and-forward**: when ZIGMon has not asked for 90 s (its server down, the network cut), the gateway keeps
  every state change, press and received code in order (up to 512 KB). When ZIGMon is back it takes them first and
  puts them into its history **at the time they happened** - without running a rule, a binding or an alert for
  them (they are history, not news) -, then reads the state as it is now;
- **learned IR codes** beyond NVS's 6 KB (up to 64 KB: long raw codes of whole remotes); the codes that fit NVS stay
  there too.

*Stop using it* unmounts it (the contents stay until it is switched on again, which erases them).

### Downloads: firmware, partitions, the whole flash

- **Firmware page**: *Download* on the Running card (`ZigmonGateway-<ver>-<board>-app0.bin`, exactly the image: its
  length from its headers, the SHA-256 with it) and on the other slot's (`other-firmware-app1.bin` for another
  firmware - SLZB OS).
- **System > Storage**: a download icon per partition, and **Download full flash backup (16 MB)** with or **without
  NVS** (zeros instead of the settings). The whole flash, NVS and the core dump hold the gateway's secrets (the Wi-Fi
  password, the ZIGMon key, lock and sensor keys - and perhaps the other firmware's settings): they ask for the admin
  password again. One download at a time; a minute or two for 16 MB over the network (the web UI waits meanwhile).
  File name: `<hostname>-flash-<yyyymmdd>[-nonvs].bin`. **Restore** it with esptool over USB-C:

  ```
  esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash 0 zigmon-gw-d4e5f6-flash-20261129.bin
  ```

  (esptool v5: `esptool --chip esp32s3 -p /dev/ttyACM0 -b 921600 write-flash 0 <file>`). A backup without NVS comes
  back as a gateway with no settings (as after a factory reset), its firmware and data partition as they were.
- **ZIGMon** (Settings > Devices > ESP32 gateways > Firmware): a download per version of the repository
  (`ZigmonGateway-<ver>-<chip>[-<board>].bin`), an administrator's.

### The core dump

When the gateway crashed, the ESP-IDF keeps a core dump in the `coredump` partition. The System page then shows
**Last crash**: the task, the exception and its cause (`LoadProhibited`, ...), the program counter, the backtrace's
addresses (decode them with the ELF of the same build: `xtensa-esp32s3-elf-addr2line -pfiaC -e ZigmonGateway.ino.elf
<addresses>`), *Download* (the raw dump, for `esp-coredump info_corefile`) and *Clear*. A dump left by another
firmware (SLZB OS before ours) says so.

### For code on the gateway (module authors)

- `core_localevents.h`: `localevents::subscribe(fn, ctx)` hears every press of the board button and of BLE buttons,
  every turn of a BLE dimmer and every change of a BLE binary sensor (`{entity, kind, word, value, at}`), on the
  publisher's task with the gateway lock held - what local rules build on.
- `core_datafs.h`: `datafs::mounted()`, the persistent log (`logBytes`, `logRead`), the store-and-forward queue
  (`queue()` with `lock()`/`unlock()`, `queued()`, `zigmonAway()`) and blobs (`blobPut`, `blobGet`, `blobRemove`) for
  a module's own files.

### The other slot and SLZB OS

Flashed through SLZB OS's own web page (*Flash the custom firmware*), our image goes into one app slot and **SLZB
OS stays in the other**. The Firmware page says so - *The other slot holds another firmware (4.2 MB). The next update
overwrites it.* - with *Download* (keep a copy) and **Boot the other firmware** (the boot partition set to it, a
restart): the way back to SLZB OS without USB, while it is still there. ZIGMon's first update overwrites it.
## 8i. The radio's submodules (1.5.0, ZIGMon radio 1.1.0, ZIGMon 5.76)

Six submodules sit under **EFR32 radio**: indented under it in the menu, as cards on its page, switched on like every
module but **only while EFR32 radio is on**; all off by default. They need ZIGMon radio **1.1.0** (with an older radio
the page says what is missing and offers the update). Protocol: PROTOCOL.md 14.10.

| Submodule | What it does |
|---|---|
| **Zigbee monitor** (`zbmon`) | Listens to the house's Zigbee channel, headers only (never a payload, never a key): devices heard (learned, named, unknown), traffic per minute, air time, the network open for joining, a PAN ID conflict, a device rejoining over and over. Finds the network's channel itself; a capture for Wireshark (PCAP). |
| **Interference guard** (`rfguard`) | Noise and busy % of the channels against a learned baseline: interference on the Zigbee channel, jamming over the whole band, a quieter channel. |
| **Green Power** (`gpower`) | Battery-free Zigbee Green Power switches (Hue Tap, Friends of Hue): pairing, the device key (AES-CCM*), buttons as events. The key is sealed in backups, shown as its last 2 hex digits, cleared from the page once sent. |
| **BLE long range** (`blelr`) | BLE 5 extended advertising and the coded PHY the ESP32 does not hear, into the same BLE scan. |
| **Radio history** (`radiohist`) | Noise, busy % and frames per channel over 24 h and 7 days as heat maps; CSV. |
| **Range test** (`rangetest`) | Probes between two gateways (PAN 0x5A47, never a Zigbee network's): loss, RSSI and LQI both ways. |

ZIGMon raises **alerts** from them (jamming, interference, a new Zigbee device, the network open, a PAN ID conflict, a
storm; Settings → Alerts, "radio alerts", on by default). The desktop app shows a **Zigbee & radio** group in its overview
and a radio panel on each gateway; Stream Deck has a **Zigbee & radio** key.

Not tried on a real radio: RAIL timings, 802.15.4 receive, the coded PHY and Green Power's crypto with real switches are
checked only by simulation and tests.

## 8h. GPIO, I2C sensors, 1-Wire and local rules (1.3.0)

Four modules for things wired straight to the board. **All four are off by default**; each has its switch
(the web UI's module page, `<module> on|off` in the CLI, the first field of its section in ZIGMon's
*Configure*), and its lists are `objects` fields, so ZIGMon edits them like the gateway's own page does.
Every pin goes through the pin registry (section 8e): strapping, flash, PSRAM, USB and console pins are
refused, and so is a pin another module holds. On a board without a GPIO header (the SLZB-06Mg26U) a
module can be switched on only once its pins are set (pads you soldered wires to).

**Suggested free pins of an ESP32-S3-DevKitC-1 (N16R8):**

| Use | GPIO |
|---|---|
| I2C SDA / SCL (the defaults) | **8 / 9** |
| 1-Wire DQ (the default) | **14** |
| relays, inputs, buttons, PWM, counters | 15, 16, 17, 18, 21, 38, 39, 40, 41, 42, 47 |
| analog inputs (ADC1 only; ADC2 is unusable while Wi-Fi runs) | 1, 2, 4, 5, 6, 7, 8, 9, 10 |
| never | 0, 3, 45, 46 (strapping), 19, 20 (USB), 26-37 (flash, octal PSRAM), 43, 44 (UART), 48 (the RGB LED) |

The IR module suggests 4 and 5, the 433 MHz CC1101 10-13 and 6/7, the nRF24L01+ 11-13, 16, 17: pick
around what you already use.

### GPIO (`gpio`)

Each pin is one item (at most 16; 12 on the SLZB-06Mg26U) of a kind:

| Kind | Entity | Settings | Wiring |
|---|---|---|---|
| `output` | `switch` (on, off, toggle) | active low, at power-up (off / on / as it was), pulse (on for N ms, then off: a gate, a bell) | a relay board's IN; 5 V and GND to the board |
| `input` | `binary_sensor` | pull-up / pull-down / none, debounce, invert, shows as (door, window, motion, water leak, smoke) | a contact between the GPIO and GND (pull-up, invert) |
| `button` | `binary_sensor` (pressed) + presses | as an input, plus the long-press and double-press times | a push button between the GPIO and GND |
| `pwm` | `light` (a dimmer, brightness %) or `number` (a fan's level %) | frequency (1 kHz LEDs, 25 kHz a 4-pin fan), the lowest level when on, active low | a MOSFET's gate, a fan's PWM wire |
| `adc` | `sensor` | scale and offset (value = mV × scale + offset), unit, decimals, every N s | at most 3.1 V at the pin; a divider for more |
| `counter` | `sensor` (its total; attrs rate, pulses) | impulses per unit, the rate's unit and scale, the shortest gap, the edge; the meter's reading | an S0 output (S0+ to the GPIO, S0- to GND) or a reed contact, pull-up |

A **button's presses** are told apart on the gateway: single, double (a second press within the double-press
time) and long (held past the long-press time). Each press is a `gpio_received` event - ZIGMon makes it a
press of the gateway's *GPIO buttons* receiver ("Doorbell double") for its Buttons editor - and a local event
for the gateway's own rules. A **counter** counts in an interrupt (with the shortest gap as its debounce),
keeps its total in NVS (at most every 10 minutes or 500 pulses, and when it is stopped), and measures its
rate from pulse to pulse (exact however slow the flow; it falls once the pulses stop). *Reading* on its card
sets the total to what the meter shows.

CLI: `gpio info`, `gpio on|off`, `gpio set <id> on|off|toggle|<0-100>`.

### I2C sensors (`i2c`)

One bus, SDA and SCL as settings (100 or 400 kHz), several devices on it (at most 12; 8 on the
SLZB-06Mg26U), each a `sensor` whose value is its main quantity and whose attrs are everything it measures.
**Scan the bus** (the page, or `i2c scan`) asks every address 0x08-0x77 and suggests what answers: the
chip-id registers tell a BME280 from a BMP280 or a BME680, an INA226 from an INA219, a SHT4x from a SHT3x.

| Sensor | Address | Measures |
|---|---|---|
| BME280 / BMP280 | 0x76, 0x77 | temperature, humidity (BME280), pressure |
| BME680 (basic) | 0x76, 0x77 | temperature, humidity, pressure, gas resistance (one heater step, 320 °C) |
| SHT3x / SHT4x | 0x44, 0x45 (0x46) | temperature, humidity |
| AHT20 | 0x38 | temperature, humidity |
| BH1750 | 0x23, 0x5C | illuminance |
| VEML7700 | 0x10 | illuminance (gain 1/8, 100 ms: up to ~120 klx) |
| SCD40 / SCD41 | 0x62 | CO2, temperature, humidity (a value every 5 s) |
| SGP40 | 0x59 | VOC - the raw signal (SRAW), compensated with the humidity and temperature of another sensor on the bus; not Sensirion's VOC index |
| INA219 / INA226 | 0x40-0x4F | bus voltage, current, power (the shunt in mΩ and the largest current expected as settings) |

Each device has its interval, a temperature / humidity / pressure offset and a calibration factor for its
main value. The drivers are the firmware's own (`drv_*.cpp`), written from the makers' datasheets: no library
to install. Wiring: SDA to SDA, SCL to SCL, 3V3 and GND; most breakout boards carry their pull-ups.

CLI: `i2c info`, `i2c on|off`, `i2c pins <sda> <scl>`, `i2c scan`, `i2c add <kind> <0xaddr> <name>`.

### 1-Wire (`onewire`)

DS18B20 thermometers (and DS1822, DS1825), several on one GPIO: DQ to the GPIO with a **4.7 kΩ resistor to
3.3 V**, VDD to 3.3 V, GND to GND (parasite power is not supported). **Scan** lists the ROM ids on the wire
("28-0000a1b2c3d4"); each sensor is added by its ROM id with a name, a resolution (9-12 bits: 0.5 to
0.0625 °C, 94 to 750 ms) and an offset. Every interval one Convert T goes to all of them, then each is read
by its ROM id; the power-on value (85 °C) and a missing sensor are never taken as readings.

CLI: `onewire info`, `onewire on|off`, `onewire pin <gpio>`, `onewire scan`, `onewire add <rom> <name>`.

### Local rules (`localrules`)

"When → then" rules that run **on the gateway itself**, so a button still switches its relay while ZIGMon or
the network is down. At most 24 (16 on the SLZB-06Mg26U).

| When | Then |
|---|---|
| a button is pressed (single, double, long, any): a GPIO button, a BLE button | switch on / off / toggle: a GPIO output, a lamp of *Light remotes*, a 433 MHz socket |
| a binary sensor or a switch becomes on / off | press: a learned IR or 433 MHz code |
| a value rises above / falls below a threshold, with hysteresis | night light / full: a lamp |
| a time of day (local, NTP) on chosen days | the Status LED: identify, a colour, off, status |
| ZIGMon unreachable for N minutes | lock / unlock / open a Yeelock - **only with *Allow locks* on** (off by default) |

Each rule runs *always* or *only while ZIGMon is offline* (no signed request for *ZIGMon offline after*,
3 minutes by default), and has a cooldown. A threshold rule fires once when the value crosses it and again
only after it came back by the hysteresis (a value already past it at a start is not a crossing). The page
lists the rules with their switches, how often each fired and when; its editor picks the gateway's own
entities (and a button by pressing it). ZIGMon sees each rule as a switch (on = enabled; attrs `count`,
`fired_at`), edits them in *Configure*, and writes each firing (`localrule_fired`) into its events.

> **Allow locks** lets a rule open a lock with nobody asked. Leave it off unless you mean it; the rules
> that would move a lock do nothing while it is off.

CLI: `localrules info`, `localrules on|off`, `localrules run <id>`, `localrules enable|disable <id>`.

### Fallback rules from ZIGMon (PROTOCOL.md section 20)

The same idea without setting anything up here: in ZIGMon, open the gateway (Settings → Devices → ESP32 gateways → the
gateway → **Fallback**) and switch on **Fallback rules from ZIGMon** (off by default). ZIGMon then picks those of its own
rules and button bindings that this gateway can run by itself - one of *its* buttons or sensors switching one of *its*
outputs or lamps, or a Shelly plug on your network (over its local HTTP API, Gen1 and Gen2+) - and sends them, signed. It
sends them again whenever you change one. ZIGMon's page lists what runs on the gateway and what could not be translated,
and why (a Zigbee device only ZIGMon's coordinator reaches, a plug with a password - its password is never given to the
gateway -, a clock window, a second condition, a scene...). Nothing is approximated: a rule either keeps its meaning
(on / off / toggle, "then wait" - called off if the reason goes away -, the cooldown) or stays with ZIGMon.

They run **only while ZIGMon is offline** - no signed request from it for 60 s - and stop the moment ZIGMon is back;
ZIGMon then reads what they did, writes it into its events and reads the plugs they switched again. While ZIGMon is
online they cost nothing but a counter checked twice a second. At most 32; kept in NVS (never in a backup), forgotten on
unpair. The Local rules page shows them read-only under your own rules, which they never touch.

### What these need of the hardware

Verified natively (esp32/tests/test_generic.cpp): the drivers' maths against the datasheets' worked examples
(the BMP280 compensation example, the Sensirion CRC example 0xBEEF → 0x92 and the SGP40 default words, the
BH1750 example, the DS18B20 temperature table and Maxim's CRC example, Adafruit's INA219 calibration), the
scan's identification against simulated chips, the 1-Wire ROM search against a simulated bus of four
DS18B20s, debounce, the press types, the pulse counter, the rules engine. Not checked against real chips:
the I2C timing of each sensor, the BME680 gas and calibration layout, the VEML7700 above 1000 lx, the 1-Wire
bit timing on long cables, the ADC's calibration, the PWM on a real fan.

## 8i. More Wi-Fi networks, backup and restore, restarts and recovery (1.3.0)

### More Wi-Fi networks

The *Wi-Fi* page's network is network 1; **up to four more** can be set below it (*Fallback networks*), each
with a priority (1 = preferred). When the gateway cannot join a network within 20 s (or it drops and does not
come back within 20 s) it tries the next by priority; a failed one waits 30 s, doubling up to 10 minutes,
before it is tried again, and one seen in the last scan goes first. On a fallback it looks every 5 minutes
(*Switch back*) for a more preferred one in range (RSSI -75 dBm or better) and goes back to it. A fallback
always takes DHCP (network 1 keeps its static address and DNS). The passwords are write-only: shown as
"set ••xy", never logged, never in a backup without the passphrase. ZIGMon: the section `wifinets` of
*Configure*.

### Backup and restore

*System → Backup and restore* downloads **every setting of the gateway and its modules**: the network, the
Wi-Fi networks, time, the LED, the board settings, health, and each module with its devices - locks, BLE
sensors and tags, learned IR and 433 MHz codes, light-remote ids and raw keys, local rules, GPIO, I2C and
1-Wire - as versioned JSON. **Include the secrets** (Wi-Fi passwords, the admin password's hash, the ZIGMon
pairing, the Yeelock sign keys) seals them in the file with AES-256-GCM under a key from PBKDF2-HMAC-SHA256
(100 000 rounds) of a passphrase. The TLS private key is never in a backup: new hardware makes its own
certificate.

*Restore from a file…* uploads it and shows, per section, what would change, how many secrets it brings
(after the passphrase opens them), which pins this board does not have (a backup of another board profile:
those modules stay off and say why until the pins are changed), and the ZIGMon pairing as a choice of its own.
Choose all or some, type `restore`, and the gateway restarts with them.

**ZIGMon** keeps the gateways' backups in *Settings → Devices → Device backups*, beside the Shelly boxes':
*Back up*, *Restore…*, download, *Back up all that differ*, the scheduler, keep the newest N, and per
gateway *Restore by itself when it comes back empty* (off by default). Their secrets are sealed with a key
of the ZIGMon installation (in its database: ZIGMon's full backup carries it); only an administrator
backs up, restores or downloads. **Replace gateway** (the ⇄ button of a backup): pair the new board, choose
"restore this onto it", and the new gateway takes the old one's place - its devices keep their ids, history,
rules, scenes and Stream Deck keys; the old entry is retired.

### Restarts and recovery

*System → Restarts and recovery* (not the module *Gateway health* of section 8g):

- **Weekly reboot** (off by default): on chosen days at a time (local, it needs the clock), never within an
  hour of a start.
- **Connectivity watchdog** (off by default): restarts the gateway when the network (no address on Wi-Fi or
  Ethernet) or ZIGMon (paired, no signed request) has been missing for N minutes; after each restart that did
  not help the wait doubles, up to a day, so a ZIGMon that is down for days does not make the gateway restart
  all day.
- **Safe mode**: when the last three starts each ended by a crash (a panic, a watchdog, a brown-out) within
  a minute, the gateway starts with the network and the web UI only - no module runs - and every page says
  why. Look at the log, switch off or restore what crashed it, then *Restart normally*. A start that runs a
  minute clears the count; so does a reboot asked for.

ZIGMon: the section `recovery` of *Configure*; hello says `safe_mode`.

### Memory

Everything here takes its tables from PSRAM when switched on (bigAlloc) and nothing when off: GPIO ~4 KB,
I2C ~3 KB, 1-Wire ~1.5 KB (internal), local rules ~8 KB, the multi-Wi-Fi state ~0.5 KB, a backup being
uploaded up to 96 KB (64 KB on the SLZB-06Mg26U) only while a restore runs, its JSON twice that while it is
read. The SLZB-06Mg26U's tables are scaled down (`board::scaled`). These modules and features add about 220 KB
to the image (1.3.0 with all of it: 2.70 MB of the 6 MB app slot; the SLZB-06Mg26U 2.87 MB with the EFR32's firmware) and ~1 KB of internal RAM (the local rules'
inbox of local events).

## 9. The serial CLI

115200 baud, one command per line; Backspace works, quotes `"..."` / `'...'` and `\` escapes
are understood, arrow keys are ignored, Ctrl-C drops the line. `help` lists everything.

| Command | Does |
|---|---|
| `help [cmd]` | every command, one line each |
| `status` | firmware, uptime, Wi-Fi (SSID, IP, RSSI), time, pairing, modules |
| `wifi scan` / `wifi set <ssid> [password]` / `wifi forget` | Wi-Fi |
| `wifi static <ip> <mask> <gw> [dns]` / `wifi dhcp` | addressing |
| `wifi mode [off\|client\|sniffer]` | (1.3.0) the Wi-Fi mode (section 18); `wifi mode client` always switches Wi-Fi back on |
| `wifisniff` / `wifisniff aps\|stations\|channels\|alerts` / `wifisniff on\|off` | (1.3.0) the Wi-Fi sniffer |
| `hostname <name>` | mDNS `<name>.local` |
| `net` | what the gateway has now and every network / time setting (section 8b) |
| `net dns auto` / `net dns <dns1> [dns2]` | DNS from DHCP / manual (also with DHCP) |
| `net ntp <s1> [s2] [s3]` / `net ntp interval <min>` / `net ntp sync` | NTP servers, interval, sync now |
| `net tz <POSIX>\|<Area/City>\|list` | the time zone, e.g. `net tz Europe/Prague` |
| `net fmt 24h\|12h [dmy\|mdy\|ymd]` | clock and date format |
| `net txpower auto\|<dBm>` / `net powersave on\|off` / `net redirect on\|off` | radio, power save, the :80 redirect |
| `net test dns <host>` / `net test tcp <host> <port>` / `net test https <url>` / `net test ntp` / `net ping [ip]` | network tests (`net test last` repeats the result) |
| `mem` | internal RAM and PSRAM, the mbedTLS allocator, task stacks |
| `password` | set the admin password (asked twice, echoed as `*`) |
| `webinit` | re-open the first-run password page for 10 minutes |
| `fingerprint` | the certificate's SHA-256 |
| `pair` / `unpair` | show a pairing code / forget ZIGMon |
| `time [unix]` | show the clock (UTC and local) or set it (Unix seconds) |
| `modules` | each module, on or off, its version and its entities |
| `<module> on\|off` (`led enable\|disable`) | switch a module on or off (1.1.0) |
| `blesense list\|learn\|found` / `blesense add <MAC> <name>` / `blesense del <id>` / `blesense scan <window> <period>` | BLE sensors (section 8d) |
| `blepresence list\|learn\|found` / `blepresence add <name> ibeacon <UUID> [major] [minor]` / `blepresence add <name> mac <MAC>` / `blepresence set <id> <thr> <away>` / `blepresence del <id>` | BLE presence (section 8d) |
| `blepresence phones` / `blepresence phone <host> [name]` / `blepresence addphone <name> <IRK>` | Phones in BLE presence: the paired ones, one added by its key (section 8d, PROTOCOL.md 11.13) |
| `yeelock list` | the locks with battery and last result |
| `yeelock add <name> <SN> <signkeyhex>` / `yeelock key <id> <hex>` / `yeelock del <id>` | manage locks |
| `yeelock scan` | nearby `EL_*` locks (results in the log) |
| `yeelock check <id>` | reach + key test (never unlocks) |
| `yeelock do <id> open\|unlock\|lock\|battery` | run an action |
| `yeelock fetch <zone> <username>` / `yeelock import <SN>...\|all` | import from the Yeelock account |
| `led info` | the LED's pin, mode, brightness and colour |
| `led off\|status\|manual` | the LED's mode (`off` is the default) |
| `led pin <gpio>` | the LED's data pin: 48 or 38 on an S3 board, `-1` = none |
| `led bright <1-255>` / `led color <name>` | brightness / the manual colour (and mode `manual`) |
| `led test [colour]` | red, green, blue, white for 3 s (or one colour): is the pin right? |
| `led red info\|on\|off\|status\|identify` | the second (plain GPIO) LED: its settings, its mode |
| `led red pin <gpio> [low]` | its GPIO (`-1` = none); `low` = lit when the pin is LOW |
| `led red test` / `led red find` | blink it for 3 s / blink every allowed GPIO for 2 s each to find it (section 8a) |
| `identify [s]` | blink the LED white/cyan for s seconds (1-120, default 10) |
| `ir info` / `ir on\|off` / `ir pins <send> <recv>` | (1.1.0) the infrared module: its state, on/off, its GPIOs |
| `ir learn [stop]` / `ir send <button>` / `ir ac <unit> on\|off\|resend\|<mode>\|<°C>` | learn codes (printed here), send a button, control an AC unit |
| `rf433 info` / `rf433 on\|off` / `rf433 learn [stop]` | (1.1.0) the 433 MHz module |
| `rf433 send <p:bits:value[:µs]>` / `rf433 add <id \| name \| kind \| code...>` | send a code once; add a learned code by hand |
| `eth` / `eth priority eth_first\|eth_only\|wifi` | Ethernet (W5500): its state; the network priority (section 16) |
| `eth dhcp` / `eth static <ip> <mask> <gw> [dns1] [dns2]` / `eth dns auto\|<dns1> [dns2]` | Ethernet's address and DNS (tried first, as for Wi-Fi) |
| `board` / `board radio reset\|run` / `board rj45 on\|off` / `board link <gpio\|-1>` / `board eth <sck> <miso> <mosi> <cs> [int] [rst]` | the board profile, the radio chip, the RJ45 and link LEDs, the W5500's pins (from the next start) |
| `log [error\|warn\|info\|debug]` | set the level, show recent lines |
| `fw` | firmware: the running and the other slot (version, build, valid), an update in progress, the trial, the last outcome, what ZIGMon offers |
| `fw rollback` | boot the firmware in the other slot (on trial, like an update) |
| `fw mark-valid` | keep a firmware on trial now |
| `fw github` | (1.1.0) updates from GitHub: on or off, the source, the newest version seen, the last error |
| `fw github on` / `off` | switch updates from GitHub on or off (off by default) |
| `fw github url <https://.../>` / `default` | the folder holding `firmware.json` (default: the ZIGMon repository) |
| `fw github check` | look on GitHub now (`fw github` shows the result) |
| `fw github install [downgrade]` | install the newest version from GitHub (`downgrade` to accept an older one) |
| `reboot` | restart |
| `factory-reset` | erase everything (asked twice) |

### The console in the web UI (1.3.2)

No USB cable near the gateway (an SLZB-06Mg26U on Ethernet)? **Console** in the web UI (the menu, under System) runs the same
commands: type a line and press Enter, or tap a quick command (`help`, `status`, `efr32radio status`, `mem`). Up/Down
walk the history (kept for the browser session), Tab completes a command's name, Ctrl+L clears, Copy copies the
output. One line at a time; a command answers within 10 s (a longer one shows its output so far), at most 32 KB.

- `webinit` and `password` stay on the serial port (the password is changed on System > Password); `yeelock fetch`
  is the Yeelock page's cloud import. Keys are never shown in full here either (as on the rest of the web UI).
- `reboot`, `factory-reset` (and the admin password), `fw rollback`, `fw boot-other`, `fw github install`, `datafs on`,
  `wifi forget` and `unpair` ask you to type a word first; the answer comes back before the gateway restarts.
- The commands and their output are not logged (only "console: a command ran (by admin)"), and a line with a
  password (`wifi set ...`) is masked and kept out of the history.
- It costs the gateway nothing while it is not used: no polling, no background task; each command's buffer is
  freed as soon as it has answered. PROTOCOL.md section 11.12 has the API.

## 10. Factory reset

```
zgw> factory-reset
zgw> factory-reset YES        (within 30 s)
```

or *System > Factory reset* in the web UI (type `FACTORY RESET` and the password). It erases the
whole NVS: Wi-Fi, admin password, ZIGMon pairing, every module's settings (all locks and keys)
and the certificate, then reboots as new. In ZIGMon, remove the gateway and pair it again.

## 11. Troubleshooting

| Symptom | Cause / fix |
|---|---|
| Serial monitor silent | Wrong USB port for the *USB CDC On Boot* setting (section 2); baud 115200. |
| "Sketch too big" | *Partition Scheme* **Custom** (section 2): it uses the sketch's partitions.csv (2 × 6 MB app slots) and the IDE then allows any size. Over 6 MB the firmware does not fit the app slot; an image over 3 MB does not go over the air into a gateway still on the old 3 MB layout - move it first (section 8c). |
| NimBLE compile errors (`getServices`, `getDevice`...) | An old firmware (1.0.0) with NimBLE-Arduino 2.x: use this firmware, which takes 1.4.x and 2.x. |
| `httpd_req_async_handler_begin` not declared | Very old core (ESP-IDF < 5.1): add `#define GW_HTTPD_ASYNC 0` at the top of `gw_config.h`; ZIGMon then polls instead of long polling. |
| `esp_crt_bundle.h` not found / `esp_crt_bundle_attach` undefined | The core lacks the certificate bundle: `#define GW_YEELOCK_CLOUD 0` in `yeelock_cloud.h` (the manual and yeehack ways remain). |
| Log: `mbedtls_ssl_setup returned -0x7F00`, `ESP_ERR_MBEDTLS_SSL_SETUP_FAILED`, `httpd_accept_conn: session creation failed`, or the cloud import "ran out of memory for the TLS session" | Internal RAM is exhausted (-0x7F00 = `MBEDTLS_ERR_SSL_ALLOC_FAILED`). Check that PSRAM is enabled (*Tools > PSRAM: OPI PSRAM* on an N16R8; the boot line says "PSRAM found"), then `mem`: "mbedTLS PSRAM first" means TLS uses PSRAM. Close other browser tabs on the gateway, turn off the :80 redirect (`net redirect off`). The cloud import retries once after closing the web sessions. |
| Browser says 431 / "header too large" | Too many cookies for the gateway's address: open it by IP or in a private window. |
| Web UI "set the admin password first" | No password and the 10-minute window passed: `password` or `webinit` in the CLI. |
| Lock "not found" | Out of range or wrong S/N; wake the lock (touch it) and *Scan*. BLE range through a drawer is ~5 m. |
| "could not connect" | The Yeelock app on a phone holds the connection: close it. |
| "Wrong sign key" | The key does not belong to this lock (or the lock was re-added to an account, which changes the key): import it again. |
| "the gateway's clock is not set" | No NTP: pair ZIGMon (it sets the time), or *Use this browser's time*. *Network > Network tests > NTP* (`net test ntp`) shows whether UDP 123 gets through; try another NTP server. |
| Cloud import: "does not resolve" / "no connection" / "certificate" | *Network > Network tests*: DNS, TCP 443, then HTTPS for `api.yeeloc.com`. A DNS failure: set manual DNS (e.g. 1.1.1.1). Certificate flags "not yet valid / expired": the clock (NTP test). |
| Network settings came back after a minute | Safe apply: the gateway was not connected with the new ones within 60 s (wrong router, mask or DNS?); the previous ones returned. |
| ZIGMon: "certificate changed" | The gateway was factory-reset (new certificate): re-pair in ZIGMon and compare the new fingerprint. |
| Pairing "locked" | Five wrong codes: wait 15 minutes. |
| The RGB LED stays dark | That is the default (mode `off`). If `led test` shows nothing either, the LED is on the other pin: `led pin 38` (or `48`), then `led test` again (section 8a). |
| The red LED is always on and nothing turns it off | It is the board's power LED, wired to 3V3: no GPIO switches it. `led red find` (or *Find the pin*) blinks every allowed GPIO; if none of them blinks the red LED, that is the answer (section 8a). |
| The second LED is lit when it should be dark, and dark when lit | It is wired active-low: `led red pin <gpio> low`, or tick *Active low* and save. |
| The RGB LED is lit at power-up | Only for the first moment: the firmware writes it dark first thing. If it stays lit, `led pin` names another pin than the LED's: set the right one. |
| A lock takes a moment to react | See *Why a lock takes a moment* below; *Last command* on the lock's card says where the time went. |
| A BLE sensor is "Waiting" or "Unavailable" | Not heard (yet, or for 15 min): is it in range (its signal on the card, -90 dBm and weaker misses packets)? A LYWSD03MMC needs ATC/PVVX firmware (section 8d); *Find sensors* says "encrypted" for the stock one. The module must be on. |
| A tag flaps between here and away | Raise *Away after*, or lower *Here from* by 5 dB; tags that only send while moving need minutes. |
| A phone is never "here" | Its own address changes: add it with *Add a phone* (BLE presence, section 8d) - paired once, it is recognised by its key. Paired again after a factory reset of the phone. |

**Why a lock takes a moment.** A command is a BLE connection, a time packet, the command packet
and the lock's answer: usually 1-2 s, of which connecting is most. Since 1.1.0 the gateway keeps
each lock's address (no scan after a reboot), finds the lock's characteristics directly, sends the
two packets back to back, reads the battery only after the answer (and at most hourly), shows
"Connecting... / Sending... / Waiting..." while it works, and keeps the connection for
*Stay connected* seconds (default 20) so that a second command is quicker still - that costs the
lock a little battery while it lasts, and the Yeelock app can't connect meanwhile; set 0 to
disconnect at once. Each lock's card shows where the last command's time went (*Last command*:
"connect 1240 ms, send 35 ms, UNLOCK_CMP after 610 ms, total 1.9 s"), and so does the log. A
first command after a lock moved, or with a weak signal (-85 dBm and worse), takes longer: it
rescans (up to *Scan time*) and connects again.

## 12. Security notes

- No secret is ever printed in full (serial, web, log, API): the UI shows "set (..xy)" at most.
- NVS is not encrypted by default: someone with the board in their hands can read the keys from
  flash. Keep the gateway where strangers can't take it, or enable flash encryption + NVS
  encryption (ESP-IDF; outside the Arduino IDE's options).
- Don't expose the gateway to the internet (no port forwarding). ZIGMon reaches it on the LAN.
- (1.15.5) The single sign-on from ZIGMon (section 6, PROTOCOL.md 27) is only as strong as ZIGMon's own sign-in: an
  administrator of ZIGMon can open the gateway's page without its password. The token travels in the URL's fragment
  (never sent to a server, never in a Referer), lives 30 s, works once and only while the gateway is paired.
- Request bodies are capped at 8 KB, JSON is parsed with nesting limits, all string fields are
  length-checked, and comparisons of secrets are constant-time.

## 13. Writing a new module

A module is one class implementing `gw::Module` (`core_module.h`), in one new file, plus one
registration line in `ZigmonGateway.ino`:

```cpp
// mod_relay.cpp - a relay on a GPIO, as entity "relay.main" (type "switch").
#include "core_module.h"
#include "core_events.h"
#include "core_jobs.h"
#include <Preferences.h>

namespace gw {
namespace {
class Relay : public Module {
 public:
  const char* id() const override { return "relay"; }          // also the CLI word, NVS "m_relay"
  const char* name() const override { return "Relay"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "switch"; }
  void begin() override {
    Preferences p; p.begin(nvsNamespace().c_str(), true); pin_ = p.getUChar("pin", 4); p.end();
    pinMode(pin_, OUTPUT);
  }
  void describe(JsonArray out) override {
    JsonObject e = out.add<JsonObject>();
    e["id"] = "relay.main"; e["module"] = "relay"; e["type"] = "switch"; e["name"] = "Relay";
    JsonArray a = e["actions"].to<JsonArray>(); a.add("on"); a.add("off");
    e["attrs"].to<JsonArray>(); e["confirm"].to<JsonArray>();
  }
  void state(JsonObject out) override { stateOf("relay.main", out["relay.main"].to<JsonObject>()); }
  bool stateOf(const char* eid, JsonObject st) override {
    st["available"] = true; st["value"] = on_ ? "on" : "off"; st["busy"] = false;
    st["attrs"].to<JsonObject>(); st["last"] = nullptr; return true;
  }
  CommandResult command(const char* eid, const char* action, JsonObjectConst) override {
    if (strcmp(action, "on") && strcmp(action, "off")) return CommandResult::fail(400, "on or off");
    char job[12]; jobs::create(eid, action, job);
    on_ = !strcmp(action, "on"); digitalWrite(pin_, on_);
    jobs::finish(job, true, on_ ? "on" : "off");               // emits the "result" event
    return CommandResult::accepted(job);
  }
  void settingsSchema(JsonObject s) override {
    JsonObject f = s["settings"].to<JsonArray>().add<JsonObject>();
    f["key"] = "pin"; f["label"] = "GPIO"; f["type"] = "number"; f["min"] = 0; f["max"] = 48;
  }
  void settingsGet(JsonObject v) override { v["pin"] = pin_; }
  bool settingsSet(JsonObjectConst in, String& err) override { /* validate, save to NVS */ return true; }
 private:
  uint8_t pin_ = 4; bool on_ = false;
};
}  // namespace
Module* relayModule() { static Relay r; return &r; }
}  // namespace gw
```

and in `ZigmonGateway.ino`: declare `namespace gw { Module* relayModule(); }` and add
`gw::registry::add(gw::relayModule());` in `registerModules()`. That's all: ZIGMon detects
`relay.main` as a switch, the web UI draws its page from the schema, `relay ...` reaches the
module's `cliCommand()`.

The contract a module keeps:

- **Entities** (`describe`): `id` = `<module>.<item>`, `type` one of `lock`, `switch`, `sensor`,
  `binary_sensor`, `button`, `cover`, `number`, `select`, `text`, (1.1.0) `climate`; `actions`; `attrs`
  (`{key,label,type,unit,min,max}`); `confirm` (actions ZIGMon must confirm). A `number` may
  carry `unit`, `min`, `max`, `step`; a `select` its `options`; a `set` action gets
  `args: {"value": v}` (PROTOCOL.md section 8).
- **STATE** (`stateOf`): `available`, `value`, `busy`, `attrs`, `last` (`action`, `ok`, `at`,
  `msg`), small (it is kept per event, up to ~380 bytes).
- **Slow work** (radio, I/O that waits): never in `command()`. Create a job
  (`jobs::create`), answer 202, do the work on a task (BLE work: a `ble::Job` subclass submitted
  with `ble::submit()`, which runs on the shared BLE task), then `jobs::finish()`. Use
  `events::emitEntity(id, "state")` for changes nobody asked for.
- **Locking:** module methods are called with the gateway lock held; `loop()` and your own tasks
  are not, so take `gw::Guard` there before touching shared state.
- **Settings schema** (`settingsSchema`): `{"settings":[FIELD...], "collection":{...}}` where
  FIELD is `{key,label,type,required,min,max,unit,pattern,help,placeholder,options}` and `type`
  is `text`, `number`, `bool`, `select`, `secret` (write-only, shown masked, empty keeps the
  stored value), `password` (sent once, never shown) or `slug`. A `collection` (`key`, `title`,
  `item`, `max`, `fields`, optional `discover`, `check`, `import` / `imports`, `switch`) makes the web UI draw
  item cards with add / edit / delete, a scan tab, a check button and an import flow, backed by
  `itemsGet/itemSave/itemDelete/discoverStart/discoverGet/webCall`. `imports` are the Add sheet's tabs; one with
  `"kind": "file"` is the key-file drop zone (`"format"`: `tuya`, the default, or `yeelock` - which parser of
  app.js reads the file). `switch` (`{call, key, hint}`) puts an on/off switch on each item's card: it posts
  `{id, enabled}` to `/x/<call>`, an item with `"enabled": false` is drawn greyed with only its switch, Edit and
  Delete; `describeOff()` names such items' entity ids for ZIGMon (PROTOCOL.md 5.4).
- **Secrets:** never log or print them; mask with `maskSecret()`; declare CLI arguments that
  carry one in `cliSecrets()` so the CLI echoes them as `*`; wipe buffers with `secureZero()`.
- **NVS:** your namespace is `m_<id>` (`nvsNamespace()`); factory reset clears it.
- **On and off (1.1.0):** the core gives every module the switch `enabled` (kept in its
  namespace). `begin()` only loads the settings (it runs for an off module too); `start()` brings
  the module up (tasks, tables, pins) at boot when it is on and when it is switched on; `stop()`
  takes it down. Return false from either when that can't be done safely now: the gateway then
  saves the switch and restarts. `enabledByDefault()` is false unless you override it.
  `description()` is one line for ZIGMon. A collection may also be a settings field of type
  `objects` (`item_fields`, `item_label`, `max_items`, `can_add`, PROTOCOL.md 11.5), which puts it
  in ZIGMon's remote configuration; `"web": false` keeps a field out of the web UI's form.
- **BLE advertisements (1.1.0):** subscribe a `blescan::Listener` (`core_blescan.h`) in `start()`
  and unsubscribe in `stop()`; `onAdvert()` gets every advertisement with the gateway lock held.
- **Pins** on the ESP32-S3-N16R8: **don't use GPIO 35, 36, 37** (the octal PSRAM), nor 26-32
  (flash), 19/20 (native USB), 43/44 (UART0, the CLI on the COM port); 0, 3, 45, 46 are strapping
  pins (avoid as outputs at boot). Good free pins: 1, 2, 4-18, 21, 38-42, 47, 48 (48 drives the
  RGB LED on many boards).
  (1.1.0) Record the pins your module drives in the pin registry (`core_pins.h`: `pins::set()`
  while it runs, `pins::clear()` when it stops) and check new ones with `pins::problem()`, so
  modules never share a GPIO.

## 14. Developing and tests

```
esp32/tests/run.sh                 # needs only g++ (and python3, node for the web checks)
python3 tools/esp32-embed-web.py   # after editing web/: regenerates web_assets.h
python3 esp32/tests/webmock.py 8099   # the web UI against fake data at http://127.0.0.1:8099/
python3 esp32/tests/webmock.py 8099 ble   # (1.1.0) BLE sensors and presence on ("ble-empty": on, nothing added)
python3 test/mockesp.py 20361 --fw110  # (1.1.0) ZIGMon's fake gateway with the module switch and the BLE modules
python3 test/review5601_esp32_storage.py   # (1.1.1) the System page's Storage card (Playwright, webmock)
python3 test/review5601_esp32_blenames.py  # (1.1.1) Find nearby / Find sensors: what each device is
python3 esp32/tests/webmock.py 8099 ble-known   # (11.11) the BLE lists with what ZIGMon already has
python3 test/review563_ble_known_ui.py     # (11.11) "Already in ZIGMon as ..." on the gateway's page (Playwright, webmock)
python3 test/review563_ble_known.py        # (11.11) ZIGMon's side: the list it sends, what a gateway heard of it
python3 esp32/tests/webmock.py 8099 sniffer-unifi   # (18.5) the Wi-Fi sniffer with your network from ZIGMon (UniFi)
python3 test/review5632_wifisniff_unifi_ui.py  # (18.5) "Your network from ZIGMon (UniFi)" on the gateway's page (Playwright, webmock)
python3 test/review5632_wifisniff_unifi.py     # (18.5) ZIGMon's side: the description, opt-in, the push
python3 esp32/tests/webmock.py 8099 sniffer-jam   # (18.6) attacks on your network and jamming (also sniffer-watch, sniffer-learn)
python3 test/review5633_wifisniff_attacks_ui.py  # (18.6) the "Attacks and jamming" card (Playwright, webmock)
python3 test/review562_partitions.py   # the sketch's partitions.csv, the source package, the 6 MB image limit (a warning over 3 MB)
python3 test/esp32_web_console.py      # (1.3.2, 11.12) the Console page: chips, history, Tab, no request while idle (Playwright, webmock)
```

(1.3.2) `tests/test_console.cpp` checks the web console's rules (PROTOCOL.md 11.12: webinit, password and secret
dumps refused, the typed confirmations, the factory reset's password), its bounded capture (cut at 32 KB, private
keys withheld, no buffer left allocated after a command), the rate limit and the gate; `run.sh` also checks its
wiring (one dispatcher, nothing logged but "a command ran", nothing resident).

(1.1.0) `tests/test_ble.cpp` checks the BLE sensor formats against advertisement byte vectors
(ATC1441, PVVX, MiBeacon, Mi Flora, SwitchBot, Govee, BTHome v2, encrypted and truncated frames,
random bytes) and the presence logic (iBeacon, matching, the smoothed RSSI, threshold, hysteresis,
the away timer across a millis() wrap); the unit tests also cover the Yeelock job's steps, its
timing text, the kept address and connection window. (1.1.1) `tests/test_bleident.cpp` checks what a device
is said to be against vectors built from the public formats (names from the advertisement and the
scan response, UTF-8 and the 32-byte cap, iBeacon, Eddystone UID/URL/TLM/EID, Apple Continuity,
Swift Pair and CDP, Fast Pair, SmartTag, Tile, Chipolo, Exposure Notification, the sensor formats,
Appearance, services, the company table, the address types, malformed and random packets).

`run.sh` builds and runs the unit tests of the portable parts (request signing and
verification, the pairing proof and gate, PBKDF2, Yeelock packets and notification decoding,
the cloud request's form encoding, the CLI tokenizer and line editor, the replay ring, the
event ring, sessions and the login throttle; the Status LED's pin rules, brightness, status
signals, identify timing and save debounce, and its rgbLedWrite/neopixelWrite layer against
recording stubs; the second LED's pin rules, modes and blink patterns, the pin finder's steps and
its GPIO writes, active-high and active-low; the network, time and format settings: addresses, masks, DNS, host names, URLs,
NTP lists, POSIX time zones and every preset, date/time formats, TX power, TLS error texts, and
the safe-apply timer; (1.0.3) the firmware marker built at compile time and found across chunk
boundaries, version compare and downgrade detection, the image header check, chunk offsets, the
1 MB/min rate bucket, the trial timer and the rollback's boot decision, a signed 16 KB binary
chunk, the remote configuration's field checks and error mapping, the generated password; (1.1.1) in
`test_storage.cpp` the partition names and kinds, the app image's size from its headers (made-up
images and the released `esp32/dist/` one) and an app slot's state; 1.1.0, in
`test_irrf.cpp`: raw IR timing packing and its caps, the code text forms and records, the climate
state machine and its NVS record, the binary_sensor hold, the repeat filter, on/off pair matching,
the ir/rf433 settings checks, the /config list lines and the pin registry) against a vendored SHA-256/SHA-1, asserting the
vectors of `PROTOCOL.md` section 7; then it syntax-checks every source file for the S3, the
ESP32 and the C3 against the stub headers in `tests/stubs/` (Arduino core 3.x, ESP-IDF 5,
mbedTLS 3, NimBLE-Arduino 1.4 and 2.x, ArduinoJson 7; 1.1.0: IRremoteESP8266, rc-switch,
SmartRC-CC1101-Driver-Lib, also built without them), also with the bootloader's app rollback
on (1.0.3; else the NVS fallback is built), with a core whose mbedTLS cannot
move to PSRAM and without PSRAM task stacks; then it checks that `web_assets.h` is current, that
the page carries exactly one inline script whose SHA-256 is in its CSP, and that the script
parses. The web UI is served as one file: `tools/esp32-embed-web.py` inlines `app.css` and
`app.js` into `index.html`. `webmock.py`'s `irrf` and `irrf-learn` states show the Infrared and 433 MHz pages on (they are off
in every other state); its `fw-*` states show the Firmware page (an upload there really runs begin / chunk /
finish; `python3 test/mockesp.py --image 1.0.4 /tmp/fw.bin` makes a fake image).
`test/mockesp.py` is ZIGMon's fake gateway: it speaks all of `PROTOCOL.md` 10. `webmock.py` with `WEB_DIR=<unpacked dir>` (from
`tests/unpack_assets.py`) serves exactly those bytes with the firmware's CSP.

(1.1.0) `tests/test_ghupdate.cpp` checks the Ed25519 verification against signatures OpenSSL
made (as `tools/make-release.sh` makes them) and RFC 8032's vector, with tampered messages,
tampered signatures, a non-canonical `s` and a key that is not a point; SHA-512; `firmware.json`
parsing (malformed, oversized, a build listed twice, a bad file name); the source URL; versions,
the chip and the install rules. `run.sh` also checks that the release key compiled into
`core_ghlogic.cpp` is `deploy/release-keys/zigmon-release-1.pub`. `webmock.py`'s `fw-github` and
`fw-github-error` states show the GitHub section on the Firmware page.

Source map: `core_*` is the core (config, net, crypto, cert, https, auth, pairing, events, CLI,
log, jobs, BLE task, registry, signal; 1.0.2: `netcfg` the portable settings checks, `settings`
the JSON sections, `nettest` the network tests, `worker` the network worker, `memdiag` memory; 1.1.1:
`storage` the flash and its partitions, `partlogic` their portable rules; 1.0.3: `ota` the updates and the rollback, `otalogic` their portable rules,
`marker` the firmware marker, `cfgschema` the remote configuration's fields; 1.1.0: `pins` the pin
registry, `ed25519` signature verification, `ghlogic` and `ghupdate` the updates from GitHub), `api_*` the request handlers
(1.0.3: `api_fw` the updates, `api_config` the remote configuration), `mod_*` the modules,
`yeelock_*` the Yeelock protocol, `led_*` the Status LED's logic and its write layer, `irrf_*`
(1.1.0) the IR and 433 MHz modules' portable logic (code storage, climate, matching, settings), (1.1.1)
`ble_ident` what a BLE device is (`ble_identjson.h` its JSON), `web/` the
web UI.

## 14a. The released build (`esp32/dist/`)

`tools/build-firmware.sh` compiles the firmware the way every release carries it, with nothing
installed on the system: it puts a pinned `arduino-cli` and everything the build needs into a
cache outside the repository (`$XDG_CACHE_HOME/zigmon-fw`, else `~/.cache/zigmon-fw`;
`ZIGMON_FW_CACHE` overrides it), compiles, and writes `esp32/dist/` (only the latest build):

| File | What |
|---|---|
| `ZigmonGateway-<ver>-esp32s3.bin` | the OTA app image (what *Export Compiled Binary* gives); carries the `ZGWFW1` marker |
| `ZigmonGateway-<ver>-esp32s3-slzb-06mg26u.bin` | the same for the SLZB-06Mg26U (`-DGW_BOARD=GW_BOARD_SLZB06MG26U`); its marker ends `\|slzb-06mg26u\|` |
| `ZigmonGateway-<ver>-esp32s3-slzb-06mg26u-factory.bin` | its first flash over USB-C, written at 0x0: bootloader, partition table, boot_app0, the app (section 16) |
| `ZigmonGateway-<ver>-esp32c5.bin` | (1.7.0) the OTA app image for a generic ESP32-C5 board (section 20) |
| `ZigmonGateway-<ver>-esp32c5-ws-c5-wifi6-kit.bin` | (1.7.0) the same for the Waveshare ESP32-C5-WIFI6-KIT (`-DGW_BOARD=GW_BOARD_WS_C5KIT`), and `...-factory.bin` its first flash over USB, written at 0x0 (its bootloader sits at 0x2000 in it) |
| `ZigmonGateway-<ver>.zip` | the source package for Arduino IDE: (1.7.0) `README.txt` and a folder per board (`ESP32-S3-N16R8/`, `SMLIGHT-SLZB-06Mg26U/`, `Waveshare-ESP32-C5-WIFI6-KIT/`, `ESP32-C5-N16R8/`), each with `ARDUINO-IDE.txt` (the Tools menu) and the sketch folder `ZigmonGateway/`: exactly the files of `esp32/ZigmonGateway/`, `gw_config.h` naming that board (ZIGMon hands it to the browser as `ZigmonGateway.zip`) |
| `firmware.json` | the version, the protocol, each build (chip, file, size, SHA-256, build time, FQBN, board settings), the source package, what it was built with, `sources_sha256` (a hash over the sketch's files) |
| `firmware.json.sig` | its Ed25519 signature by the release key, made by `tools/make-release.sh` |

Pinned: **arduino-cli 1.6.0**, **esp32 core 3.3.13**, NimBLE-Arduino **2.6.0**, ArduinoJson
**7.4.3**, IRremoteESP8266 **2.9.0**, rc-switch **2.6.4**, SmartRC-CC1101-Driver-Lib **2.5.7**, RF24 **1.4.11**.
Board: `esp32:esp32:esp32s3:FlashMode=qio,FlashSize=16M,PartitionScheme=custom,PSRAM=opi,CDCOnBoot=default`
(ESP32S3 Dev Module, QIO 80 MHz, 16 MB, *Custom*, OPI PSRAM, USB CDC On Boot disabled, the rest
default). The partition table is the sketch's `partitions.csv` (2 × 6 MB app slots; the build checks
it took it); `PartitionScheme=custom` takes it and sets no size limit of its own (16 MB), so
`tools/build-firmware.sh` refuses an image over 6 MB itself, the app slot, and warns (without failing)
when one is over 3 MB: gateways still on the old 2 × 3 MB layout cannot take it over the air and must
be moved first (section 8c). The SLZB-06Mg26U's: the same with *DIO 80MHz*, *QSPI PSRAM*
(`PSRAM=enabled`), *USB CDC On Boot* enabled (`CDCOnBoot=cdc`, its only port is the USB-C) and
`-DGW_BOARD=GW_BOARD_SLZB06MG26U`. In `firmware.json` every build names its `board` (`"generic"`, or
the profile's id; the Arduino IDE settings are in `ide`); `builds` holds the generic builds, one
per chip, as ZIGMon 5.60 and the 1.1.0 firmware read it, and `board_builds` the other boards' (which
they skip). A board build also names its `factory` image. More chips or boards: `BUILDS` in the script. `tools/build-firmware.sh --check` (and `tools/make-release.sh`, which
refuses to release otherwise) checks that `esp32/dist/` is the build of the sources as they are:
the version is `GW_FW_VERSION`, `sources_sha256` matches, and every file is the one described.

## 15. Credits

The Yeelock protocol knowledge (packets, notification codes, GATT characteristics, the cloud
endpoints) comes from **[aso824/yeehack](https://github.com/aso824/yeehack)** (Apache-2.0)
and the original reverse engineering in **[cnrd/yeelock](https://github.com/cnrd/yeelock)**.
The firmware is an independent C++ implementation; see [`NOTICE`](NOTICE).

## 16. The SMLIGHT SLZB-06Mg26U (Ethernet, PoE)

The SLZB-06Mg26U is a Zigbee coordinator: an **ESP32-S3R2** (2 MB quad PSRAM, 16 MB flash), a
**WIZnet W5500** Ethernet chip (powered by **PoE 802.3af** or **USB-C**) and an **EFR32MG26**
Zigbee radio. With this firmware it is a ZIGMon gateway **on Ethernet**: no Zigbee (your Zigbee
runs elsewhere); the EFR32 is held in reset - or, with the module EFR32 radio, put to work as a second
radio (section 17).

**What works:** Ethernet (DHCP or static, DNS, Ethernet first with Wi-Fi as the fallback, or
Ethernet only with the Wi-Fi radio off), Wi-Fi, the web UI, ZIGMon's pairing and signed API, the
updates (from ZIGMon, the web UI and GitHub - only this board's image), mDNS, every BLE module
(Yeelock, BLE sensors, BLE presence), the status LED (LED1) and a link LED (LED2), the serial CLI on
the USB-C port. **What does not:** Zigbee (the EFR32 is not used); **Infrared and 433 MHz** (and
the nRF24 of a light-remote module) need GPIOs, and the board has **no free GPIO header** - those
modules switch on only once their pins are set, to pads you soldered wires to.

### The pin map, and where it comes from

SMLIGHT's own ESPHome board definition of the 06xU family ([smlight-tech/slzb-esphome],
`hw_defs/06xu/r1_73.yaml`, board revision 1.73) and an independent firmware for the SLZB-06MU
([ostaninkf/slzb-06mu-bridge], `main/board.h`, read from a running board over JTAG and checked against
SMLIGHT's file) agree on every pin. The SLZB-06Mg26U is a member of that family (same PCB, another
EFR32); not checked on this very board here: **every pin below is a setting** (System > Board, the
CLI `board`, ZIGMon's section `board`), so a wrong one is fixed without a rebuild.

| GPIO | What | Confidence |
|---|---|---|
| 42 / 41 / 39 | W5500 SCK / MISO / MOSI (SPI3, 20 MHz) | high: both sources |
| 2 | W5500 CS | high |
| 38 | W5500 INT | high |
| 40 | W5500 RST | high |
| 46 | LED1, **active low** (status) | high (both say inverted) |
| 45 | LED2, **active low** (here: lit while Ethernet has a link) | high |
| 1 | the RJ45 jack's LEDs, enabled **low** | high |
| 0 | the button = the ESP32-S3's BOOT strap (download mode) | high |
| 21 | EFR32 RESET, active low (held low = in reset) | high |
| 16 | EFR32 BOOT (bootloader strap), active low: left an input | high |
| 17 / 18 | EFR32 UART: ESP TX / ESP RX (115200) | high |
| 14 / 15 | EFR32 UART RTS / CTS | high |
| 43 / 44 | I2C SCL / SDA (UART0 is not wired out) | medium: SMLIGHT only |
| 4 / 5 | USB-C CC1 / CC2 sense (ADC) | medium: SMLIGHT only |
| 47 | USB host/device select, inverted: left alone | medium: SMLIGHT only |
| 48 | PoE-to-USB power pass-through: left alone (so no WS2812 on 48 here) | medium: SMLIGHT only |

**The EFR32's UART on this board** (firmware 1.3.2): the ESP32's RX (GPIO 18) <- **PA06**, its TX (GPIO 17) -> **PA05**,
its CTS (GPIO 15) <- **PB00**, its RTS (GPIO 14) -> **PB01** - the EFR32's USART0 is TX PA06, RX PA05, CTS PB01, RTS PB00
here (SMLIGHT's own images and the Gecko bootloader use these; ZIGMon radio finds them by discovery). The community
images of the radio modes (Zigbee coordinator, router - also its 64-children build -, Thread RCP) are built from the
builder's manifests for the older **SLZB-06Mg26**, with **TX PA05, RX PA06**: swapped for this board. The gateway opens its
UART the image's way for them - RX on GPIO 17, TX on GPIO 18, RTS/CTS not driven (the router and the RCP use no flow
control, the coordinator software flow control) - switched only while the EFR32 is held in reset; the bootloader (every
install) and ZIGMon radio keep GPIO 17 TX / 18 RX. The EFR32 page's radio mode card says it (*UART: image TX PA05 ->
ESP GPIO 17 (swapped for this board)*); GET /radio-mode carries it as `"uart"`.

GPIO 45 and 46 are strapping pins; the board's own LEDs are allowed on them. Every pin the board wires
to its own parts is claimed for `board` (or `eth`), so no module can take it.

[smlight-tech/slzb-esphome]: https://github.com/smlight-tech/slzb-esphome
[ostaninkf/slzb-06mu-bridge]: https://github.com/ostaninkf/slzb-06mu-bridge

### 1. Back up the original SMLIGHT firmware first

The whole 16 MB flash, over USB-C, with [esptool](https://docs.espressif.com/projects/esptool/)
(`pip install esptool`, v4.8 or newer; v5 also takes `read-flash`). The ESP32-S3 has a built-in
USB-Serial/JTAG: the port is `/dev/ttyACM0` on Linux, `/dev/cu.usbmodem*` on macOS, `COMx` on
Windows. esptool resets it into download mode by itself; if it does not connect, see step 2.

```
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 flash_id
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 read_flash 0 0x1000000 slzb-06mg26u-original.bin
```

`flash_id` must say 16 MB. The file is exactly 16 777 216 bytes; keep it (and a copy). It holds
SMLIGHT's firmware, its settings and the Zigbee network keys of the EFR32's last use.

**To restore it** (the board as it came):

```
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash 0 slzb-06mg26u-original.bin
```

Or SMLIGHT's own web flasher (smlight.tech, *Flasher*: it writes their current firmware over USB-C
in a Chromium browser), then their web UI's updates.

### 2. Download mode

Usually not needed: esptool resets the ESP32-S3 into its ROM bootloader over the USB-C port. If it
cannot connect (the running firmware does not answer the reset): **unplug** USB-C and the Ethernet
(PoE) cable, **hold the button** (GPIO 0 = BOOT), plug **USB-C** in, release the button after a
second. The ROM bootloader is then on the USB port until the next reset. A pin or a paper clip
reaches the button through the case's hole.

### 3. Flash this firmware

**With esptool** (no Arduino IDE): `esp32/dist/` has the board's first-flash image
`ZigmonGateway-<ver>-esp32s3-slzb-06mg26u-factory.bin` (the bootloader, the partition table,
boot_app0 and the app, from 0x0). The flash is erased first: SMLIGHT's partition table and settings
go (the backup above has them).

```
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 erase_flash
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash --flash_mode dio --flash_size 16MB \
    0x0 ZigmonGateway-1.1.0-esp32s3-slzb-06mg26u-factory.bin
```

Later updates need no cable: ZIGMon, the web UI's Firmware page or GitHub install
`ZigmonGateway-<ver>-esp32s3-slzb-06mg26u.bin` (the OTA image) - never the generic one, and a
generic gateway never takes this one (both check the image's marker, `...|slzb-06mg26u|`).

**With the Arduino IDE:** in `gw_config.h` uncomment `#define GW_BOARD GW_BOARD_SLZB06MG26U`, then
*Tools*: **ESP32S3 Dev Module**, *Flash Mode* **DIO 80MHz**, *Flash Size* **16MB (128Mb)**,
*Partition Scheme* **Custom** (it uses the sketch's partitions.csv, 2 × 6 MB app slots), *PSRAM* **QSPI PSRAM**, *USB Mode*
**Hardware CDC and JTAG**, *USB CDC On Boot* **Enabled** (its only serial port is the USB-C), *Erase
All Flash Before Sketch Upload* **Enabled** the first time, the rest default. Upload.

### 4. The first boot: Ethernet

Plug the network cable in (a PoE 802.3af switch or injector powers the board; without PoE, USB-C
does). With no Wi-Fi set up, the board's default priority is **Ethernet first**: it takes an
address by DHCP and is reachable at once - `https://zigmon-gw-xxxxxx.local/` or the address your
router shows (the LED2 lights with the link). The first-run password page is open for 10 minutes
after the boot (or set the password with `password` in the serial monitor at 115200 baud on the
USB-C port; `webinit` opens the page again). There is no captive access point in this firmware:
without a cable, the way in is the USB-C serial console (`eth`, `wifi set ...`), as on any board.

- **Network page:** *Network priority*: **Ethernet first** (Wi-Fi joins only while Ethernet has
  had no address for 12 s, and leaves 10 s after it has one again), **Ethernet only** (the Wi-Fi
  radio off: BLE gets all the air time), **Wi-Fi only**. Ethernet's own address (DHCP or static)
  and DNS. A change is tried first and kept only if the gateway has an address again (on either
  network) within 60 s.
- **CLI:** `eth` (its state), `eth priority eth_first|eth_only|wifi`, `eth dhcp`,
  `eth static <ip> <mask> <gw> [dns1] [dns2]`, `eth dns auto|<dns1> [dns2]`; `board` (the profile,
  the radio, the pins), `board radio reset|run`, `board rj45 on|off`, `board link <gpio|-1>`,
  `board eth <sck> <miso> <mosi> <cs> [int] [rst]` (from the next start).
- **PoE:** 802.3af (class 0-3, at most about 13 W; the board takes 1-2 W). USB-C and PoE may both be
  plugged in: the board picks its power itself (GPIO 48, which this firmware leaves alone). For the
  first flash, USB-C alone is enough.
- **The status LED** is LED1 (the led module's second LED, *status* mode: solid when all is well,
  blinking while offline or pairing); LED2 shows the Ethernet link; the RJ45 LEDs are on (System >
  Board switches them off).

### Using the hardware to the full (1.3.0)

Checked on a real SLZB-06Mg26U running 1.2.0 (flashed through SLZB OS's web page, so SMLIGHT's partition table: app0
and app1 of 6.3 MB, `spiffs` 3.4 MB, `coredump` 64 KB, `nvs` 20 KB): the W5500 on the profile's pins (100 Mbit full
duplex, DHCP), NTP, mDNS, HTTPS, 2 MB quad PSRAM (1.95 MB free after the start), 154 KB of internal RAM free, the
EFR32 held in reset on GPIO 21, BLE scanning (BTHome Shelly sensors, AirTags, AirPods identified). 1.3.0 then:

- **The LEDs by name**: the Status LED page shows **LED1 (status)** (GPIO 46, active low: off / on / status /
  identify; status by default) and **LED2 (link)** (GPIO 45: *link* - lit while the cable has a link -, off, on,
  status, identify), and none of the WS2812 settings (the board has none).
- **The button** (GPIO 0) as an input: section 8g.
- **The data partition**: SLZB OS's `spiffs` (3.4 MB) becomes the log, the events kept for ZIGMon and the codes'
  room once switched on (section 8g).
- **The BLE scan gets the radio** on Ethernet (*Full radio time on Ethernet*), and the Network page suggests
  **Ethernet only** once the cable has held an hour without a drop (a hint, never a change): with it the Wi-Fi radio
  is off.
- **The flash header**: the Storage card shows the flash's mode and clock as SMLIGHT's bootloader set them up (its
  own image header): **DIO 80 MHz** on this board, not what our image was built for.
- **Light remotes** default to the BLE backend (the nRF24 needs pins the board does not have) and claim no pin.
- **Backup over the network**: the whole flash as a file (section 8g), when esptool over the USB-C port stalls (the
  ESP32-S3's USB-Serial/JTAG on some Windows machines, esptool issue 936).
- **SLZB OS in the other slot**: noted on the Firmware page, downloadable, bootable (section 8g).

The **EFR32MG26** stays in reset here; using it as a second radio is separate work.

### Memory (2 MB PSRAM)

The build (1.3.0): **about 92 KB of static internal RAM** (94 116 bytes of 320 KB), the image 2.39 MB (of the
6 MB app partition of our scheme; SMLIGHT's slots are 6.3 MB). Measured on the board with 1.2.0: 154 KB of internal
RAM and 1.95 MB of PSRAM free after the start. PSRAM holds what is big and rarely touched; on this board it is planned like this
(the worst case, everything on at once):

| In PSRAM | At most |
|---|---|
| mbedTLS: three HTTPS sessions of the web server + one outgoing (the network worker, GitHub) | ~170 KB |
| Wi-Fi and lwIP buffers (`SPIRAM_TRY_ALLOCATE_WIFI_LWIP`; none with *Ethernet only*) | ~100 KB |
| JSON documents of one request (GET /zigmon/v1/config is the largest) | ~40 KB |
| a request body (a 16 KB OTA chunk) and the GitHub download's 4 KB piece | ~20 KB |
| the event history (64 events here instead of 128) and the log (256 lines) | ~60 KB |
| task stacks moved to PSRAM (the network worker) | ~12 KB |
| the modules' tables when on (BLE sensors and presence: their learn lists are 16 / 24 here instead of 24 / 32; IR buttons; 433 MHz codes) | ~60 KB |
| (1.3.0) BLE sensors' larger tables (every BTHome quantity: ~400 B a sensor, 20 sensors, 16 learn rows) | ~15 KB |
| (1.3.0) the data partition when on: the log's buffer (4 KB) and LittleFS's caches (4 files open at most) | ~10 KB |
| (1.3.0) a download: one 4 KB piece at a time | 4 KB |
| (1.3.0) GPIO (12 items), I2C (8 devices), local rules (16) when on | ~10 KB |
| (1.3.0) a configuration restore while it runs: the uploaded file (64 KB here) and its JSON | ~190 KB |

That is about **0.55 MB of 2 MB** (0.75 MB for the minute a configuration restore runs), so ~1.25 MB stays
free at the worst (the board button, health, the core dump and the duty change add nothing worth counting). The System page's Memory card shows the
real figures, and warns when the build has less PSRAM than the board (a wrong *Tools > PSRAM*).

### What needs the real board

The pin map is from the sources above; the logic is tested natively and with mocks, and both images are compiled. The
W5500 starting on these pins, the link LED and LED1's polarity, the EFR32 staying quiet in reset,
PoE vs. USB-C power with GPIO 47/48 left alone, the USB-C console (USB CDC On Boot), and the 2 MB QSPI
PSRAM need a check on the device. `board` and `mem` in the serial monitor, and the System page,
show what the firmware found.

## 17. The EFR32 as a second radio (SLZB-06Mg26U, module `efr32radio`)

The SLZB-06Mg26U's **EFR32MG26** is a fine 2.4 GHz radio (+20 dBm, a more sensitive receiver than the
ESP32's). If you do not use the stick for Zigbee, the module **EFR32 radio** puts it to work with our own
firmware for it, **ZIGMon radio** (`efr32/`, built from Silicon Labs' Simplicity SDK; no Zigbee, no BLE
stack, just the radio):

- **A second BLE receiver.** Every BLE advertisement it hears goes to the same place as the ESP32's own:
  BLE sensors, BLE presence, Find nearby, the Light remotes' BLE. With *Keep the ESP32's own BLE scan*
  off (the default) the ESP32's radio is left to Wi-Fi and the Yeelock locks. Filters (weakest RSSI,
  address prefixes, repeats) run on the EFR32.
- **A BLE transmitter.** The Light remotes' BLE lamp commands go out on it; a beacon (iBeacon, or BTHome
  with the EFR32's temperature) if you want one.
- **Mi-Light and XN297-style remotes without an nRF24L01+.** Its raw GFSK radio (250 kbps / 1 / 2 Mbps)
  is the Light remotes module's 2.4 GHz radio (*2.4 GHz radio: EFR32*, the default on this board): clone,
  pair, the sniffer, learned keys - as with an nRF24.
- **A 2.4 GHz spectrum page.** It sweeps 2400-2483 MHz in 1 or 2 MHz steps: a live bar chart with the
  peak held, Wi-Fi channels 1/6/11 and the Zigbee channels marked, a waterfall, the quietest Zigbee
  channel and the quietest of Wi-Fi 1/6/11 - to choose your Wi-Fi's and your Zigbee network's channels.
  ZIGMon gets each Zigbee channel's noise as a sensor (`efr32radio.noise_11` .. `noise_26`) and the
  EFR32's state and temperature.

Off (the default), the EFR32 stays **held in reset** as before.

**Install ZIGMon radio** (once): System is fine, the gateway runs; *EFR32 radio* page → switch it on.
It finds SMLIGHT's Zigbee firmware ("Another firmware") and holds the chip in reset again. In *Firmware*
type **REPLACE** and press **Install ZIGMon radio** (the image, ~80 KB, is built into the gateway's
firmware). It goes over the EFR32's own Gecko bootloader (XMODEM, ~10 s), the EFR32 restarts, and the
page shows *ZIGMon radio* with the version, the temperature and the UART pins it found. CLI:
`efr32radio on`, `efr32radio install zigmon REPLACE`, `efr32radio` (the state).

**Back to Zigbee:** download SMLIGHT's Zigbee coordinator firmware for the SLZB-06Mg26 (a `.gbl`,
EFR32MG26) from SMLIGHT (smlight.tech: the web flasher's / the firmware list) and on the *EFR32 radio*
page press **Restore Zigbee firmware**, choose the file, type REPLACE. Then switch the module off (the
chip is held in reset; set System → Board → radio *run*, or flash SMLIGHT's ESP32 firmware back, to use
Zigbee again). ZIGMon cannot fetch that file for you: no stable public download address was found
that this firmware could check.

**Risks: low.** Only the application area of the EFR32's flash is written, **never its bootloader**
(a `.gbl` carrying a bootloader or Secure Engine upgrade, or writing below 0x08006000, is refused). The
bootloader starts whenever the gateway holds BOOT low at reset, whatever the application is, so a `.gbl`
can always be put back - also with SMLIGHT's own tools. The ESP32's side never drives a line the EFR32
might drive (pin discovery drives the EFR32's TX and RTS lines only when they float).

**What is not verified on a real board** (the code is tested natively and against simulators,
efr32/README.md has the details): the EFR32's UART pins (found at run time, PROTOCOL.md 14.2), whether
SMLIGHT's bootloader takes an unsigned `.gbl` (community builds are unsigned and do install on SMLIGHT
sticks; a bootloader that demands signatures refuses it and nothing is written), the 39 MHz crystal, the
GFSK PHYs against real Mi-Light/XN297 remotes, the RSSI calibration of the spectrum.

**Step by step on the real board, safest first:**
1. Back up the ESP32 (section 16, step 1). Switch the module on: the page should say *Another firmware:
   Zigbee NCP (EmberZNet, EZSP/ASH)* - only reads, nothing written.
2. *Bootloader version*: it should show `Gecko bootloader 2.x`. If not, stop here and report the log.
3. Install ZIGMon radio. *ZIGMon radio* and the UART pins should appear within ~15 s. If the bootloader
   refuses it, it reports an error and the Zigbee firmware stays.
4. BLE sensors / presence on: their adverts now arrive (*BLE: N adverts to the scanner*).
5. *Spectrum* on: Wi-Fi channels should stand out where your access points are.
6. Light remotes, *2.4 GHz radio: EFR32*: Detect with your Mi-Light remote.
7. Restore Zigbee (above) to check the way back works.

### 17.1 Updating the radio firmware (1.3.0)

The EFR32 radio page has a **Radio firmware** card, the twin of the gateway's Firmware page:

- **What runs** (ZIGMon radio and its version, or *Zigbee NCP* / *unknown*), and **the version in this gateway
  firmware** (always at hand): *Install* / *Install again* / *Downgrade to …* (an older one only after a confirm).
- **Updates from ZIGMon:** the radio images in ZIGMon's firmware repository, offered to this gateway; *Install* asks
  ZIGMon, which installs it if it allows install requests (as for the gateway firmware).
- **From GitHub:** *Check GitHub* / *Install* - the same switch as the gateway firmware (*Firmware → Updates from
  GitHub*, off by default), the same signed `firmware.json` (its `radio_builds`), checked before anything is sent.
- **Upload a .gbl** (as before): ZIGMon radio, or SMLIGHT's Zigbee to go back (typed REPLACE).

**The safety net.** The EFR32 has one application slot. So the gateway keeps the image that ran before (the
last ZIGMon radio it installed, in memory and, with the data partition on, across a restart; else the built-in
one); after installing a ZIGMon radio it restarts the EFR32 and wants it to answer with the new version within
6 s - if it does not, it writes the one before back and says so (*Not installed, the one before is back*).

**From ZIGMon** (Settings → Devices → ESP32 gateways → Firmware): the repository has a **Radio firmware** table:
*Get latest from GitHub* brings the radio image with the gateway firmware (the built-in entry, replaced by the
next one; an uploaded image never touched), a ZIGMon radio `.gbl` can be dropped in, *Update radios…* sends one to
one, several or all SLZB-06Mg26U gateways (only those; their EFR32 radio module must be on), with the progress, a
cancel, a downgrade confirmed, and *Automatic radio firmware updates* in the update window (its own switch, off by
default).

**Diagnostics** (the *Diagnostics* card): *Link test* (50 pings over the UART, their round trips) and *Radio
self-test* (1 s of receiving on 2440 MHz - valid RSSI samples, minimum and maximum - then one advertisement and its
TX done). The status card shows the radio set-up (*RAIL up*, the RF path, the state, a step that failed and the last
RAIL error - by name: the RAIL call and its status decoded, e.g. *RAIL_StartRx invalid parameter (0x21)*), *Received* (packets, CRC failures, filtered, repeats, forwarded, radio events) and the link counters
with the requests made while the EFR32 was starting apart. The setting *RF path* picks the EFR32's other 2.4 GHz port.

### 17.2 Radio modes: Zigbee coordinator, Zigbee router, Thread RCP

The EFR32 radio page has a **Radio mode** card. Besides ZIGMon radio, the EFR32 can run:

- **Zigbee coordinator (EmberZNet NCP)** for Zigbee2MQTT or ZHA. The gateway bridges the NCP's UART (115200, software
  flow control) to **TCP port 6638**, as SLZB OS does. In Zigbee2MQTT:

  ```yaml
  serial:
    port: tcp://<the gateway's address>:6638
    adapter: ember
  ```
  (ZHA: "EZSP" radio, the same `socket://<address>:6638` path.)
- **Zigbee router (EmberZNet)**: the stick joins your Zigbee network on its own and extends the mesh; nothing is bridged.
  The gateway talks to the router image's console (115200, no echo): after a start it asks `version`, and the page's
  **Zigbee router** card shows what the router says - joined or not, node ID, EUI64, PAN ID, extended PAN ID, channel, TX
  power, its parent, **children** (each EUI64, node ID, type; N of the table's size) and **neighbours** with LQI, counters
  and what it printed of its own - read every 45 s while the page is open and after every action. Buttons: **Join a
  network** (network steering; permit joining in Zigbee2MQTT / ZHA first - the image also tries by itself every 15 s while
  it has no network), **Identify** (its LED blinks 10 s), **Restart router** (the RESET line pulsed; the gateway keeps
  running), **Leave network…** (typed LEAVE), and a **console** box (one line to its CLI; the answer is shown on the page
  only, never logged). A router whose console does not answer is shown *assumed running*. (Before 1.3.0's fix the probe
  sent an empty line, which a CLI without echo answers with nothing at all, so every router was "assumed".)
- **Thread RCP (OpenThread)** for an OpenThread border router on another host, bridged to **TCP 6639** (460800 baud). On
  the host: `socat -d pty,raw,echo=0,link=/tmp/ttyEFR32 tcp:<gateway>:6639`, then `otbr-agent -I wpan0 -B eth0
  'spinel+hdlc+uart:///tmp/ttyEFR32?uart-baudrate=460800'` (the card shows these lines with the right address).

In these modes the EFR32's BLE receiver and transmitter, the 2.4 GHz remotes and the spectrum are **off** (they are ZIGMon
radio's); the ESP32's own BLE scan takes over for BLE sensors and presence.

**The page follows the mode.** Its header (*Radio mode*) says the mode, its state (running / assumed / not answering),
what runs, the image (e.g. *EmberZNet router 8.0.3.0*, from the pin or the uploaded file's name), the chip and the
bootloader, and holds the switch. Below it only what belongs to the mode: ZIGMon radio - its status, the link test and
self-test, the spectrum; the router - the cards above; the coordinator / the RCP - the **bridge** card (address and copy,
the client with its port and since when, the last activity each way, bytes, drops, reconnects, refusals, flow control, what
the NCP / RCP answered, the Zigbee2MQTT lines and the ZHA path, or the socat / otbr-agent lines and the HA OTBR add-on
hint, **Restart radio**; an empty allow-list is said in red). The gateway never talks to the radio while a bridge client
is connected. The *Radio firmware* card names the mode's image, its pin in the signed release, *Install again…* and
*Check pinned images*; ZIGMon radio stays one *Switch…* away (no "not ZIGMon radio" alarm in a mode chosen on purpose).
The **settings** are grouped and shown for the mode only (ZIGMon radio: BLE receiver, transmitter and remotes, spectrum,
radio, beacon; coordinator: the bridge with port 6638; RCP: the bridge with port 6639; the router: none - its channel,
network and TX power are its own); the other modes' settings stay saved, folded under *Settings of other modes*.

**The bridge is closed by default.** Nobody connects until you put the client's address into *Bridge: allowed clients*
(module settings, or ZIGMon's Configure; addresses or networks, `192.168.1.20, 10.0.0.0/24`). *Bridge: only over
Ethernet* refuses connections that come in over Wi-Fi. One client at a time: a reconnecting Zigbee2MQTT takes over from
its old connection at once. The card shows the client, the bytes passed both ways, anything dropped, refusals and
XON/XOFF; **Reset radio** pulses the EFR32's RESET line (GPIO 21) with the client staying connected.

**Switching** (*Switch…* on a mode, type REPLACE) installs the mode's image over the Gecko bootloader. The coordinator
must then answer as an NCP (ASH), the RCP as an RCP (Spinel), within 6 s, or ZIGMon radio is put back. Switching away
from the coordinator **stops your Zigbee network** (its keys are in the NCP's flash: back up Zigbee2MQTT's coordinator
first, and use the same image family when going back). The images:

- **ZIGMon radio**: built in.
- **EmberZNet NCP / router, OpenThread RCP**: Silicon Labs stacks, **not built by ZIGMon**. The release ships the
  community builds of darkxst/silabs-firmware-builder (branch SiSDK, Simplicity SDK 2024.6.3) for the SLZB-06Mg26 in
  `esp32/dist/`, unchanged, listed with size and SHA-256 in the signed `firmware.json` (efr32/README.md, "Radio modes";
  licences in `esp32/dist/efr32-third-party-NOTICE.txt`):

  | Mode | Image | UART |
  |---|---|---|
  | Zigbee coordinator | `slzb06Mg26_zigbee_ncp_8.0.3.0_sw_flow_115200.gbl` (EmberZNet 8.0.3 NCP) | 115200, XON/XOFF |
  | Zigbee router | `slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl` (EmberZNet 8.0.3, 6 end-device children) | 115200 |
  | Zigbee router, 64 children | `slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl` (ZIGMon's build of the same, efr32/manifests) | 115200 |
  | Thread RCP | `slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-1fceb225b_gsdk_2024.6.3_460800.gbl` (OpenThread 2.5.3.0) | 460800, no flow control |

  Where the switch takes it from: **Pinned in the signed release** - with *Updates from GitHub* on, the gateway fetches it
  from its GitHub source (beside `firmware.json`) and installs it only if it is exactly that file and of the mode's kind;
  or, from ZIGMon, **From ZIGMon's repository** - *Get latest from GitHub* in ZIGMon's Firmware card fetches them too
  (radio images of the SLZB-06Mg26U only) and ZIGMon sends the one of the mode to the gateway (it needs no internet then).
  **The router's builds**: the release pins both routers (firmware.json `radio_third_party`, the 64-children one with
  `"variant":"64children"`), so *Switch…* / *Install again…* on the Zigbee router offers **Standard (6 end-device
  children)** or **64 children (ZIGMon build)** (the installed one marked), from GitHub or from ZIGMon's repository (its
  *Build* choice); the page names the installed build (*EmberZNet router 8.0.3.0 (64 children)*) and offers an update
  only within it, never the other build in its place.
  Any other `.gbl` (SMLIGHT's coordinator firmware for the SLZB-06Mg26 from smlight.tech, another build) is **uploaded**
  on the page; its kind is checked too (a Zigbee application for the Zigbee modes, a Thread one for the RCP).
- *Already installed* only tells the gateway the mode (nothing written), e.g. after flashing with SMLIGHT's tools.

**Step by step: the SLZB as Zigbee2MQTT's coordinator.** (1) Back up Zigbee2MQTT if it has a network on another
adapter; (2) on the gateway's card in ZIGMon (or the EFR32 radio page) *Switch mode…* → *Zigbee coordinator*, image *From
ZIGMon's repository* (or *Pinned in the signed release*), type REPLACE; (3) wait for *runs* - the NCP answered ASH at
115200 with software flow control; if it does not answer within 6 s ZIGMon radio is put back and *Last switch* says so;
(4) put Zigbee2MQTT's host into *Bridge: allowed clients* (or *Allow ZIGMon's host* when it runs beside ZIGMon); (5) in
Zigbee2MQTT's `configuration.yaml`: `serial: {port: tcp://<gateway>:6638, adapter: ember}` (the card has the lines with
the right address and a copy button). **The Thread RCP** the same way (*Thread RCP*, then the border router's two lines
the card shows; the RCP must answer Spinel at 460800). **The router**: *Zigbee router*, then permit joining in your Zigbee
network; the card says *assumed running* (a router says nothing over the UART) unless its console answers.

**Notes.** These community builds are **not tested by ZIGMon on this board** (the board-specific settings come from the
builder's SLZB-06Mg26 manifests: USART0 on PA05/PA06, the 39 MHz crystal). A switch never writes the EFR32's **Gecko
bootloader**, so you can always go back: *Switch mode…* → *ZIGMon radio* (built in), or SMLIGHT's own firmware (uploaded,
or SMLIGHT's flasher).

CLI: `efr32radio mode`, `efr32radio mode zigmon REPLACE`, `efr32radio mode zigbee_ncp REPLACE` (the pinned image),
`efr32radio reset`. PROTOCOL.md 14.8 has the details and ZIGMon's API.

**What needs the board:** the NCP/RCP/router images on this stick (unsigned community builds install on SMLIGHT sticks;
the 39 MHz crystal and PA05/PA06 as in their manifests), Zigbee2MQTT over the bridge under load (the native tests push
300 KB through the pump with a stalling client and lose nothing; the real UART and lwIP are not tested here), and the
router's console (the samples the parsers are tested with are written from the Simplicity SDK's printf formats; the
2024.6.3 image may word a line differently).

## 18. The Wi-Fi mode and the Wi-Fi sniffer (1.3.0, module `wifisniff`)

On a gateway that Ethernet carries (the SLZB-06Mg26U, or a board with a W5500 wired), the Wi-Fi radio is free.
The **Wi-Fi page** has a *Wi-Fi mode* card with three choices (also `wifi mode ...` in the CLI and the `wifi` section
of ZIGMon's Configure; PROTOCOL.md 18):

- **Client**: the station, as always. With the network priority *Ethernet first*, Wi-Fi waits as the fallback.
- **Off**: the radio stops and its driver is unloaded (its RAM is free; BLE gets the whole radio - switch on *Full
  radio time on Ethernet* in BLE sensors or BLE presence). It is the network priority *Ethernet only* - one setting,
  the Network page shows the same. **Allowed only while Ethernet has an address**, and tried first: if the gateway
  has no address within 60 s, Wi-Fi comes back. On the serial console, `wifi mode client` always switches it on.
- **Sniffer**: the radio listens to the Wi-Fi around. While Ethernet carries the network it hops the 2.4 GHz
  channels (1-13 in Europe; all, a list, or one fixed channel; 250 ms each). On a board **without Ethernet** the
  station stays connected and the sniffer listens on its channel only - labelled *same channel*, never taking the
  network away (so it sees your own channel's traffic and attacks on it, not the other channels). With *Ethernet
  first* and the cable pulled, Wi-Fi rejoins as the fallback and the sniffer waits.

The **Wi-Fi sniffer** page (its own module, switched by that mode) has tabs:

- **Access points**: SSID (hidden ones marked, named once a probe response gives it away), BSSID, vendor (a compact
  table of common makers; a locally administered address is *randomised*), channel and width, 802.11n/ac/ax and the
  spatial streams, signal (smoothed, min/max), security (Open / WEP / WPA / WPA2 / WPA3 / WPA2+WPA3 / OWE, PMF,
  Enterprise, WPS), beacon interval and beacons per second, country, stations seen (and its own BSS Load), first
  and last seen. A row opens to all of it; for one of your networks, *Trust this access point*.
- **Clients**: the station's address (randomised or a vendor), the network it talks to, signal, frames/s, volume
  (the frames' lengths - no payload is read), the networks it searches for (probe requests; shown here only).
- **Channels**: air time per channel (the frames' durations at their rates), frames/s, access points, the noise
  floor (a high one: non-Wi-Fi interference), the overlap load, and the quietest channel for a new network (1 / 6 /
  11, 13 where allowed); a chart in the style of the EFR32 spectrum.
- **Security**: deauthentication and disassociation floods (from one transmitter, or spoofed from many), beacon
  floods, **evil twins** (your SSID - the list in Settings, by default the gateway's own Wi-Fi - on an access point
  that is not trusted; *weaker security* or no PMF where yours requires it is critical), a new access point on a
  watched channel, probe floods, WPA handshakes seen (counted only). The BSSIDs of your SSIDs heard in the first 10
  minutes are trusted unless you list them. Warnings and critical alerts go to ZIGMon as security events (a switch).
- **Export**: a pcap for Wireshark (radiotap): management and control frames, and data frames cut to their 802.11
  header - never a payload, never key material. A ring in PSRAM (256 KB on the SLZB, 1 MB with 8 MB PSRAM; none
  without PSRAM); the admin password again, a one-time link.
- **Settings**: channels, thresholds, the switches, and **presence by Wi-Fi**: fixed devices (a TV, a printer, a
  console) by MAC address as ZIGMon presence entities. Modern phones and laptops randomise their address per
  network, so they cannot be followed this way. **Add from heard devices** lists the stations the sniffer has heard
  (address, vendor, the network it is on, the networks it searches for when *Show probe requests* is on, signal,
  channel, frames, last seen), with a filter and a sort (stable addresses first, last seen, signal). A randomised
  address (locally administered: the second hex digit 2, 6, A or E) is marked *random - changes, can't be tracked*
  and is added only after *Add anyway*; a device already in the list is marked (or hidden). Picking one fills a row
  (the name from its vendor or network, editable; 10 minutes); *Save settings* keeps it. The list is the gateway's
  own (the admin's web session) - nothing new goes to ZIGMon. It holds the last 128 stations on the SLZB-06Mg26U
  (384 with more PSRAM, 48 without): none is aged out by time, but when it is full the one heard longest ago makes
  room, so where many phones pass by a quiet device can drop out - *Refresh* after it has sent something. A device
  that only sends data frames is heard with *Data frame headers* on. ZIGMon's list of devices it already has
  (11.11) is matched against Bluetooth addresses only, so the picker does not use it.

ZIGMon gets diagnostic sensors (access points and stations seen, busiest and quietest channel, your channel's
utilisation, alerts) - **counts only**: station addresses and the networks they search for only with *Send station
MACs to ZIGMon* (off by default).

**Your network from ZIGMon (UniFi)** (firmware 1.3.2, PROTOCOL.md 18.5). On a network with several access points
every radio and SSID has its own BSSID, so the security monitor used to call your own access points evil twins. When
ZIGMon reads a UniFi controller, switch on **"Tell the gateways' Wi-Fi sniffers my UniFi network"** in ZIGMon (Settings
→ Devices → ESP32 gateways; an administrator's, off by default): ZIGMon sends the gateway your WLANs (SSID, security,
PMF, bands) and your access points (name, MAC, the per-radio BSSIDs when the controller lists them). The gateway keeps
it in PSRAM only (32 SSIDs, 64 access points, 256 BSSIDs at most; a restart forgets it until ZIGMon sends it again) and
then treats an access point as **yours** when its BSSID is listed or in the "AP MAC family" of one of your access
points (the same middle four octets, the first octet with the locally administered bit, the last octet's low nibble)
AND its security is not below your WLAN's. Your SSID on any other BSSID is still an evil twin; your SSID with weaker
security than configured still alerts "twin with weaker security". With *Your networks* empty, the SSIDs from ZIGMon
are watched together with the gateway's own Wi-Fi; a list typed there wins. Trusted access points keep working. The
Security tab and Settings say "Your network from ZIGMon (UniFi): N SSIDs, M access points, updated ...", the access
points list marks yours "yours · UniFi <AP name>", and an evil-twin alert raised earlier for one of them is cleared
with a note (and never sent to ZIGMon).

**Attacks on your network and possible jamming** (PROTOCOL.md 18.6; both off by default, in the module's Settings).
*Attacks on your network* needs your network from ZIGMon (above): a deauthentication or disassociation storm against
one of **your** access points (10 frames in 10 s by default, lower than the generic flood) is a critical alert saying
whether it was broadcast to every station or targeted at one; frames that claim to come from your access point but
cannot be its own - heard 4+ channels away from where it beacons, or with sequence numbers far from its own - are
"spoofed deauthentication". *Possible jamming on 2.4 GHz* learns, per channel, how many beacons arrive per second of
listening and the noise floor the radio reports (on a gateway with an EFR32 whose spectrum runs, also the band's
quiet floor); when beacons vanish or the floor rises across most of the band for 30 s (configurable) it raises a
critical alert, and a warning when it is over (60 s clean). A microwave oven (a few channels, in bursts) or one access
point restarting (its own channel) is not the whole band and is not said. The Security tab's **Attacks and jamming**
card shows both switches, the detector's state (learning, normal, suspicious, jamming) and a strip of the channels.
The alerts go to ZIGMon like the others. Nothing is added to the promiscuous callback; about 2.3 KB more of tables.

**Legal and privacy.** Monitor only your own home and the networks you run. The sniffer never reads or keeps a
payload: it parses headers and the management frames every access point broadcasts, counts WPA handshakes without
storing them, and forgets what it heard on *Clear* or a restart. Probe requests reveal the networks a phone knows:
they stay on the gateway's page unless you switch that on.

**Memory on the SLZB-06Mg26U** (2 MB PSRAM): tables 64 access points × 104 B + 128 stations × 176 B ≈ 29 KB, the
frame queue 32 KB and the pcap ring 256 KB, all in PSRAM, only while the sniffer is on (freed when it goes off);
internal RAM: the database's channel and alert state (~6 KB; ~9 KB with the attack and jamming detectors' state, PROTOCOL.md 18.6) and a 5 KB parse task. *Off* gives back the Wi-Fi
driver's internal RAM (typically 40-60 KB).

**What needs the real board**: promiscuous mode and hopping while the W5500 carries the network (the frame rates,
drops under load, the noise floor values of the ESP32-S3), the BLE coexistence while sniffing, the RAM *Off* frees,
the air-time estimate against a known busy channel, and the alerts against a test deauthentication from your own
equipment.

## 19. The Bluetooth remote (module `blehid`, ZIGMon 5.63)

The gateway can be a **Bluetooth LE keyboard and remote**: a TV, a streamer or a computer pairs with it as with any
Bluetooth keyboard, and from then on ZIGMon - the dashboard, rules, scenes, scripts, the Stream Deck - presses its
keys: the arrows, OK, Back, Home, Menu, the volume and mute, play / pause, next / previous, the channels, the power
key (where the host maps it), the digits, and types text into a search field. Off by default (PROTOCOL.md 19).

**Pairing.** Switch the module on (Modules → *Bluetooth remote*), press **Pair a new device** (the gateway is visible
for 120 s as "ZIGMon Remote" - a setting), and pick it on the host:

- **Samsung** (Tizen): Settings → Connection → External Device Manager → Input Device Manager → Bluetooth Device List;
- **Android TV / Google TV**: Settings → Remotes & Accessories → Pair accessory;
- **Fire TV**: Settings → Controllers & Bluetooth Devices → Other Bluetooth Devices;
- **Apple TV**: Settings → Remotes and Devices → Bluetooth (it is taken as a keyboard: text, the arrows, Menu);
- **Windows / macOS / Linux**: Bluetooth → Add device.

"Just Works" pairing (the gateway has no screen): nothing to confirm on the gateway. Up to **3 hosts** stay paired;
**one is connected at a time**. A paired host reconnects by itself when it comes on: the gateway advertises for it
(connectable, but not visible to anybody new). **Connect** on another host's card switches the link to it (for 30 s
only that one is let in); **Forget** deletes its bond (remove the gateway from the host's list too); rename a host
for ZIGMon's pages.

The page shows the link, the advertising, the connection timing asked for and the BLE scan beside it, the hosts, and
a **pad to try it** (held, the arrows, the volume and the channels repeat) with a text field (typed on a US keyboard
layout: set the host to English (US) for text).

**In ZIGMon** each host is a device, and a target `remote:<gateway>:<host>` in rules, scenes and scripts (keys, the
volume, the channel, the power key, text). A **TV** of ZIGMon can be linked to a host (Settings → Devices → TVs →
*Bluetooth remote*): its keys then go **over the gateway's Bluetooth**, or **over the network with Bluetooth as the
fallback** (a TV in standby or not reachable over the network still gets its keys), or over the network as before.
The Stream Deck's TV Key, TV Remote and TV Power work for both - no new plugin needed.

**Sharing the radio.** The HID link is a long-lived connection beside the Yeelock jobs, the BLE sensors' scan and a
light remote's bursts. While a host is connected the scan listens 30 ms of every 100 beside Wi-Fi (40 before), or 60
of 100 on Ethernet with the whole radio (100 before); the advertising pauses during each BLE job; a Yeelock command
works while the link is up. **Link timing** (*Balanced* 30-50 ms by default, *Fast*, *Saver*) is what the gateway
asks the host for - the host decides.

**Limits.** One link at a time; a host that is switched off cannot be woken over Bluetooth (many TVs do not listen
in standby); Power / Sleep only where the host maps them; text only as a US keyboard types it; switching the module
off needs no restart (the services stay registered until one, unreachable). **Memory**: the GATT server and the HID
services (a few KB of internal RAM), a 3 KB send task, the queues (~2 KB) - only while it is on. **Flash**: NimBLE's
GATT server and the module add about 140 KB to the image (the generic one 2.84 MB, the SLZB-06Mg26U's 3.03 MB, over the
old 3 MB slot: a gateway still on that layout must be moved first, section 8c); `GW_WITH_BLEHID 0` in `gw_config.h` (or `-DGW_WITH_BLEHID=0`) leaves it out.

**What needs real hardware**: pairing and reconnecting with each host - **a Samsung TV especially** (which of Back /
Escape, Home and Menu it takes, whether the power key or Sleep does anything, whether it reconnects after standby),
an Android TV, a Fire TV, an Apple TV, Windows and macOS; the key timing (the 40 ms press) and typing speed; the
connection parameters each host grants; the BLE scan and a Yeelock command while a host is connected; a light
remote's burst while advertising.

## 20. The ESP32-C5 and the Waveshare ESP32-C5-WIFI6-KIT (1.7.0, ZIGMon 5.80)

The gateway runs on the **ESP32-C5** too: one RISC-V core at 240 MHz, Wi-Fi 6 on **2.4 and 5 GHz**, BLE 5,
16 MB flash and 4-8 MB quad PSRAM on the ESP32-C5-WROOM-1 (N16R8, N16R4). Everything works as on the S3: the
modules, BLE, the Wi-Fi sniffer, Ethernet over a W5500 on SPI2 (the C5's one free SPI, as on the C3: a W5500 and an SPI radio
module - `rf433`'s CC1101, `lightremote`'s nRF24 - are not used together on a C5), updates over the air from ZIGMon and from GitHub (signed, the chip and the board
checked), backups, the web page, the CLI.

Two builds are released: **`esp32c5`** (generic: the ESP32-C5-DevKitC-1 and the like) and
**`esp32c5-ws-c5-wifi6-kit`**, the board profile of the **Waveshare ESP32-C5-WIFI6-KIT**. A gateway only takes
its own chip and board's image (an ESP32-C5 image header has chip id 23).

**Arduino IDE** (`Waveshare-ESP32-C5-WIFI6-KIT/ARDUINO-IDE.txt` in the source package): Board **ESP32C5 Dev
Module**, Flash Mode QIO, Flash Size 16MB, Partition Scheme **Custom**, PSRAM **Enabled**, USB CDC On Boot
**Disabled** (the CLI on the UART USB-C), CPU 240 MHz. The kit's folder already has `#define GW_BOARD
GW_BOARD_WS_C5KIT` in `gw_config.h`.

**The kit, from its schematic (ESP32-C5-WIFI6-KIT-NXRX):**

| Part | GPIO | In the firmware |
|---|---|---|
| WS2812B RGB LED (LED2, RGB_CTRL) | 27 | the status LED (module `led`); silent mode darkens it |
| BOOT button (Key2) | 28 | the gateway button (module `button`) |
| RESET (Key1) | CHIP_PU | - |
| UART USB-C (CH343P, auto download) | 11 TX / 12 RX | the CLI (USB CDC On Boot disabled); reserved |
| USB USB-C (native USB) | 13 D- / 14 D+ | reserved |
| Battery (ETA6098 charger, PH1.25) | 6 (BAT over 200k / 100k) | **health.battery**: voltage and charge (%), module `health`; reserved |
| Red power LED (LED1) | - (3.3 V) | always lit: wired to the supply |
| Red charge LED (LED3) | - (the charger's STAT) | lit while charging: wired to the charger |

The two red LEDs have no GPIO, so silent mode cannot darken them; the LEDs page says so. Free for wires:
GPIO 0, 1, 4, 5, 7-10, 23, 24 (ADC1: 1, 4, 5). Refused for every module: the strapping pins 2, 3, 25-28,
flash and PSRAM 15-22, USB 13/14, UART0 11/12 (and on the kit GPIO 6, the battery).

**First flash over USB:** with esptool, `ZigmonGateway-<ver>-esp32c5-ws-c5-wifi6-kit-factory.bin` at **0x0**
on the UART USB-C (`esptool.py --chip esp32c5 -p PORT write_flash 0x0 ...-factory.bin`); the CH343P's auto
download puts it in the bootloader. Afterwards updates go over the air.

**5 GHz:** the gateway connects to a 2.4 or a 5 GHz network. The Wi-Fi sniffer hops the 2.4 GHz channels (as
on the S3); while connected on 5 GHz in Client mode it hears that channel's frames and lists the 5 GHz access
points it hears. Wi-Fi 6 (HE) frames are counted with an estimate of their air time (HE-MCS 7, the driver does
not report their MCS).

## 21. Flash a new ESP from ZIGMon over USB (1.7.2, ZIGMon 5.81)

ZIGMon's Settings → Devices → **Flash a new ESP** writes the gateway firmware into a new ESP32-S3 or ESP32-C5 from Chrome or
Edge (Web Serial) with Espressif's esptool-js 0.7.1 (`web/esptool.js`, npm `esptool-js@0.7.1` bundle.js unchanged, Apache
2.0). It reads the chip, offers that chip's boards, backs the whole flash up into a file if asked, writes the build's
factory image (every build has one from 1.7.2: `ZigmonGateway-<ver>-<chip>[-<board>]-factory.bin`, at 0x0) - fetched by
ZIGMon from the release repository (`fw_factory` on `/api/esp`, checked against the signed firmware.json) - erasing first
by default, verifies it (MD5) and restarts the ESP. Then, on the gateway's console over the same port: `status`,
`wifi scan`, `wifi set`, `password` and `pair` - the Wi-Fi and admin passwords never leave the browser, and ZIGMon pairs
only when the certificate fingerprint it sees equals the one `pair` printed over USB. The console is on the UART port:
with *USB CDC On Boot* disabled (the generic builds) a board's native USB port flashes but shows no console.

## 22. Set up over USB, and Identify as a toggle (1.7.3, ZIGMon 5.82)

The console has `status json` - one line, `STATUS-JSON {...}`: the firmware, chip, board, id, name, hostname, address,
whether a password is set and ZIGMon paired, the certificate's fingerprint, the Wi-Fi and Ethernet settings and state;
never a password or a key - and `name ["<name>"]`, the name shown in ZIGMon. ZIGMon's USB set-up reads `status json`
(an older gateway's `status` as before) and types `hostname`, `name`, `password`, `wifi set`, `wifi static|dhcp` or
`eth static|dhcp`, then `pair`. Its *Update over USB* writes the bootloader and partition table (0x0-0x9000), clears the
otadata (0xE000) and writes the app at 0x10000: NVS and the data partitions are never written, so every setting stays.

Identify takes 1-240 s (`identify [s]`, `identify off`; POST /identify and /api/system/identify 0-240, 0 stops it) and
shows in silent mode too. The led module blinks its LEDs fast on and off while it runs; with the led module off (or
without a LED of its own) the board's LEDs do it themselves: the RGB LED white, the status and link LEDs together.
`identify_left` (seconds) is in hello while it runs, and in the web UI's overview and system answers.

## 23. More internal RAM on the ESP32-C5 (1.7.4, ZIGMon 5.82.1)

The C5 has ~206 KB of internal RAM, and Espressif's Arduino build for it keeps the Wi-Fi and lwIP buffers there (the S3's
build moves them to PSRAM; `mem` shows Wi-Fi ~36 KB and NimBLE ~34 KB). On the C5 only (`GW_C5_PSRAM_STACKS`):
the long-poll waiter `gw_poll` (a task that never ends) has its stack in PSRAM, as the network worker does; the Bluetooth
proxy's `gw_bproxy` too, made with `xTaskCreateWithCaps` - when the proxy stops, the task parks and is deleted with
`vTaskDeleteWithCaps` from `start()` or the module's `loop()`, never by itself; and the HTTPS server's stack is 8 KB
(10 KB on every other chip; a C5 never used 5.7 KB of the 10 with TLS in PSRAM). The C5 is single-core, so no other core
runs while the flash cache is off, and neither task writes to flash. About 12 KB more internal RAM free with the proxy
on. The number of HTTPS sessions (3), the proxy's connections and every function are the same on all chips.
`gw_bproxy` is in `mem`'s stack list. The host syntax check has an ESP32-C5 pass.

## 24. The SMLIGHT SLZB-06U: a TI CC2652P as the Zigbee radio (1.8.0, ZIGMon 5.83)

The SLZB-06U is the SLZB-06Mg26U's board (PCB 1.73: ESP32-S3R2, the W5500, the same LEDs and pins - SMLIGHT's
`hw_defs/06xu/r1_73.yaml` covers both) with a **TI CC2652P** instead of the EFR32MG26, on the same UART (ESP TX GPIO 17,
RX GPIO 18) and lines (FLASH GPIO 16, RESET GPIO 21, both active low). Its build is `GW_BOARD_SLZB06U` (board id
`slzb-06u`, `GW_WITH_TI`); everything that is not the radio is the SLZB-06Mg26U's.

The **tiradio** module (`mod_tiradio.cpp`, `core_ti.cpp`; off by default, the radio held in reset while it is off):

* **What runs is looked at**, not assumed: the chip's ROM bootloader first (FLASH low through a reset; `ti_bsl.cpp`,
  TI's serial bootloader protocol as cc2538-bsl speaks it) - the chip (wafer 0xBB41: CC26x2/CC13x2, 352 KB in 8 KB pages),
  its IEEE address, and the **fingerprint**: the ROM's CRC-32 of the first 64 KB (code, never Z-Stack's NV pages). Then
  the application: a coordinator answers Z-Stack MT `SYS_PING` and `SYS_VERSION` (`ti_proto.cpp`). A router says nothing
  over the UART; it is told by its fingerprint (Koenkk's images are known; what the gateway installs itself is kept).
* **Modes**: *coordinator* - its UART bridged to TCP 6638 (the EFR32's bridge, `MODE_TI_ZNP`: 115200 8N1, no flow
  control, the frames counted as Z-Stack MT: answers, events, requests, bad FCS) for Zigbee2MQTT (`adapter: zstack`) or
  ZHA (ZNP); *router* - Z-Stack's router runs on its own, nothing bridged. A mode whose image does not run: the chip held
  in reset and "needs its image".
* **Installing** (the page's Switch / Install, or `POST /zigmon/v1/ti-radio {mode, source, confirm: "REPLACE"}`): the image
  pinned in the signed `firmware.json` (`radio_ti`, fetched from GitHub, its size and SHA-256 checked as it streams), or
  an upload (a whole-flash `.bin`, or Koenkk's Intel `.hex` - converted on the gateway). **Checked before anything is
  erased** (`ti::imageCheck`): a CC26xx program, and a CCFG that keeps the bootloader and its backdoor on - an image that
  would lock the chip out of its bootloader is refused. Then the bank erased, the image written in rising order (its CCFG
  last: cut short, the flash holds no valid image and the ROM runs its bootloader by itself), the ROM's CRC-32 compared
  with the image's, the radio looked at again; installed means *running as the mode*. The bootloader is in ROM: a failed
  install can always be done again.
* **Images** (`esp32/ti_images.json`, shipped in `esp32/dist`): Koenkk's Z-Stack **coordinator 20250321** and **router
  20250403** for the CC1352P2_CC2652P_launchpad, his `.hex` turned into the whole 352 KB flash (`tools/ti-image.py`);
  the licence note is `esp32/dist/zstack-NOTICE.txt`.
  The **router with 64 children** is ZIGMon's own build of the same router (`cc26xx/`, `.github/workflows/ti-router.yml`:
  TI's SDK 8.30.01.01 and CCS 20.1 on a GitHub runner, Koenkk's patch, and `NWK_MAX_DEVICE_LIST 64` instead of 50 -
  its child table holds 64 + its parent), a variant of the router mode as the EFR32's is.
* **Thread RCP** (mode `thread_rcp`): SMLIGHT's OpenThread RCP for the CC2652P (`ot-rcp-SLZB-06-20250325.hex`, the one
  SMLIGHT lists for the SLZB-06U), bridged to TCP 6639 at 460800 baud for an OpenThread border router on another host;
  found by Spinel's NCP version. Its licence allows no redistribution: it is pinned by its URL on `updates.smlight.tech`,
  size and SHA-256, and the gateway fetches it from SMLIGHT itself. `firmware.json`'s `radio_ti` is a key of its own: gateways before
  1.8.0 skip it.
* ZIGMon: `hello` says `"ti_radio": true`; `GET/POST /zigmon/v1/ti-radio`, `POST .../reset`, `POST .../check`; the entity
  `tiradio.status` (its mode, image, Z-Stack version, whether a client is connected) is drawn on the gateway's card.

The flasher in ZIGMon (Settings → Devices → Flash a new ESP) offers the SLZB-06U as a board, and for every SLZB it can
put **SMLIGHT's own SLZB-OS** back instead (ZIGMon 5.83): the newest release SMLIGHT's update service lists, fetched by
ZIGMon from `updates.smlight.tech` (`slzb-os-u-*` for the ESP32-S3 boards, `slzb-os-*` for the classic ESP32 SLZB-06
family), checked as a whole image for the chip and written at 0x0. It finds SLZB-OS on a board (its app), and backs it up
first by default.

## 25. ZIGMon radio on the SLZB-06U's CC2652P (1.9.0)

The SLZB-06U's radio can run **ZIGMon radio** too - the same protocol (section 14, `efr32/src/zr_app.c` unchanged) on a
hardware layer of its own for the CC2652P (`cc26xx/zigmon-radio/`: TI's RF driver; built by
`.github/workflows/zigmon-radio-ti.yml` with TI's tools, like the 64-children router). With it, everything the
SLZB-06Mg26U's EFR32 gives works on the SLZB-06U as well: the BLE receiver and sender, the 2.4 GHz remotes, the spectrum,
and the radio submodules (Zigbee monitor, Interference guard, Green Power, BLE Long Range, Radio history, Range test) -
what the CC2652P's build can do is in its `INFO` caps, and the pages offer only that.

**One radio page, the EFR32's.** On the SLZB-06U (a build with ZIGMon radio, `GW_RADIO_TI`, the default) the CC2652P has
no page of its own: the **efr32radio** module - named "CC2652P radio" there - is its switch and its page, with the same
cards, the same submodules under it and the same calls as the SLZB-06Mg26U's: *Radio mode* with four tiles (ZIGMon radio,
Zigbee coordinator (Z-Stack ZNP), Zigbee router (Z-Stack), Thread RCP (OpenThread)), the coordinator's / RCP's bridge
(Zigbee2MQTT `adapter: zstack`, ZHA radio type ZNP), *Radio firmware*, *Images from GitHub* (ZIGMon radio's CC2652P image
and every pinned Z-Stack / RCP build: Switch…, Install…, Install again…), *Upload a .hex* (Intel hex or a whole-flash
`.bin`; you choose the mode it is the image of) and the settings. The words follow the chip (CC2652P, the TI ROM
bootloader, `.hex`); (1.10.0) *Images from ZIGMon*, the router's cards and the coordinator's map as on the EFR32 - section
26. Koenkk's plain Z-Stack router has no console: its card says what runs, its image and fingerprint, the IEEE address,
and restarts it. Behind it the CC2652P's own
part (`mod_tiradio.cpp`, no longer registered as a module there) answers the page's mode calls in the EFR32's shape
(`/m/efr32radio/x/mode`, `mode_set` with the EFR32 page's mode ids `zigbee_ncp` / `zigbee_router` / `thread_rcp` /
`zigmon`, `mode_check`, `check`, `reset`, `bridge_reset`, `upload_*`; `ti::efrModeId` / `ti::modeFromEfrId`), keeps its
settings and installs in NVS `m_tiradio` as 1.8.0 did, and its entity is **efr32radio.chip** (ZIGMon reads it, or 1.8.0's
`tiradio.status`). The switch carries over: a gateway whose tiradio module was on comes up with the CC2652P radio on. A
build without ZIGMon radio (`GW_WITH_EFR32=0`) keeps 1.8.0's separate *Zigbee radio (CC2652P)* page.

How the chip is handed over: the mode **ZIGMon radio** installs the image (pinned in
`radio_ti` as mode `zigmon`, kind `zigmon_radio`), finds it by its `PING` at 460800 and then **hands the UART over** to the
ZIGMon radio client - `core_efr32` and the efr32radio module, built with
`GW_RADIO_TI`: no Gecko bootloader, no pin discovery (the CC2652P's UART is on fixed DIOs), no `.gbl` images or EFR32 radio
modes (`GW_WITH_GECKO` is off: the EFR32 jobs of `core_ghupdate` are left out; (1.10.0) `core_radiofw`,
`/zigmon/v1/radio-firmware*`, `/zigmon/v1/radio-mode*` and `/zigmon/v1/radio-router` serve the CC2652P - section 26). The client starts only while the radio is handed over; whatever needs the pins
again - a look, an install, a reset, another mode, the module off - stops the client first, and the CC2652P is left running
when the client stops (the CC2652P's part decides what happens to it).

## 26. The SLZB-06U's CC2652P page is the EFR32's (1.10.0, ZIGMon 5.85)

The CC2652P radio page shows the same cards as the SLZB-06Mg26U's EFR32 page, in every mode, with the same rows, section
heads and buttons; only the chip's words differ (CC2652P, the TI ROM bootloader, `.hex` or `.bin`, Z-Stack).
`test/review585_ti_same_page.py` draws both pages in each mode and compares them card by card.

- **ZIGMon radio built in.** The CC2652P's ZIGMon radio image is built into the gateway firmware as the EFR32's is
  (`ti_zigmon_fw.h`, made by `tools/embed-ti-radio.py` from the pinned `esp32/dist/zigmon-radio-cc2652p-*.bin`: only its
  flash pages that are not blank, about 44 KB): its tile says *built in*, and *Install again* / *Switch...* install it
  without a download (`mode_set` with `source: builtin`, the page's `install`).
- **The router's console.** ZIGMon's Z-Stack router builds (both: 50 and 64 children) answer a console in the EmberZNet
  router's commands and formats (`cc26xx/README.md`). The CC2652P's part finds it by its `version` answer
  (`ti::FOUND_ROUTER_CLI`) and hands the UART to the same client the EFR32 router uses (`core_efr32`, state `router`): the
  *Zigbee router* card (network, node ID, EUI64, PAN, channel, TX power, parent, children, neighbours, stack), *Children
  and neighbors* with the counters, *Around it*, the *Router console* and the raw UART listen, and Refresh, Identify,
  Restart router, Leave network and Join a network - `/m/efr32radio/x/router*` and ZIGMon's `/zigmon/v1/radio-router` as
  on the EFR32. Z-Stack keeps no RSSI of the parent: the page shows its LQI there. (1.10.1) A router whose console does
  not answer (Koenkk's plain router, or ours when its console stays silent) is handed to the same router service all the
  same (`ti::decide`): the same cards, *Console silent*, filled from ZIGMon's network map (`/m/efr32radio/x/around`,
  centred on the CC2652P's IEEE address); Refresh, and the gateway every minute, ask its console again, and the log says
  what was heard instead of an answer (its count and printable start). The console line and the raw UART listen work
  with it silent, as on the EFR32.
  (1.10.5) The console formats its numbers itself (the image's C library prints only %s and %d; `0x%04X` came out as
  `0x4X`) and `efr::parseRouterInfo` refuses a number its field does not end on. `zigmon trace on|off`: a `zt` line per
  change of the association and neighbour tables, once a second, each one logged as `router trace:`; `zigmon dump`: both
  tables, every field; `zigmon mem`: TI-RTOS's default heap and the task's stack, read with each refresh (`router.memory`)
  for the System page's radio card, which also shows ZIGMon radio 1.1.5's memory (INFO's fourth extension) and, for an
  image the gateway knows by its fingerprint, the program's bytes in the flash. An install's progress counts the bytes
  written, then *checking* (the bootloader's CRC-32) and *starting* until the radio is looked at again.
- **Images from ZIGMon.** `core_radiofw` serves the CC2652P too (`GW_RADIO_FW`, target `cc2652p`): ZIGMon's offers of the
  modes' images, an install asked on the page (`fw_mode_request`), the image sent (`/zigmon/v1/radio-firmware/begin
  {mode}`, checked as an upload: `ti::imageCheck`) and installed over the ROM bootloader. ZIGMon keeps the CC2652P's images
  from the signed release's `radio_ti` (5.85) - never SMLIGHT's OpenThread RCP, whose licence allows no redistribution: its
  row says *From updates.smlight.tech* and the gateway fetches it from there by its pinned URL and SHA-256.
- **The same rows.** The mode card's UART row (`image TX DIO13 -> ESP GPIO 18, image RX DIO12 <- ESP GPIO 17`), the
  image's pins and ZIGMon radio's (DIO12 / DIO13, its build's own) and the bootloader; the firmware card's words.
- **The coordinator's map.** *Around it* and *Children and neighbors* also in the coordinator's mode, on both chips: the
  chip belongs to Zigbee2MQTT through the bridge, so the gateway takes what is attached to it from ZIGMon's network map
  (Zigbee2MQTT's), sent with the Zigbee names (PROTOCOL.md 21: each device's `parent`, `lqi` and `rel`): the coordinator's
  children (end devices) and its router neighbours, named. `GET /m/efr32radio/x/around`; on the SLZB-06U the coordinator
  is told by the chip's IEEE address, on the EFR32 by ZIGMon's one coordinator. Thread RCP and ZIGMon radio: no map.

## 27. The Bluetooth sniffer (1.11.0, ZIGMon 5.87)

Module `blesniff` (off by default; PROTOCOL.md 23): a listener of the shared passive BLE scanner (and of the EFR32's
adverts where a ZIGMon radio feeds it). Its tables are in PSRAM - 384 devices with 8 MB, 192 with 2 MB, 48 without
PSRAM - and freed when it is switched off; a 64 KB advert ring for the pcap download (link type 251) with PSRAM only.
It recognises the kind of device (AirTag and its "separated" state, Find My, SmartTag, Tile, Chipolo, iBeacon,
Eddystone, Fast Pair, Swift Pair, MiBeacon, BTHome, Shelly BLU, ...) and the vendor, and raises `tracker_following`,
`ble_spam`, `impersonation` (crit) and `adv_flood` (warn) to ZIGMon as `ble_alert` gateway events. The page: Devices,
Trackers, Activity, Security, Export, Settings. `blescan::MAX_LISTENERS` is 6 (was 4), and each listener asks for an
active scan on its own (`setActiveBy`).

**Yours, and everything a device sends** (PROTOCOL.md 23.7, 23.8). A device ZIGMon has (its list of 11.11: Zigbee,
Shelly, Bluetooth sensors of other gateways, the gateways) or a sensor set up in BLE sensors on this gateway carries a
green **Yours** tag (ZIGMon's name for it below); one the user trusts a violet **Trusted** tag - in Devices, Trackers and
the device sheet, and in the Wi-Fi sniffer's Access points (UniFi, a Shelly's soft AP) and Clients (a Shelly or a
gateway ZIGMon has). Devices filters All / Yours / Others; Settings shows "Your devices from ZIGMon" (by kind, when,
how many heard now) with Refresh now (the event `known_wanted`: ZIGMon 5.87 sends its list again at once). Each device
keeps its last advertisement and the last one with readings or a beacon frame (2 x 62 bytes in its table row); its
sheet (`x/device`) decodes them on the gateway (`ble_decode.h`): every blesense format, Ruuvi RAWv2/RAWv1, Inkbird,
Eddystone UID/URL/TLM/EID, iBeacon, the AD structures as hex. An encrypted frame (BTHome, MiBeacon v4/v5) is read only
with the key set for that very address in BLE sensors; without it the sheet says "encrypted, no key on this gateway".
No key is ever guessed or sent, and nothing new goes to ZIGMon.

## 28. Audio (1.12.0, ZIGMon 5.90)

Module `audio` (off by default; PROTOCOL.md 24): ZIGMon plays its sounds, sirens and music on the gateway, and records
or listens live to what the gateway hears. The same module and API on every board; how it sounds depends on the board.

### Bluetooth Classic (no board since 1.13.0)

1.12 had a board profile for the classic ESP32-WROOM-32 DevKit, whose audio went over Bluetooth Classic (A2DP to a
speaker, or a TV's sound as headphones). **1.13.0 removed it**: without PSRAM one HTTPS session (~36 KB) took most of
the ~50 KB of internal RAM left beside Wi-Fi, so the gateway's page and ZIGMon's calls kept failing, and the gateway
crashed when a table could not be made. Its partition table with the one-slot updater went with it. The Bluetooth
Classic code of the audio module stays in the sources, built out (`GW_WITH_BT_CLASSIC` 0 by default, set by no board),
for a classic ESP32 with PSRAM such as an ESP32-WROVER.

### ESP32-S3 and ESP32-C5: I2S

An amplifier and a microphone on I2S, their pins in the module's settings (nothing runs until they are set; all three
of a device or none; the pin registry refuses a pin another module holds). Role Speaker, Microphone or Both.

| MAX98357A (amplifier) | Gateway | | INMP441 (microphone) | Gateway |
|---|---|---|---|---|
| VIN | 5 V (louder) or 3.3 V | | VDD | 3.3 V |
| GND | GND | | GND | GND |
| BCLK | `i2s_bclk` (S3: e.g. GPIO 4) | | SCK | `mic_sck` (S3: e.g. GPIO 15) |
| LRC | `i2s_lrclk` (S3: e.g. GPIO 5) | | WS | `mic_ws` (S3: e.g. GPIO 16) |
| DIN | `i2s_dout` (S3: e.g. GPIO 6) | | SD | `mic_sd` (S3: e.g. GPIO 17) |
| SD | `amp_sd` (optional: high while it plays) | | L/R | GND (the left channel) |
| + / - | a 4-8 ohm speaker | | | |

The amplifier plays ZIGMon's 22 050 Hz stream as it is (both channels); the microphone is read at 16 kHz and is also a
noise sensor (`audio.level`, dBFS, every 5 s). On the ESP32-C5 (one I2S controller) the microphone pauses while a sound
plays. Keep the I2S wires short.

### The page and ZIGMon

The Audio page: the state and the role, the volume (and Stop all, Test sound - three generated beeps, no file), what
plays now with its progress, the queue and what was paused for an alert, the input's level meter (Test the input, 15 s,
nothing sent anywhere), and the wiring of the amplifier and the microphone.
ZIGMon's calls are `/zigmon/v1/m/audio/...` (signed); sounds are PCM s16le mono 22 050 Hz from ZIGMon, captures PCM
s16le mono 16 kHz in 8 KB signed POSTs to ZIGMon. Priorities: 3 a siren interrupts everything, 2 (a doorbell) pauses
music and it resumes where it was, equal priorities queue (8 at most). Tests: `esp32/tests/test_audio.cpp`.

## 29. M5Stack Core2 (1.14.0, ZIGMon 5.92)

Board `m5stack-core2` (`-DGW_BOARD=GW_BOARD_M5CORE2`; the source package's folder `M5Stack-Core2/`): a classic
ESP32-D0WDQ6-V3 with 8 MB PSRAM and 16 MB flash, so the same two 6 MB slots and updates as every other board (from
ZIGMon, from GitHub, over USB). v1.0 (an AXP192 power chip) and v1.1 (an AXP2101) alike: the chip is read at boot.

| Part | Pins / bus | Source |
|---|---|---|
| ILI9342C display (320 x 240) | SPI: SCLK 18, MOSI 23, MISO 38, CS 5, DC 15; reset and backlight through the power chip | M5GFX board_detect (esp32_d0wdq6), M5Stack schematic |
| FT6336U touch | internal I2C (SDA 21, SCL 22) at 0x38, INT 39; y 240-279 = the three buttons under the display | M5GFX, M5Unified (touch buttons) |
| AXP192 / AXP2101 | internal I2C at 0x34; chip id register 0x03 (0x03 / 0x4A) | M5Unified utility/power |
| NS4168 speaker | I2S: BCLK 12, LRCK 0, DATA 2; amplifier on AXP192 GPIO2 / AXP2101 ALDO3 | M5Unified (`_speaker_enabled_cb_core2`) |
| SPM1423 microphone | PDM: CLK 0 (the speaker's LRCK), DATA 34; I2S port 0 only (PDM reception) | M5Unified (`mic_cfg` for the Core2: magnification 16) |
| Vibration motor | AXP192 LDO3 / AXP2101 DLDO1 | M5Unified Power_Class |
| Green LED | AXP192 GPIO1 PWM (0x92, 0x9A) / AXP2101 CHGLED (0x69) | M5Unified Power_Class |
| Battery | AXP192 0x78 (12 bit, 1.1 mV) / AXP2101 0x34 (14 bit, 1 mV); charging: AXP192 0x00 bit 2, AXP2101 0x01 bits 6:5 | M5Unified |
| SD card | CS 4 (reserved, not used) | M5Stack schematic |

What it runs: Wi-Fi, the web page, pairing with ZIGMon, every module that needs no BLE (Bluetooth Classic takes the radio:
no Yeelock, Tuya, BLE sensors, presence, BLE proxy, Bluetooth sniffer or remote), no IR, 433 MHz or WS2812 (their interrupt
code would not fit the classic ESP32's IRAM). New: the **screen** module (on by default: pages Home - clock, name,
address, Wi-Fi, ZIGMon, warnings -, the deck's pages, Audio, Gateway; previous / home / next under the display or a swipe;
the backlight dims after a set time, wakes on a touch, can be off in silent mode; Identify flashes it, buzzes and lights the
green LED), the **deck** module (PROTOCOL.md 25) and, in the audio module (1.1.0), **Sounds to**: the built-in speaker or a
Bluetooth speaker, and **Record from**: the built-in microphone (in any role but off) or the Bluetooth link (headphones
role). The microphone's clock is the speaker's LRCK pin, so while it records the built-in speaker gives up the I2S port
(a sound playing there stops, new ones are refused with the reason) and plays again when the recording ends; its samples
lose their DC and get M5Unified's gain of 16 (core2_logic.h `MicFilter`). The screen's Audio page has a **Hold for the
siren** button: held 0.7 s (as a deck hold tile) the audio module's generated siren sounds (a 650-1500 Hz wail,
priority 3, at the highest volume allowed, 10 min at most), let go it stops; quiet in silent mode, as the touch buzz.
The siren is also the module's call `POST m/audio/x/siren` `{"on": true|false}`.

**The display's settings as the Pi's** (screen module 1.4.0, the same page and the same rules as the Pirate Audio HAT,
backlight_logic.h shared by both): Brightness (a picture, **In use** 1-100 %, **Dimmed** 0-50 % - 0 = dark, the first
touch only wakes it -, **At night** 0-50 %), each slider tried on the display while dragging (`POST m/screen/x/preview`
`{"brightness"|"level": n}` / `{"rotation": 0|180}`, held 10 s) and saved on release; **Dimming and night**: Dim after
(`dark_after_s`; the 1.3 key `dim_after_s` is still taken, its stored value kept), the night's two handles over 24 h
(`night_from` / `night_to`, default 22 -> 7, at the night level after 15 s untouched), **Off in silent mode** (a touch
shows it for 15 s), **Power button sleeps the display**, Buzz on a touch; **Screens**: the thumbnails, the ZIGMon
screens switch, **Next screen by itself** (`rotate_s` 0 or 5-60 s); **Orientation**: 0 or 180 degrees (M5GFX's rotation
+2; the touch and the three buttons follow, the one on the viewer's left stays "previous"). "Deck pages as" is not
offered: the Core2's deck pages are ZIGMon's touch grid with tile pictures ZIGMon draws at its exact size - a list or one
big value would need the Pi's cursor buttons. As on the Pi, while dimmed but lit a touch acts at once; only a dark
display swallows the first touch. Backlight: M5GFX's 0-255 (the power chip's backlight supply), the per cent straight on.

**Checked against M5Stack's documents** (screen 1.4.0, i2c 1.0.3): the I2C module's default pins on the Core2 are Port A
(SDA 32, SCL 33 - its own bus; before, 8 / 9, which the classic ESP32 has in its SPI flash range 6-11, and the module now
refuses 6-11 there); the touch is read every 25 ms apart from the 100 ms draw tick (M5GFX reads the FT6336 only while
its INT line 39 says a finger is down) and a press is drawn at once; a dark display also puts the ILI9342 into Display
OFF + Sleep In (M5GFX sleep(), at least 120 ms between Sleep In and Out), the touch panel staying awake; the vibration
motor runs at 2.5-3.3 V (strength 1-100 %, the setting `vib_strength`, default 60; "Touch vibration" on/off) - a tap
40 ms, a hold that fires two pulses, a wrong PIN three long ones (before: 18 ms at 2.4 V on the AXP2101, under the
motor's 2.5 V); the battery: charging from the AXP192's charge status 0x01 bit 6 (not 0x00 bit 2, the current's
direction), "connected" from 0x01 bit 5 (AXP192) / 0x00 bit 3 (AXP2101), the level from the AXP2101's fuel gauge (0xA4)
or on the AXP192 a Li-ion curve, its ADC read in one burst (0x56-0x7F) every 2-5 s, the coulomb counter on (0xB8) and
shown on the web page; at start the charger is set to 4.2 V at 190 mA (AXP192 0x33 = 0xC1, half the 390 mAh cell's C) /
200 mA (AXP2101 0x62, 0x64), the RTC's backup cell charged (AXP192 0x35 = 0xA2), the power-off press 6 s (AXP192 0x36 =
0x5D, AXP2101 0x27). The 5 V bus for Port A (EXTEN) is left as the chip starts (M5GFX does not switch it; M5Unified
does only on request). **RTC**: the BM8563 (0x51) sets the clock at start when nothing has (its VL flag clear), and is
written in UTC after each NTP answer - the clock and the log's times are right offline.

**Power button** (screen 1.4.0, setting `power_key`, on by default): a short press puts the display to sleep (dark, the
same as the sleep timeout: a PIN lock engages), another press - or a touch - wakes it. Read from the power chip's IRQ
status every 100 ms (AXP192 0x46 bit 1, enabled in 0x42; AXP2101 0x49 bit 3, enabled in 0x41; cleared by writing 1);
the chip's IRQ line is not wired to a GPIO on the Core2, so it is polled. The chip's own long press (6 s: power off) is
untouched.

**Battery page** (screen 1.4.0, the page `battery` in the list, also the web page's **Battery** card on the Screen page,
`GET /api/m/screen/x/power`): a large gauge with the level and its state (Charging / Full, on USB / On battery), what the
power chip reads - the battery's voltage, its charge or draw current and power (AXP192 only: the AXP2101 measures no
current), USB's voltage and current (AXP192; the AXP2101 only the voltage), the system rail (AXP2101), the chip's
temperature - and an estimate of the time to full / left (from the current, or on the AXP2101 from the level's trend;
390 mAh; marked as an estimate), with a chart of the last 10 minutes (a point every 10 s: the voltage and the current).
What a chip cannot read is left out, never shown as 0. The level comes from the AXP2101's fuel gauge where it has one,
else from the voltage. Entities: `screen.battery` (%, attrs voltage, current_ma, power_mw, usb_v) and `screen.charging`.
The battery's thermistor is not read (the Core2 has none on the chip's TS pin, as far as M5Stack documents it).

**Screen lock with a PIN** (screen module 1.4.0, PROTOCOL.md 26.5; off by default). On the display: the Gateway page's
**Screen lock** button (or a 1.5 s press on the Home page's clock) opens the lock's page: the switch **Lock with a PIN**,
**Set a PIN** / **Change PIN**, **Remove PIN**, **Lock now**, **Back**. A PIN is 4-8 digits, typed twice on a keypad of
round keys; switching off, changing, removing (and on again with a PIN kept) ask the current one first. Once the display
dims or goes dark (Dim after, or off in silent mode) it locks: only the clock with "Tap to unlock"; a touch while dark only
wakes it, the next tap opens the keypad, and nothing else runs - no tile, widget, X / Y, swipe, page change, or the three
buttons under the display. The right PIN unlocks until the display sleeps again. Five wrong tries, then the keypad waits
30 s, doubling each further wrong try up to 10 minutes (the count is kept across a restart). Only an HMAC-SHA256 of the PIN
under a random per-device salt is stored (NVS `m_screen`: `pin_s`, `pin_h` - sealed in a backup as secrets; `pin_f` the
wrong tries; `pin_on` the switch), compared in constant time; the PIN is never logged nor sent to ZIGMon. On the gateway's
web page (Screen module) the **Screen lock** card shows on / locked / off, whether a PIN is set and the wrong tries; it
switches the lock off or on (the setting `pin_lock`; on only with a PIN set) and removes a forgotten PIN
(`POST /api/m/screen/x/pin_remove`, logged "screen PIN lock removed by web UI"), never seeing the PIN. With Dim after at 0
and silent mode off the display never sleeps: then it locks only at a restart or by Lock now.

**IRAM.** The core's precompiled ESP-IDF links most of libc into IRAM on a classic ESP32 (the PSRAM cache workaround's
`CONFIG_SPIRAM_CACHE_LIB*_IN_IRAM`); with Wi-Fi, Bluetooth Classic and the display that overflows the 128 KB.
`tools/esp32_iram_ld.py` writes a copy of the core's `sections.ld` with libc's optional groups in flash (as ESP-IDF does
with those options off; memcpy, memset, memcmp, strcat, strcmp, strlen and itoa stay in IRAM) and `tools/build-firmware.sh`
puts it first on the linker's path; the build fails with less than 2 KB of IRAM to spare. 1.14.0: about 3.6 KB to spare.

Not verified: everything above is untested on a real Core2 (the pins and registers are M5Stack's own libraries'); the
microphone's PDM slot (left) and gain are the likeliest to need a change on the board.


## 30. Raspberry Pi Zero 2 W: the gateway built for Linux (work in progress)

The same sketch, compiled unchanged for Linux with a thin platform layer for the Arduino and ESP-IDF calls
(`esp32/linux/`, its README has the layout): board id `rpi-zero2w`, `GW_BOARD_RPIZERO2W` (7), `GW_IS_LINUX`.
`esp32/linux/build.sh` builds it for this machine or, with `CROSS=aarch64-linux-gnu-`, for the Pi (64-bit Raspberry Pi
OS Bookworm: glibc 2.36 at most, the C++ runtime linked in). It runs as a systemd service (`esp32/linux/zigmon-gw.service`):
unprivileged, ports 443/80 by CAP_NET_BIND_SERVICE, settings in `/var/lib/zigmon-gw/nvs.bin`, the CLI on the USB
gadget's serial port, the green ACT LED as the status LED (identify, silent mode). Wi-Fi is Raspberry Pi OS's
(NetworkManager). Audio: a Bluetooth speaker or headset through bluez-alsa, or the HAT's DAC. The **Pirate Audio
HAT** has its own module (pirateaudio): its display (Home, Now playing, the deck, Gateway) and its four buttons.
Root actions (config.txt for the HAT, the time zone) go only through an allow-listed helper (`pi/zigmon-gw-helper.py`).
Reboot restarts the whole Pi; Restart the gateway service and Shut down are on the System page. Installer, first-start
file `zigmon-gw.txt` and SD image: `esp32/linux/pi/`. Not yet: the BLE modules and the locks, the 40-pin header's
GPIO/I2C/1-Wire, updates (a signed package). The Wi-Fi sniffer cannot run on the Pi's stock Wi-Fi driver.
Tests: `test/review593_pizero*.py` (the real program paired with ZIGMon's real code), `tests/test_pirate.cpp`.

## 31. Raspberry Pi Pico 2 W: the gateway on the RP2350 (arduino-pico)

The same sketch, `-DGW_BOARD=GW_BOARD_PICO2W` (board id `rpi-pico2w`, chip `rp2350`), built on Earle Philhower's
arduino-pico core (`rp2040:rp2040` 6.5.0, FQBN `rp2040:rp2040:rpipico2w:os=freertos,ipbtstack=ipv4btcble,flash=4194304_2097152`).
`esp32/pico/ZigmonPico` is an Arduino library with the ESP-IDF calls the gateway makes - BSD sockets over lwIP's raw API
(`zgw_sockets`), the HTTP(S) server and TLS client on Mbed TLS 3.6.7 (`esp32/pico/build.sh` fetches it and `stage.py` puts it
into the library), NVS/Preferences in LittleFS, the OTA slots, mDNS on lwIP's responder, Wi-Fi and Wire facades, NimBLE's
client and scan on BTstack with the Pi's own ATT client, I2S on the PIO. `esp32/pico/build.sh` makes:

- `ZigmonGateway-<ver>-rp2350-pico2w.uf2` - the first install: hold BOOTSEL, plug the Pico in, the RP2350 drive appears, the UF2
  is copied onto it. ZIGMon (Settings → Devices → Flash a new ESP → *A Raspberry Pi Pico 2 W…*, Chrome/Edge) and the desktop
  app write it only onto a drive whose `INFO_UF2.TXT` names the RP2350 and which holds nothing but the bootloader's files,
  checked again right before the write. Then the same Wi-Fi/name/password/pairing setup over its USB serial console (VID 2E8A).
- `ZigmonGateway-<ver>-rp2350-pico2w.bin` - the update over the air (ZIGMon, Update all, GitHub, upload from file): the
  program as gzip whose header comment (FLG.FCOMMENT) is the `ZGWFW1` marker. The gateway stores it in LittleFS
  (`/fw/appN.gz`) and arduino-pico's OTA bootloader writes it over the program at the next start (SHA-256 checked before).
  Update over USB: a 1200-baud touch restarts it into BOOTSEL, then the UF2.

Flash layout: 2 MB program (1.98 MB used by 1.15.5) + 2 MB LittleFS (settings, the update image ~1.42 MB). **Rollback:** the
previous image is kept as `/fw/appN.gz` only while LittleFS holds both (it does not with 4 MB: 2 × 1.42 MB), so an update
that does not come up is not rolled back by itself - core_ota's NVS trial reports it; recovery is the UF2 over BOOTSEL,
which a Pico can always do (its ROM bootloader cannot be overwritten).

Memory (1.15.5 build, with Bluetooth audio, the Light remotes and the Bluetooth remote): flash 1 978 504 of 2 088 960 bytes
(94%; Mbed TLS trimmed to TLS 1.2 and the ciphers in use: no PSA, TLS 1.3, DTLS, DES, ARIA, Camellia, ChaCha);
static RAM 140 564 bytes (.bss 130 KB incl. lwIP, CYW43 and BTstack pools); heap at start 383 720 bytes of the 520 KB.
Estimated, not measured on a board: three HTTPS sessions ~140 KB (a TLS session ~30 KB with 16 KB in / 4 KB out records,
each connection's task 16 KB of stack), BLE scanning and one GATT link a few KB of BTstack's pools, A2DP streaming ~20 KB
(A2DPSource's 8 KB PCM ring, the SBC encoder, the pump and callback tasks' stacks) - about 165 KB together, leaving
some 220 KB. The audio module refuses to start below 90 KB free (fitsToStart: "not enough internal RAM for Bluetooth
Classic ..."), and core_memwatch keeps its reserve for every module start. `mem` on the console and the System page's
bars give the real figures on hardware.

| Works on the Pico 2 W | Not available (listed on the System page, "Not on this board", with why) |
| --- | --- |
| Web UI, users/password, HTTPS, pairing, events, console (USB CDC), mDNS, NTP, network tests, backups, OTA from ZIGMon/GitHub/file | Wi-Fi sniffer: the CYW43439's firmware has no monitor mode |
| BLE sensors, presence, Bluetooth sniffer (BTstack scan), Yeelock and Tuya locks, Bluetooth proxy (GATT client over ATT) | IR, 433 MHz: their libraries drive ESP peripherals (RMT), not ported |
| Light remotes: its BLE lamps (BTstack's LE advertising; no nRF24 on this build) | |
| Bluetooth remote (HID over GATT): BTstack's GATT server built at start (GAP, Device Information, Battery, HID with the module's report map, Report References, boot keyboard), connectable advertising, pairing "just works" with secure connections and bonds in BTstack's LE device database (a phone's IRK for presence), the same page and ZIGMon behaviour. Its GATT database is exactly 409 of BTstack's fixed 512 bytes (`zgw_hid_db.h`: one layout for counting and building; `tests/test_pico_hiddb.cpp` builds it with BTstack's own att_db_util.c); one that would not fit is refused before it is built and the module shows Failed with why | |
| Audio: a Bluetooth speaker exactly as on the M5Stack Core2 - scan with names, pair, forget, connect now, reconnect by itself, ZIGMon's sounds, the volume live (the module's gain; the speaker's AVRCP absolute volume is not used). ESP-IDF's Bluedroid calls on BTstack (`pico_bluedroid.cpp`, arduino-pico's A2DPSource) | Audio: no A2DP sink (no "headphones" role for a TV) and no I2S amplifier/microphone in this build (the Bluetooth build of the module has no I2S pins, as on the ESP32 with Bluetooth Classic) |
| GPIO, I2C (Wire/Wire1 by pins), 1-Wire, local rules, health, LED (the green LED on the CYW43439: status, identify, silent mode) | Display/deck, second radio (EFR32, CC2652), Ethernet: no such hardware |

Updates are checked whole before the OTA bootloader is told to copy them (`pico_ota.cpp` verifyImage, again right before
the copy): the gzip header's marker for rp2350 / rpi-pico2w, the program inflated end to end with gzip's CRC-32 and size,
at most the 2 MB slot, an RP2350 vector table at its start, the same marker inside; the SHA-256 ZIGMon (or the signed
firmware.json) announced is checked as the bytes come, as on every board. A refused image is deleted and nothing is
written. The Firmware page and ZIGMon's update dialog say how to recover a Pico whose new firmware does not start: BOOTSEL.

**A start that hangs or crashes is never a brick** (core_bootcrumb, boot_logic). arduino-pico runs `setup()` and `loop()`
in its "CORE0" task with a 4 KB stack - too little for this firmware (the file system, the settings, printf, Mbed TLS's
key pair) - so they run in a task of their own with 16 KB (`GW_PICO_MAIN_STACK`, `gwPicoMoveToMainTask`). The core's
crash handlers stop a core for good, USB with it (the port stays listed in Windows, a terminal hangs opening it, "Error
31" when the cable is pulled); the gateway's own replace them: a hard fault (its pc and lr) or a task's stack overflow
(its name) is kept in RAM and the chip resets at once; a failed FreeRTOS allocation returns its error instead of
stopping. The hardware watchdog (8 s) is armed first thing in `setup()` and fed by a small task while the main task moves
(one step of the start may take 90 s, of the loop 60 s). Each step of `setup()` and `loop()` leaves its number in the
watchdog's scratch registers, and the start's steps are printed on the USB console (`[boot 1234 ms] net::begin (Wi-Fi)`).
The next start says where the last one stopped (the console, the log, `status`, `boot`, the System page's *Last start*);
after **two starts in a row stopped at the same step** the following ones skip it and what needs it - **rescue mode**:
the USB console stays alive (`status`, `log`, `wifi`, `password`, `pair`, `boot`), the web UI is off when its parts are
skipped. `boot` shows the crumbs, `boot normal` (or a power cycle: the scratch registers do not survive it) starts
normally again; `boot hang` and `boot fault` test the watchdog and the fault handler. Safe mode (three early crashes in a
row: no module) works too, the watchdog's reset reading as a crash.

What a first hardware test should check, in this order: the UF2 boots and the console answers (`status`); Wi-Fi joins
(`wifi set`), the HTTPS page loads (certificate generation takes a while on the first start); pairing with ZIGMon; `mem`
after one and three browser sessions; an update over the air (the image lands in LittleFS, the OTA bootloader rewrites the
program, the version changes, settings kept); BLE scan (blesense with a sensor), then a lock connection; the LED; I2S.
