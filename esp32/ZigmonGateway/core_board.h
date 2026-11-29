// ZIGMon ESP32 Gateway - board profiles: which board this image is built for (portable,
// unit-tested in esp32/tests/test_board.cpp).
//
// The board is chosen at COMPILE time (GW_BOARD, below or -DGW_BOARD=... from tools/build-firmware.sh):
//   GW_BOARD_GENERIC_S3   any ESP32 / ESP32-S3 / ESP32-C3 board; the primary target is an
//                         ESP32-S3-N16R8 (16 MB flash, 8 MB octal PSRAM). The default.
//   GW_BOARD_SLZB06MG26U  SMLIGHT SLZB-06Mg26U: an ESP32-S3R2 (2 MB quad PSRAM, 16 MB flash), a
//                         WIZnet W5500 Ethernet (PoE or USB-C power) and an EFR32MG26 Zigbee radio,
//                         which this firmware keeps in reset (no Zigbee here).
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

#define GW_BOARD_GENERIC_S3 1
#define GW_BOARD_SLZB06MG26U 2

#ifndef GW_BOARD
#  define GW_BOARD GW_BOARD_GENERIC_S3
#endif

#if GW_BOARD != GW_BOARD_GENERIC_S3 && GW_BOARD != GW_BOARD_SLZB06MG26U
#  error "GW_BOARD: GW_BOARD_GENERIC_S3 or GW_BOARD_SLZB06MG26U"
#endif
#if GW_BOARD == GW_BOARD_SLZB06MG26U && defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_ESP32S3)
#  error "GW_BOARD_SLZB06MG26U is an ESP32-S3 board: Tools > Board > ESP32S3 Dev Module"
#endif

// (Ethernet) A board with little PSRAM (the SLZB-06Mg26U: 2 MB): the learn lists and the event
// history are smaller (esp32/README.md section 16, the memory plan).
#define GW_SMALL_PSRAM (GW_BOARD == GW_BOARD_SLZB06MG26U)

// (EFR32) The EFR32 as a second radio (core_efr32.h, the efr32radio module): only on a board that has
// one wired to the ESP32. -DGW_WITH_EFR32=0 builds it out there too.
#ifndef GW_WITH_EFR32
#  define GW_WITH_EFR32 (GW_BOARD == GW_BOARD_SLZB06MG26U)
#endif
#if GW_WITH_EFR32 && GW_BOARD != GW_BOARD_SLZB06MG26U
#  error "GW_WITH_EFR32: only the SLZB-06Mg26U profile has an EFR32"
#endif

// The runtime id this build reports (hello, describe, the marker). Lower case, [a-z0-9-], 3-16.
#if GW_BOARD == GW_BOARD_SLZB06MG26U
#  define GW_BOARD_KEY "slzb-06mg26u"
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
  const char* key;             // "generic" | "slzb-06mg26u"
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
  const Reserved* reserved;    // the pins the board wires to its own parts
  size_t nReserved;
  // ---- sources and confidence of the pin map (esp32/README.md section 16) ----
  const char* pinSource;
};

const Profile& current();                      // the profile this image is built for
const Profile* byKey(const char* key);         // nullptr when unknown
const Profile& of(uint8_t id);                 // GW_BOARD_* (unknown: the generic one)
inline const char* key() { return current().key; }

// A board id as a reader takes it: "" / missing means "generic" (old gateways, old manifests).
// nullptr when it is not a valid id ([a-z][a-z0-9-]{2,15}).
const char* normKey(const char* key);
bool sameBoard(const char* a, const char* b);  // normKey(a) == normKey(b), both valid

// (1.3.0) A board without a WS2812 (rgbLed == -1: the SLZB-06Mg26U) has no RGB settings at all.
inline bool hasRgb(const Profile& p) { return p.rgbLed != -1; }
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
