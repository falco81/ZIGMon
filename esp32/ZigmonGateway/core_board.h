// ZIGMon ESP32 Gateway - board profiles: which board this image is built for (portable,
// unit-tested in esp32/tests/test_board.cpp).
//
// The board is chosen at COMPILE time (GW_BOARD, below or -DGW_BOARD=... from tools/build-firmware.sh):
//   GW_BOARD_GENERIC_S3   any ESP32 / ESP32-S3 / ESP32-C3 board; the primary target is an
//                         ESP32-S3-N16R8 (16 MB flash, 8 MB octal PSRAM). The default.
//   GW_BOARD_WS_C5KIT     (1.7.0) Waveshare ESP32-C5-WIFI6-KIT (N16R8 and its siblings): an ESP32-C5-WROOM-1,
//                         a WS2812B on GPIO 27, BOOT on GPIO 28, the battery's voltage on GPIO 6 (a 200k/100k
//                         divider), a CH343P on UART0 (GPIO 11/12) and the native USB on GPIO 13/14; its red
//                         power LED and red charge LED are wired to the supply and the charger: no GPIO darkens them
//   GW_BOARD_SLZB06MG26U  SMLIGHT SLZB-06Mg26U: an ESP32-S3R2 (2 MB quad PSRAM, 16 MB flash), a
//                         WIZnet W5500 Ethernet (PoE or USB-C power) and an EFR32MG26 Zigbee radio,
//                         which this firmware keeps in reset (no Zigbee here).
//   GW_BOARD_M5CORE2      (1.14.0) M5Stack Core2 (v1.0 with an AXP192, v1.1 with an AXP2101): a classic ESP32-D0WDQ6-V3,
//                         8 MB PSRAM, 16 MB flash, an ILI9342C 320x240 display and an FT6336U touch panel, an NS4168
//                         I2S speaker, an SPM1423 PDM microphone, a vibration motor. Bluetooth Classic audio, no BLE.
//   GW_BOARD_SLZB06U      (1.8.0) SMLIGHT SLZB-06U: the same board (PCB 1.73, the same pins) with a TI CC2652P radio
//                         instead of the EFR32MG26: Z-Stack coordinator (bridged to TCP 6638) or router, installed
//                         over the chip's ROM bootloader (core_ti.h, the tiradio module).
// A profile gives the defaults (the LEDs, the W5500's pins, the network priority), what the board
// has (Ethernet, a free GPIO header) and how much PSRAM to expect. The pins a board wires to its own
// parts are claimed for "board" (core_pins.h), so no module can take them. The Ethernet, radio and
// LED pins are settings too (core_board_hw.cpp, section "board"): a wrong guess is fixed without a
// rebuild. The runtime id ("generic", "slzb-06mg26u") is in hello, describe, the System page and the
// firmware marker (core_marker.h); a gateway that reports none is "generic".
//
// SLZB-06Mg26U pins: SMLIGHT's own ESPHome board definition for the 06xU family
// (github.com/smlight-tech/slzb-esphome, hw_defs/06xu/r1_73.yaml), matched by an independent bridge
// firmware for the SLZB-06MU whose author read them from a running board over JTAG
// (github.com/ostaninkf/slzb-06mu-bridge, main/board.h). esp32/README.md section 16 lists them with
// how sure each one is.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "gw_config.h"
#if defined(ESP_PLATFORM)
#  include "sdkconfig.h"
#endif

// the ids GW_BOARD_GENERIC_S3 (1), GW_BOARD_SLZB06MG26U (2), GW_BOARD_WS_C5KIT (3) and GW_BOARD_SLZB06U (4) are in
// gw_config.h (5, the ESP32-WROOM-32 DevKit of 1.12, was removed in 1.13.0)

#ifndef GW_BOARD
#  define GW_BOARD GW_BOARD_GENERIC_S3
#endif

#if GW_BOARD != GW_BOARD_GENERIC_S3 && GW_BOARD != GW_BOARD_SLZB06MG26U && GW_BOARD != GW_BOARD_WS_C5KIT && \
    GW_BOARD != GW_BOARD_SLZB06U && GW_BOARD != GW_BOARD_M5CORE2 && GW_BOARD != GW_BOARD_RPIZERO2W && \
    GW_BOARD != GW_BOARD_PICO2W
#  error "GW_BOARD: GW_BOARD_GENERIC_S3, GW_BOARD_SLZB06MG26U, GW_BOARD_SLZB06U, GW_BOARD_WS_C5KIT, GW_BOARD_M5CORE2, GW_BOARD_RPIZERO2W or GW_BOARD_PICO2W"
#endif
#if GW_BOARD == GW_BOARD_PICO2W && defined(ESP_PLATFORM)
#  error "GW_BOARD_PICO2W is the arduino-pico build (esp32/pico/build.sh, Tools > Board > Raspberry Pi Pico 2W), not an ESP image"
#endif
#if GW_BOARD == GW_BOARD_RPIZERO2W && defined(ESP_PLATFORM)
#  error "GW_BOARD_RPIZERO2W is the Linux build (esp32/linux/build.sh), not an ESP image"
#endif
#if GW_BOARD == GW_BOARD_M5CORE2 && defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_ESP32)
#  error "GW_BOARD_M5CORE2 is a classic ESP32 board: Tools > Board > ESP32 Dev Module, PSRAM Enabled"
#endif
// (1.8.0) the SLZB 06xU family: the SLZB-06Mg26U and the SLZB-06U share the board, its pins and its parts
#define GW_SLZB_U (GW_BOARD == GW_BOARD_SLZB06MG26U || GW_BOARD == GW_BOARD_SLZB06U)
#if GW_BOARD == GW_BOARD_WS_C5KIT && defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_ESP32C5)
#  error "GW_BOARD_WS_C5KIT is an ESP32-C5 board: Tools > Board > ESP32C5 Dev Module"
#endif
#if GW_SLZB_U && defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_ESP32S3)
#  error "the SLZB-06Mg26U and the SLZB-06U are ESP32-S3 boards: Tools > Board > ESP32S3 Dev Module"
#endif

// (Ethernet) A board with little PSRAM (the SLZB-06Mg26U: 2 MB): the learn lists and the event
// history are smaller (esp32/README.md section 16, the memory plan).
#define GW_SMALL_PSRAM GW_SLZB_U

// (EFR32) The EFR32 as a second radio (core_efr32.h, the efr32radio module): only on a board that has
// one wired to the ESP32. -DGW_WITH_EFR32=0 builds it out there too.
// (1.9.0) GW_WITH_EFR32 is the ZIGMon radio client (core_efr32: BLE, GFSK, the spectrum, 802.15.4, the submodules): on the
// SLZB-06Mg26U's EFR32, and on the SLZB-06U's CC2652P once ZIGMon radio runs there (GW_RADIO_TI: the tiradio module installs
// it and hands the UART over). GW_WITH_GECKO is what only the EFR32 has: its Gecko bootloader, .gbl images and their
// updates, the EFR32's radio modes (NCP, router, RCP) - the CC2652P's are the tiradio module's.
// (1.8.0) The TI CC2652P (core_ti.h, the tiradio module): the SLZB-06U's radio. -DGW_WITH_TI=0 builds it out.
#ifndef GW_WITH_TI
#  define GW_WITH_TI (GW_BOARD == GW_BOARD_SLZB06U)
#endif
#if GW_WITH_TI && GW_BOARD != GW_BOARD_SLZB06U
#  error "GW_WITH_TI: only the SLZB-06U profile has a CC2652P"
#endif
#ifndef GW_WITH_EFR32
#  define GW_WITH_EFR32 (GW_BOARD == GW_BOARD_SLZB06MG26U || (GW_BOARD == GW_BOARD_SLZB06U && GW_WITH_TI))
#endif
#if GW_WITH_EFR32 && GW_BOARD != GW_BOARD_SLZB06MG26U && GW_BOARD != GW_BOARD_SLZB06U
#  error "GW_WITH_EFR32: only the SLZB-06Mg26U (its EFR32) and the SLZB-06U (ZIGMon radio on its CC2652P) have it"
#endif
#if GW_WITH_EFR32 && GW_BOARD == GW_BOARD_SLZB06U && !GW_WITH_TI
#  error "GW_WITH_EFR32 on the SLZB-06U needs GW_WITH_TI (the tiradio module installs ZIGMon radio and hands the UART over)"
#endif
#define GW_RADIO_TI (GW_WITH_EFR32 && GW_BOARD == GW_BOARD_SLZB06U)
#define GW_WITH_GECKO (GW_WITH_EFR32 && !GW_RADIO_TI)
// (1.10.0) the second radio's images from ZIGMon (core_radiofw: offers, sends, install requests): the EFR32's and the
// SLZB-06U's CC2652P alike
#define GW_RADIO_FW (GW_WITH_GECKO || GW_RADIO_TI)
// (1.9.0) the second radio's chip in words: the radio pages, the submodules' waits
#define GW_RADIO_CHIP (GW_RADIO_TI ? "CC2652P" : "EFR32")
// the TCP serial bridge (core_efr32bridge.h) serves either radio
#define GW_WITH_RADIO_BRIDGE (GW_WITH_EFR32 || GW_WITH_TI)

// The runtime id this build reports (hello, describe, the marker). Lower case, [a-z0-9-], 3-16.
#if GW_BOARD == GW_BOARD_SLZB06MG26U
#  define GW_BOARD_KEY "slzb-06mg26u"
#elif GW_BOARD == GW_BOARD_SLZB06U
#  define GW_BOARD_KEY "slzb-06u"
#elif GW_BOARD == GW_BOARD_WS_C5KIT
#  define GW_BOARD_KEY "ws-c5-wifi6-kit"
#elif GW_BOARD == GW_BOARD_M5CORE2
#  define GW_BOARD_KEY "m5stack-core2"
#elif GW_BOARD == GW_BOARD_RPIZERO2W
#  define GW_BOARD_KEY "rpi-zero2w"
#elif GW_BOARD == GW_BOARD_PICO2W
#  define GW_BOARD_KEY "rpi-pico2w"
#else
#  define GW_BOARD_KEY "generic"
#endif

namespace gw {
namespace board {

static const char* const GENERIC = "generic";

// What the EFR32 (or any radio chip a board carries next to the ESP) is made to do at boot.
enum Radio : uint8_t {
  RADIO_RESET = 0,   // held in reset by its RESET pin: quiet, no UART traffic, least power (default)
  RADIO_RUN = 1,     // released: it runs whatever firmware it has; this firmware never talks to it
};
const char* radioName(uint8_t r);              // "reset" | "run"
bool parseRadio(const char* s, uint8_t* out);

struct EthPins {
  int8_t sck, miso, mosi, cs, irq, rst;        // -1 = none (irq: polled, rst: not wired)
};

struct Reserved {
  int8_t pin;
  const char* role;                            // "W5500 SCK", "EFR32 RESET", ...
};

struct Profile {
  uint8_t id;                  // GW_BOARD_*
  const char* key;             // "generic" | "slzb-06mg26u" | "ws-c5-wifi6-kit"
  const char* name;            // what the System page shows
  // ---- Ethernet ----
  bool ethernet;               // a W5500 is on the board
  EthPins eth;                 // its pins (all -1 when none)
  uint8_t ethMhz;              // the SPI clock
  uint8_t netPriority;         // the default network priority (core_ethlogic.h, Priority)
  // ---- LEDs ----
  int8_t rgbLed;               // the WS2812's data pin by default; -2 = the chip's usual one (led_write.h), -1 = none
  int8_t statusLed;            // a plain LED for the status (the led module's second LED); -1 = none
  bool statusLedLow;           // ... lit by driving it low
  uint8_t statusLedMode;       // ... its default mode (led::Mode2)
  int8_t linkLed;              // a plain LED lit while Ethernet has a link; -1 = none
  bool linkLedLow;
  int8_t rj45Led;              // the RJ45 jack's LEDs: an enable line; -1 = none
  bool rj45LedLow;             // ... enabled by driving it low
  // ---- the radio chip that is not used ----
  int8_t radioRst;             // its RESET line; -1 = none
  bool radioRstLow;            // ... held in reset by driving it low
  int8_t radioBoot;            // its BOOT line (left alone: an input)
  // ---- the rest ----
  int8_t button;               // the user button (GPIO 0 = the ESP's BOOT/download button)
  bool gpioHeader;             // free GPIOs for wires (ir, rf433, nRF24 and the like)
  uint32_t psramBytes;         // the PSRAM the module has, 0 = it depends (generic)
  bool psramOctal;             // octal (OPI) PSRAM: GPIO 33-37 are taken
  bool smallPsram;             // scale the RAM-hungry tables down (scaled())
  bool consoleUsb;             // the CLI is on the native USB (USB CDC On Boot): GPIO 43/44 are not the console
  int8_t batteryAdc;           // (1.7.0) the battery's voltage through a divider on this ADC pin; -1 = none
  uint8_t batteryDiv;          // ... the divider's ratio (3: 200k over 100k)
  const char* fixedLeds;       // (1.7.0) LEDs wired to the supply or a charger (no GPIO): what silent mode cannot darken
  const Reserved* reserved;    // the pins the board wires to its own parts
  size_t nReserved;
  // ---- sources and confidence of the pin map (esp32/README.md section 16) ----
  const char* pinSource;
};

const Profile& current();                      // the profile this image is built for
uint32_t psramUsable();                         // (1.15.10) its PSRAM the chip can use (the classic ESP32: at most 4 MB)
const Profile* byKey(const char* key);         // nullptr when unknown
const Profile& of(uint8_t id);                 // GW_BOARD_* (unknown: the generic one)
inline const char* key() { return current().key; }
// (1.8.0) one of SMLIGHT's 06xU boards (the SLZB-06Mg26U, the SLZB-06U): the same PCB, pins and parts
inline bool isSlzbU(const Profile& p) { return p.id == GW_BOARD_SLZB06MG26U || p.id == GW_BOARD_SLZB06U; }
// (1.14.0) the M5Stack Core2: its power chip, display and touch (core_core2.h)
inline bool isCore2(const Profile& p) { return p.id == GW_BOARD_M5CORE2; }
// (Pi) the Raspberry Pi Zero 2 W: the Linux build
inline bool isPi(const Profile& p) { return p.id == GW_BOARD_RPIZERO2W; }
// (Pico) the Raspberry Pi Pico 2 W: the arduino-pico build (RP2350, no PSRAM, BTstack)
inline bool isPico(const Profile& p) { return p.id == GW_BOARD_PICO2W; }
// (i2c 1.0.3) the I2C module's default pins: the Core2's Port A (the red Grove socket: SDA 32, SCL 33 - a bus of its
// own, not the internal one on 21 / 22), a DevKit's header 8 / 9, else none (set them first). Never the classic ESP32's
// GPIO 6-11 (its SPI flash: driving them hangs the chip).
inline void i2cDefaultPins(const Profile& p, int* sda, int* scl) {
  if (isCore2(p)) { *sda = 32; *scl = 33; return; }
  *sda = p.gpioHeader ? 8 : -1;
  *scl = p.gpioHeader ? 9 : -1;
}
// a pin of the chip's SPI flash (never to be driven): the classic ESP32's GPIO 6-11 (target 0 = led::T_ESP32)
inline bool flashPin(uint8_t target, int pin) { return target == 0 && pin >= 6 && pin <= 11; }

// (Pico) The modules a board cannot run at all, and why (compiled out of its image): the gateway lists them in GET
// /system, GET /modules and hello ("unavailable": [{id, name, why}]) so its page and ZIGMon show them as not
// available instead of leaving them out silently. Empty (n = 0) on a board that has them all.
struct Unavailable {
  const char* id;
  const char* name;
  const char* why;
};
const Unavailable* unavailable(const Profile& p, size_t* n);

// A board id as a reader takes it: "" / missing means "generic" (old gateways, old manifests).
// nullptr when it is not a valid id ([a-z][a-z0-9-]{2,15}).
const char* normKey(const char* key);
bool sameBoard(const char* a, const char* b);  // normKey(a) == normKey(b), both valid

// (1.3.0) A board without a WS2812 (rgbLed == -1: the SLZB-06Mg26U) has no RGB settings at all.
inline bool hasRgb(const Profile& p) { return p.rgbLed != -1; }

// (1.7.0) A board that measures its Li-ion battery (the Waveshare ESP32-C5-WIFI6-KIT: GPIO 6 over 200k/100k).
inline bool hasBattery(const Profile& p) { return p.batteryAdc >= 0 && p.batteryDiv > 0; }
// The battery's millivolts from the ADC pin's millivolts; 0 when it reads as no battery (under 2.5 V).
uint32_t batteryMv(const Profile& p, uint32_t pinMv);
// A single Li-ion cell's charge from its resting voltage (3.30 V empty .. 4.15 V full), 0-100.
uint8_t batteryPercent(uint32_t mv);
inline bool hasRgb() { return hasRgb(current()); }
// The names the LED page gives the board's own LEDs: "LED1 (status)", "LED2 (link)" on the SLZB;
// nullptr when the board has none (a generic board: "Second LED").
const char* statusLedName(const Profile& p);
const char* linkLedName(const Profile& p);

// The board's own LED pins (status and link): allowed although they are strapping pins.
bool isBoardLed(const Profile& p, int pin);
inline bool isBoardLed(int pin) { return isBoardLed(current(), pin); }

// Why a module that needs free GPIOs (ir, rf433, nRF24) cannot simply be switched on here, or
// nullptr. With no header, it may be switched on only once at least one of its pins is set
// (pinsSet): to pads soldered by the user.
const char* gpioProblem(const Profile& p, bool pinsSet);
inline const char* gpioProblem(bool pinsSet) { return gpioProblem(current(), pinsSet); }
// The sentence a module's description adds on such a board ("" when there is a header).
const char* gpioNote(const Profile& p);
inline const char* gpioNote() { return gpioNote(current()); }

// A table's size on this board: full, or scaled down (3/4, at least lo) where PSRAM is small.
size_t scaled(const Profile& p, size_t full, size_t lo);
inline size_t scaled(size_t full, size_t lo) { return scaled(current(), full, lo); }

// ---- the settings (section "board"; NVS, applied at the next start) ----------------------------
struct Settings {
  EthPins eth;
  uint8_t radio;               // Radio
  bool rj45Leds;               // the jack's LEDs on
  int8_t linkLed;              // -1 = none
  bool linkLedLow;
};
Settings defaults(const Profile& p);

// nullptr when the pins can drive the W5500 on this board (cs/sck/miso/mosi set when `need`, no pin
// twice, none the chip keeps for flash, PSRAM, USB or the console - led::pinProblem's rules, plus
// the classic ESP32's input-only pins for MISO and INT), else why ("W5500 CS: ..."). For the chip
// `target` (led::Target).
const char* ethPinsProblem(const Profile& p, const EthPins& e, bool need, uint8_t target);
// The whole section: pins as above, the link LED not one of them.
const char* settingsProblem(const Profile& p, const Settings& s, uint8_t target);

}  // namespace board
}  // namespace gw
