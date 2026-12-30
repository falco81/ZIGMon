// ZIGMon ESP32 Gateway - compile-time configuration.
//
// Everything here is a constant of the firmware or of the contract (esp32/PROTOCOL.md).
// User settings live in NVS (see core_config.h), not here: nothing in this file is secret.
#pragma once

#include <stdint.h>
#include <stddef.h>
#if defined(__has_include)
#  if __has_include(<sdkconfig.h>)
#    include <sdkconfig.h>        // CONFIG_IDF_TARGET_*: the ESP32-C5's own memory settings below
#  endif
#endif
#if defined(ESP_PLATFORM)
#  include "esp_idf_version.h"   // ESP_IDF_VERSION_MAJOR/MINOR
#endif

#ifndef GW_FW_VERSION
#define GW_FW_VERSION "1.16.4"
#endif
#define GW_PROTOCOL_VERSION  1

// ---- The board (core_board.h) -----------------------------------------------------------
// Nothing to set for an ESP32 / ESP32-S3 / ESP32-C3 / ESP32-C5 board. For the SMLIGHT SLZB-06Mg26U (Ethernet,
// PoE, its Zigbee radio kept in reset), the SLZB-06U (the same board with a TI CC2652P: Z-Stack coordinator or router) or the Waveshare ESP32-C5-WIFI6-KIT (its battery, its LEDs) uncomment
// its line, or build with -DGW_BOARD=... as tools/build-firmware.sh does (esp32/README.md section 16). The
// source package (Download source for Arduino IDE) has a folder per board with its line already set.
// #define GW_BOARD GW_BOARD_SLZB06MG26U
// #define GW_BOARD GW_BOARD_SLZB06U
// #define GW_BOARD GW_BOARD_WS_C5KIT
// #define GW_BOARD GW_BOARD_M5CORE2
// #define GW_BOARD GW_BOARD_PICO2W

// The board ids (core_board.h has the profiles). Here so that the switches below can follow the board.
#define GW_BOARD_GENERIC_S3 1
#define GW_BOARD_SLZB06MG26U 2
#define GW_BOARD_WS_C5KIT 3
#define GW_BOARD_SLZB06U 4
// 5 was the classic ESP32-WROOM-32 DevKit (1.12.0), removed in 1.13.0: no PSRAM, too little RAM for HTTPS
#define GW_BOARD_M5CORE2 6     // (1.14.0) M5Stack Core2: classic ESP32 + 8 MB PSRAM, display, touch, speaker, mic
#if defined(GW_BOARD) && (GW_BOARD == GW_BOARD_M5CORE2)
#  define GW_IS_CORE2 1
#else
#  define GW_IS_CORE2 0
#endif
// (Pi) The Raspberry Pi Zero 2 W: the same firmware built for Linux (esp32/linux/, a thin platform layer for the
// Arduino and ESP-IDF calls; README section 30). Not an ESP: no NimBLE (BlueZ later), no RMT, I2S, WS2812 or radio chip.
#define GW_BOARD_RPIZERO2W 7
#if defined(GW_BOARD) && (GW_BOARD == GW_BOARD_RPIZERO2W)
#  define GW_IS_LINUX 1
#else
#  define GW_IS_LINUX 0
#endif
// (Pico) The Raspberry Pi Pico 2 W (RP2350 + CYW43439, 4 MB flash, 520 KB SRAM, no PSRAM): the same firmware on
// Earle Philhower's arduino-pico core (esp32/pico/, a platform library for the ESP-IDF calls; README section 31).
// Not an ESP: Bluetooth is BTstack (BLE scanning, a GATT client, A2DP source), no RMT, I2S driver, WS2812, monitor
// mode, Ethernet or radio chip.
#define GW_BOARD_PICO2W 8
#if defined(GW_BOARD) && (GW_BOARD == GW_BOARD_PICO2W)
#  define GW_IS_PICO 1
#else
#  define GW_IS_PICO 0
#endif
#if GW_IS_PICO
#  include "zgw_pico.h"   // (Pico) the ESP32 core's and ESP-IDF's names on arduino-pico (esp32/pico/ZigmonPico)
// the onboard LED is on the CYW43439's WL_GPIO0, not an RP2350 pin: the status LED's pin in the profile, a number no
// GPIO has (esp32/pico/ZigmonPico/src/pico_hw.cpp drives it through the Wi-Fi chip)
#  define GW_PICO_LED 64
#  ifndef GW_WITH_BT_CLASSIC
     // the audio module's Bluetooth: ESP-IDF's Bluedroid calls on BTstack's A2DP source (esp32/pico/.../pico_bluedroid.cpp)
#    define GW_WITH_BT_CLASSIC 1
#  endif
#  ifndef GW_WITH_NIMBLE
#    define GW_WITH_NIMBLE 0
#  endif
#  ifndef GW_WITH_DATAFS
#    define GW_WITH_DATAFS 0
#  endif
#  ifndef GW_WITH_IR
#    define GW_WITH_IR 0
#  endif
#  ifndef GW_WITH_RF433
#    define GW_WITH_RF433 0
#  endif
#  ifndef GW_WITH_RGB_LED
#    define GW_WITH_RGB_LED 0
#  endif
#  ifndef GW_WITH_RF24
#    define GW_WITH_RF24 0
#  endif
#  ifndef GW_WITH_ETH
#    define GW_WITH_ETH 0
#  endif
#  ifndef GW_WITH_LIGHTREMOTE
#    define GW_WITH_LIGHTREMOTE 1   // its BLE lamps: BTstack's advertising (no nRF24: GW_WITH_RF24 0)
#  endif
#  ifndef GW_WITH_BLEHID
#    define GW_WITH_BLEHID 1        // the Bluetooth remote: HID over GATT on BTstack's GATT server (nimble_btstack.cpp)
#  endif
#endif
#if GW_IS_LINUX
// the Pi's green ACT LED (/sys/class/leds/ACT, the kernel's): the status LED's pin in the Pi's profile, a number no
// header GPIO has (esp32/linux/src/arduino.cpp writes it to sysfs)
#  define GW_PI_ACT_LED 100
#  ifndef GW_WITH_BT_CLASSIC
#    define GW_WITH_BT_CLASSIC 0
#  endif
#  ifndef GW_WITH_NIMBLE
#    define GW_WITH_NIMBLE 0
#  endif
#  ifndef GW_WITH_DATAFS
#    define GW_WITH_DATAFS 0
#  endif
#  ifndef GW_WITH_IR
#    define GW_WITH_IR 0
#  endif
#  ifndef GW_WITH_RF433
#    define GW_WITH_RF433 0
#  endif
#  ifndef GW_WITH_RGB_LED
#    define GW_WITH_RGB_LED 0
#  endif
#  ifndef GW_WITH_RF24
#    define GW_WITH_RF24 0
#  endif
#endif

// (1.12.0) Bluetooth Classic audio (the audio module's A2DP source and sink, ESP-IDF's Bluedroid). (1.13.0) No board
// sets it any more (the ESP32-WROOM-32 profile is gone); kept for a classic ESP32 with PSRAM (an ESP32-WROVER). Bluedroid
// cannot share the controller with NimBLE: with it every BLE module is built out.
#ifndef GW_WITH_BT_CLASSIC
#  define GW_WITH_BT_CLASSIC GW_IS_CORE2   // (1.14.0) the M5Stack Core2: a classic ESP32 with PSRAM
#endif
// GW_WITH_NIMBLE 0 builds every BLE module out (yeelock, tuyalock, blesense, blepresence, bleproxy, blehid, blesniff,
// lightremote and the Wi-Fi sniffer's BLE parts).
#ifndef GW_WITH_NIMBLE
#  define GW_WITH_NIMBLE (!GW_WITH_BT_CLASSIC)
#endif
// (Pi) the advertisement-only BLE modules (blesense, blepresence, blesniff) over the shared scanner: NimBLE's on the
// ESP, BlueZ's on the Raspberry Pi (esp32/linux/src/blescan_bluez.cpp)
#ifndef GW_WITH_BLESCAN
#  define GW_WITH_BLESCAN (GW_WITH_NIMBLE || GW_IS_LINUX || GW_IS_PICO)
#endif
// (Pi) the GATT client the locks use (yeelock, tuyalock) and the BLE job task (core_ble.cpp): NimBLE on the ESP,
// esp32/linux/src/nimble_bluez.cpp (BlueZ, a GATT client over ATT) on the Raspberry Pi
#ifndef GW_WITH_BLEGATT
#  define GW_WITH_BLEGATT (GW_WITH_NIMBLE || GW_IS_LINUX || GW_IS_PICO)
#endif
#if GW_WITH_BT_CLASSIC && GW_WITH_NIMBLE
#  error "GW_WITH_BT_CLASSIC needs GW_WITH_NIMBLE 0 (Bluedroid and NimBLE cannot share the controller)"
#endif
#ifndef GW_WITH_DATAFS
#  define GW_WITH_DATAFS 1
#endif
// (1.12.0) The audio module (PROTOCOL.md 24): I2S (an amplifier and a MEMS microphone), or Bluetooth Classic with
// GW_WITH_BT_CLASSIC. 0 leaves it out.
#ifndef GW_WITH_AUDIO
#  define GW_WITH_AUDIO 1
#endif

// ---- Limits (contract section 2) -------------------------------------------------------
#if GW_IS_LINUX   // (Pi) memory enough: the Pirate Audio screens ZIGMon lays out (PROTOCOL.md 26) are larger
#define GW_MAX_BODY              65536
#define GW_MAX_BODY_BIG          131072
#define GW_JSON_NESTING          8        // screens > widgets > items
#else
#define GW_MAX_BODY              8192     // bytes, any request body
#define GW_MAX_BODY_BIG          16384    // (1.0.3) POST /firmware/offer (PROTOCOL.md 10.4.10)
#define GW_JSON_NESTING          6
#endif
#define GW_KNOWN_BODY            65536    // POST /zigmon/v1/known: what ZIGMon already has (PROTOCOL.md 11.11)
#define GW_KNOWN_MAX_NO_PSRAM    64       // ... its entries kept on a board without PSRAM (512 with)
#define GW_MAX_TS_SKEW_S         120      // signed request clock skew while the clock is set
#define GW_REPLAY_WINDOW_S       300      // a nonce is remembered this long
#define GW_REPLAY_RING           64       // contract minimum; see core_proto.h
#define GW_LOCK_STUCK_MS         120000   // (1.3.0) the gateway lock not free this long: noted, restart
#define GW_CLOCK_VALID_FROM      1700000000UL  // time() below this = "clock not set"

#define GW_PAIR_CODE_TTL_S       600      // 10 minutes
#define GW_PAIR_MAX_FAILS        5
#define GW_PAIR_LOCK_S           900      // 15 minutes

#define GW_PBKDF2_ROUNDS         10000
#define GW_PBKDF2_SALT           16
#define GW_SESSION_TTL_S         (12UL * 3600UL)
#define GW_MAX_SESSIONS          4
#define GW_LOGIN_FREE_FAILS      5
#define GW_LOGIN_LOCK_BASE_S     60
#define GW_LOGIN_LOCK_MAX_S      3600
#define GW_FIRSTRUN_WINDOW_S     600      // first-run page: 10 minutes from boot / `webinit`
#define GW_PASSWORD_MIN          8
#define GW_PASSWORD_MAX          64
#define GW_SSO_TTL_S             30       // (1.15.5, PROTOCOL.md 27) a sign-in from ZIGMon: valid 30 s, used once
#define GW_SSO_MAX               4        // at most this many outstanding; a new one evicts the oldest

#define GW_EVENTS_RING           32       // events kept for /zigmon/v1/events
#define GW_EVENT_STATE_MAX       384      // bytes of serialized STATE kept per event
#define GW_LONGPOLL_MAX_WAIT_S   25
#define GW_LONGPOLL_WAITERS      2        // concurrent long polls (each holds a TLS socket)

#define GW_LOG_LINES             64
#define GW_LOG_LINE_LEN          120
// (1.5.1) with PSRAM a line keeps up to this much (the ring is in PSRAM there); without, GW_LOG_LINE_LEN
#define GW_LOG_LINE_LEN_PSRAM    224

#define GW_CLI_LINE_MAX          256
#define GW_CLI_MAX_ARGS          12
#define GW_FACTORY_CONFIRM_S     30

#define GW_NVS_NAMESPACE         "zgw"

// ---- HTTP server ------------------------------------------------------------------------
#define GW_HTTPS_PORT            443
#define GW_HTTP_REDIRECT_PORT    80
// (1.0.2) 10 KB is ESP-IDF's own default for the HTTPS server (the TLS handshake runs on it);
// `mem` shows how much of it was never used. Was 12 KB.
#if defined(CONFIG_IDF_TARGET_ESP32C5)
// (1.7.4) the C5 has ~206 KB of internal RAM and its Wi-Fi buffers cannot go to PSRAM: 8 KB there
// (a C5 never used 5.7 KB of the 10 KB with TLS in PSRAM). Every other chip keeps 10 KB.
#  define GW_HTTPD_STACK         8192
#else
#  define GW_HTTPD_STACK         10240
#endif
// Each TLS session costs ~35-40 KB of heap (internal RAM unless mbedTLS uses PSRAM, see
// core_memdiag.h). The web UI is one gzipped page (CSS and JS inlined), so a browser needs one
// connection; LRU purge closes the idle one when a fourth client comes. Was 4.
#define GW_HTTPD_MAX_SOCKETS     3
#define GW_HTTPD_MAX_SOCKETS_PSRAM 5    // (1.16.2) with PSRAM: ZIGMon's two kept connections and three for a browser

// Long polling hands a request to another task with httpd_req_async_handler_begin(), which
// ESP-IDF has since v5.1 (Arduino core 3.0+). Set to 0 to make /events answer immediately
// (ZIGMon then simply polls).
#ifndef GW_HTTPD_ASYNC
#  if defined(ESP_IDF_VERSION_MAJOR)
#    if (ESP_IDF_VERSION_MAJOR > 5) || (ESP_IDF_VERSION_MAJOR == 5 && ESP_IDF_VERSION_MINOR >= 1)
#      define GW_HTTPD_ASYNC 1
#    else
#      define GW_HTTPD_ASYNC 0
#    endif
#  else
#    define GW_HTTPD_ASYNC 0
#  endif
#endif

// ---- BLE --------------------------------------------------------------------------------
#define GW_BLE_QUEUE             8        // contract: at most 8 waiting jobs, else 409 busy
#define GW_BLE_TASK_STACK        8192     // internal: the BLE jobs save to NVS

// ---- IR and 433 MHz (1.1.0, PROTOCOL.md 11.3) -----------------------------------------
// The ir module needs IRremoteESP8266, the rf433 module rc-switch and SmartRC-CC1101-Driver-Lib
// (README.md, section 2). Set one to 0 to build without its libraries: the module is still listed,
// but cannot be switched on. Both modules are off by default either way.
// (1.14.0) Not on the M5Stack Core2: their interrupt code (IRremoteESP8266's timer, rc-switch's edge interrupt) takes
// IRAM, which Wi-Fi, Bluetooth Classic and the display fill on a classic ESP32 (the modules are listed, they cannot be on).
#ifndef GW_WITH_IR
#  define GW_WITH_IR             (!GW_IS_CORE2)
#endif
#ifndef GW_WITH_RF433
#  define GW_WITH_RF433          (!GW_IS_CORE2)
#endif
// (1.14.0) A WS2812 (the RMT driver). The Core2 has none: its interrupt code would take IRAM there.
#ifndef GW_WITH_RGB_LED
#  define GW_WITH_RGB_LED        (!GW_IS_CORE2)
#endif
// (1.14.0) The M5Stack Core2's own parts: its power chip, display, touch and vibration (core_core2.h, mod_screen.cpp),
// and the deck module (PROTOCOL.md 25)
#ifndef GW_WITH_SCREEN
#  define GW_WITH_SCREEN         GW_IS_CORE2
#endif
// (PROTOCOL.md 26) The screens ZIGMon lays out (pirate_screens.cpp): the Pi's Pirate Audio HAT and the Core2's display
#ifndef GW_WITH_PSCREENS
#  define GW_WITH_PSCREENS       (GW_IS_LINUX || GW_WITH_SCREEN)
#endif

// ---- Light remotes (1.2.0, PROTOCOL.md 11.9) --------------------------------------------
// GW_WITH_LIGHTREMOTE 0 leaves the module out; GW_WITH_RF24 0 builds it without the RF24 library
// (its BLE backend only: BLE lamps paired and driven by the ESP32's own radio). Off by default.
#ifndef GW_WITH_LIGHTREMOTE
#  define GW_WITH_LIGHTREMOTE    GW_WITH_NIMBLE   // (1.12.0) it needs NimBLE (its BLE lamps)
#endif
#ifndef GW_WITH_RF24
#  define GW_WITH_RF24           1
#endif

// ---- The Bluetooth remote (PROTOCOL.md 19) ---------------------------------------------------
// GW_WITH_BLEHID 0 leaves the module out - and NimBLE's GATT server with it (about 140 KB of flash: the
// SLZB-06Mg26U's image is then back well inside its 3 MB app slot). Off by default when built in.
#ifndef GW_WITH_BLEHID
#  define GW_WITH_BLEHID         GW_WITH_NIMBLE   // (1.12.0) out where there is no NimBLE
#endif

// ---- Memory (1.0.2) ---------------------------------------------------------------------
#define GW_WORKER_STACK          12288    // the network worker (cloud import, network tests): TLS
// (1.3.0, RAM) the warning thresholds and the reserve a start must leave are in core_memwatch.h
#define GW_MALLOC_PSRAM_ABOVE    256      // (1.3.0, RAM) malloc() above this many bytes: PSRAM first (from the end of setup())
#define GW_LOOP_STACK            10240    // (1.3.0) the Arduino loop task's stack (the core's 8 KB had 1 KB left)
#define GW_PICO_MAIN_STACK       12288    // (Pico) setup()'s and loop()'s own task: arduino-pico's CORE0 task has 4 KB
// (1.12.1) With no PSRAM a TLS session (~36 KB: two 16.7 KB record buffers) leaves room for no other:
// below these, a connection is closed after its answer instead of kept alive, so the next client's handshake fits
#define GW_LEAN_KEEP_FREE        45000    // bytes of internal RAM free
#define GW_LEAN_KEEP_BLOCK       17000    // ... and the largest free block (one record buffer is 16 717 bytes)
#define GW_POLL_STACK            4096     // (1.3.0) the long-poll waiter (6 KB had 5 KB never used)
// (1.7.4) On the ESP32-C5 only: the long-poll waiter's and the Bluetooth proxy's stacks in PSRAM
// (neither writes to flash; the C5 is single-core, so no other core runs while the flash cache is off).
#if defined(CONFIG_IDF_TARGET_ESP32C5) && defined(CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY)
#  define GW_C5_PSRAM_STACKS     1
#else
#  define GW_C5_PSRAM_STACKS     0
#endif

// ---- Firmware updates (1.0.3, PROTOCOL.md 10) -------------------------------------------
#define GW_OTA_CHUNK             16384    // POST /firmware/chunk: at most this many bytes, raw
#define GW_OTA_MIN_IMAGE         4096
// ZIGMon paces its chunks at 1 MB a minute itself (PROTOCOL.md 10.2); this is only a safety
// limit, four times that, which a ZIGMon that keeps its pace never meets (10.4.6).
#define GW_OTA_RATE_PER_MIN      (4UL * 1024UL * 1024UL)   // bytes a minute ...
#define GW_OTA_BURST             (1024UL * 1024UL)         // ... after a first 1 MB at once
#define GW_OTA_IDLE_S            60       // an update without a chunk for this long is abandoned
#define GW_OTA_VERIFY_S          120      // pending verify: reverted unless confirmed by then
#define GW_OTA_SETTLE_S          10       // ... Wi-Fi + HTTPS up this long confirm it
#define GW_OTA_OFFER_MAX         20       // versions ZIGMon may offer
#define GW_OTA_NOTES_MAX         600      // bytes of notes kept per offered version
#define GW_OTA_REQUEST_TTL_S     1800     // an install request from the web UI waits this long
#define GW_LOG_API_MAX           500      // GET /zigmon/v1/log?lines=: at most

// ---- Network tests (1.0.2) --------------------------------------------------------------
#define GW_NETTEST_DNS_MS        8000
#define GW_NETTEST_TCP_MS        5000
#define GW_NETTEST_HTTPS_MS      12000
#define GW_NETTEST_NTP_MS        10000
#define GW_NETTEST_PING_COUNT    4
