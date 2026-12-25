// ZIGMon ESP32 Gateway - board profiles (see core_board.h). Portable.
#include "core_board.h"

#include <stdio.h>
#include <string.h>

#include "led_logic.h"

namespace gw {
namespace board {

namespace {

// The SLZB-06Mg26U's own parts, besides the W5500, the LEDs and the radio's RESET line (those are
// settings, claimed from them). SMLIGHT hw_defs/06xu/r1_73.yaml; see esp32/README.md section 16.
const Reserved kSlzbFixed[] = {
    {0, "button (BOOT)"},        {4, "USB-C CC1 sense"},  {5, "USB-C CC2 sense"},
    {14, "EFR32 UART RTS"},      {15, "EFR32 UART CTS"},  {16, "EFR32 BOOT"},
    {17, "EFR32 UART (ESP TX)"}, {18, "EFR32 UART (ESP RX)"},
    {43, "I2C SCL"},             {44, "I2C SDA"},         {47, "USB host/device select"},
    {48, "PoE to USB power"},
};

const Profile kGeneric = {
    GW_BOARD_GENERIC_S3,
    "generic",
    "ESP32 board (generic)",
    false,                       // a W5500 can be wired: its pins are settings
    {-1, -1, -1, -1, -1, -1},
    20,
    0,                           // Wi-Fi only
    -2,                          // the RGB LED: GPIO 48 on an S3 (led_write.h)
    -1, false, 0,
    -1, false,
    -1, false,
    -1, false, -1,
#if defined(CONFIG_IDF_TARGET_ESP32C5)
    28,                          // (1.7.0) the ESP32-C5 DevKitC-1's BOOT button
#else
    0,
#endif
    true,
    0,
#if defined(CONFIG_IDF_TARGET_ESP32C5)
    false,                       // (1.7.0) the ESP32-C5-WIFI6-N16R8: quad PSRAM (and no GPIO 33-37)
#else
    true,                        // an N16R8: octal PSRAM
#endif
    false,
    false,
    -1, 0, "",
    nullptr, 0,
    "",
    false, -1, false, false,     // (1.12.0) no PSRAM, the user LED, on the console's TX, Bluetooth Classic
};

// (1.7.0) the Waveshare ESP32-C5-WIFI6-KIT: its schematic (ESP32-C5-WIFI6-KIT-NXRX) - GPIO 6 the battery's voltage
// (BAT over 200k / 100k), 27 the WS2812B, 28 BOOT, 11/12 UART0 to the CH343P, 13/14 the native USB
const Reserved kWsC5Fixed[] = {
    {6, "battery voltage (BAT_ADC)"}, {11, "UART0 TX (CH343P)"}, {12, "UART0 RX (CH343P)"},
    {13, "native USB D-"},            {14, "native USB D+"},
};

const Profile kWsC5 = {
    GW_BOARD_WS_C5KIT,
    "ws-c5-wifi6-kit",
    "Waveshare ESP32-C5-WIFI6-KIT",
    false,                       // a W5500 can be wired: its pins are settings
    {-1, -1, -1, -1, -1, -1},
    20,
    0,                           // Wi-Fi only (2.4 and 5 GHz)
    27,                          // the WS2812B (RGB_CTRL)
    -1, false, 0,
    -1, false,
    -1, false,
    -1, false, -1,
    28,                          // BOOT (Key2)
    true,                        // two 16-pin headers
    0,                           // N16R8, N16R4, N8R4...: the module tells
    false,                       // quad PSRAM
    false,
    false,                       // the CLI on the UART USB-C (CH343P); the other USB-C is the native USB
    6, 3,                        // BAT_ADC: 200k / 100k
    "the red power LED (3.3 V) and the red charge LED (the ETA6098 charger)",
    kWsC5Fixed, sizeof kWsC5Fixed / sizeof kWsC5Fixed[0],
    "Waveshare ESP32-C5-WIFI6-KIT-NXRX schematic; the SDK's esp32c5 spi_pins.h, uart_pins.h, io_mux_reg.h",
    false, -1, false, false,     // (1.12.0) no PSRAM, the user LED, on the console's TX, Bluetooth Classic
};

const Profile kSlzb = {
    GW_BOARD_SLZB06MG26U,
    "slzb-06mg26u",
    "SMLIGHT SLZB-06Mg26U",
    true,
    {42, 41, 39, 2, 38, 40},     // SCK, MISO, MOSI, CS, INT, RST
    20,
    1,                           // Ethernet first, Wi-Fi as the fallback
    -1,                          // no WS2812
    // (1.7.2) LED1 and LED2: lit while the pin is HIGH. SMLIGHT's sources disagree - slzb-esphome's hw_defs say
    // inverted, slzb-os-scripts' blink_led example writes 1 for "on" - and on the gateways out there silent mode (which
    // drove them HIGH as "dark") left both lit. Each one's polarity is a setting (board::ledPolarity*, the LEDs page).
    46, false, 2,                // LED1: active high, status
    45, false,                   // LED2: active high, the Ethernet link
    1, true,                     // the RJ45 LEDs: enabled low
    21, true, 16,                // EFR32 RESET (low = reset), BOOT
    0,
    false,                       // no free GPIO header
    2u * 1024u * 1024u,
    false,                       // quad PSRAM: GPIO 33-37 are free (but not wired out)
    true,
    true,                        // the CLI on USB-C: GPIO 43/44 are the board's I2C
    -1, 0, "",
    kSlzbFixed, sizeof kSlzbFixed / sizeof kSlzbFixed[0],
    "SMLIGHT slzb-esphome hw_defs/06xu/r1_73.yaml; ostaninkf/slzb-06mu-bridge main/board.h (read over JTAG)",
    false, -1, false, false,     // (1.12.0) no PSRAM, the user LED, on the console's TX, Bluetooth Classic
};

// (1.8.0) the SLZB-06U: the same board, a TI CC2652P on the same UART and lines (hw_defs/06xu/r1_73.yaml: one radio on
// UART2, its FLASH line GPIO 16 and RESET GPIO 21, both active low)
const Reserved kSlzbUFixed[] = {
    {0, "button (BOOT)"},          {4, "USB-C CC1 sense"},  {5, "USB-C CC2 sense"},
    {14, "CC2652P UART RTS"},      {15, "CC2652P UART CTS"}, {16, "CC2652P bootloader (FLASH)"},
    {17, "CC2652P UART (ESP TX)"}, {18, "CC2652P UART (ESP RX)"},
    {43, "I2C SCL"},               {44, "I2C SDA"},         {47, "USB host/device select"},
    {48, "PoE to USB power"},
};

const Profile kSlzbU = {
    GW_BOARD_SLZB06U,
    "slzb-06u",
    "SMLIGHT SLZB-06U",
    true,
    {42, 41, 39, 2, 38, 40},     // SCK, MISO, MOSI, CS, INT, RST
    20,
    1,                           // Ethernet first, Wi-Fi as the fallback
    -1,                          // no WS2812
    // (1.7.2) LED1 and LED2: lit while the pin is HIGH. SMLIGHT's sources disagree - slzb-esphome's hw_defs say
    // inverted, slzb-os-scripts' blink_led example writes 1 for "on" - and on the gateways out there silent mode (which
    // drove them HIGH as "dark") left both lit. Each one's polarity is a setting (board::ledPolarity*, the LEDs page).
    46, false, 2,                // LED1: active high, status
    45, false,                   // LED2: active high, the Ethernet link
    1, true,                     // the RJ45 LEDs: enabled low
    21, true, 16,                // CC2652P RESET (low = reset), its bootloader line (low at reset = the ROM bootloader)
    0,
    false,                       // no free GPIO header
    2u * 1024u * 1024u,
    false,                       // quad PSRAM: GPIO 33-37 are free (but not wired out)
    true,
    true,                        // the CLI on USB-C: GPIO 43/44 are the board's I2C
    -1, 0, "",
    kSlzbUFixed, sizeof kSlzbUFixed / sizeof kSlzbUFixed[0],
    "SMLIGHT slzb-esphome hw_defs/06xu/r1_73.yaml; ostaninkf/slzb-06mu-bridge main/board.h (read over JTAG)",
    false, -1, false, false,     // (1.12.0) no PSRAM, the user LED, on the console's TX, Bluetooth Classic
};

// (1.12.0) a classic ESP32-WROOM-32 DevKit (ESP32-DevKitC / "ESP32 DEVKIT V1" and the clones): ESP32-D0WDQ6 (rev 1 or
// later), 4 MB of flash, no PSRAM. GPIO 6-11 are its flash (led_logic refuses them); 0 the BOOT button; 1/3 UART0 to the
// USB-serial chip. The user LED of these boards varies (GPIO 2 on most DEVKIT V1, GPIO 1 on the ones whose blue LED is on
// the TX line): GPIO 1 by default, a setting. On GPIO 1 it is lit only while it signals and the console keeps TX otherwise.
const Reserved kWroomFixed[] = {
    {0, "button (BOOT)"}, {3, "UART0 RX (the USB-serial chip)"},
};

const Profile kWroom32 = {
    GW_BOARD_WROOM32,
    "esp32-wroom32",
    "ESP32-WROOM-32 DevKit",
    false,                       // a W5500 can be wired: its pins are settings
    {-1, -1, -1, -1, -1, -1},
    20,
    0,                           // Wi-Fi only
    -1,                          // no WS2812
    -1, false, 0,                // no fixed status LED: the user LED below is the led module's second LED
    -1, false,
    -1, false,
    -1, false, -1,
    0,                           // BOOT
    true,                        // two 15/19-pin headers
    0,                           // no PSRAM
    false,
    false,
    false,                       // the CLI on UART0 (the board's USB socket, a CP2102 or a CH340)
    -1, 0, "the red power LED (3.3 V)",
    kWroomFixed, sizeof kWroomFixed / sizeof kWroomFixed[0],
    "Espressif ESP32-WROOM-32 datasheet (GPIO 6-11 the flash, 34-39 input only); the DevKit's own LED: the user's board",
    true,                        // no PSRAM
    1, true,                     // the user LED: GPIO 1 by default (a setting), UART0 TX: lit only while it signals
    true,                        // Bluetooth Classic audio (the audio module), no BLE
};

bool validKeyChars(const char* s) {
  size_t n = s ? strlen(s) : 0;
  if (n < 3 || n > 16 || !(s[0] >= 'a' && s[0] <= 'z')) return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

void say(char* buf, size_t cap, const char* what, const char* why) { snprintf(buf, cap, "%s: %s", what, why); }

}  // namespace

const char* radioName(uint8_t r) { return r == RADIO_RUN ? "run" : "reset"; }

bool parseRadio(const char* s, uint8_t* out) {
  if (!s) return false;
  if (strcmp(s, "reset") == 0) { *out = RADIO_RESET; return true; }
  if (strcmp(s, "run") == 0) { *out = RADIO_RUN; return true; }
  return false;
}

const Profile& current() {
#if GW_BOARD == GW_BOARD_SLZB06MG26U
  return kSlzb;
#elif GW_BOARD == GW_BOARD_SLZB06U
  return kSlzbU;
#elif GW_BOARD == GW_BOARD_WS_C5KIT
  return kWsC5;
#elif GW_BOARD == GW_BOARD_WROOM32
  return kWroom32;
#else
  return kGeneric;
#endif
}

const Profile& of(uint8_t id) {
  return id == GW_BOARD_SLZB06MG26U ? kSlzb : id == GW_BOARD_SLZB06U ? kSlzbU : id == GW_BOARD_WS_C5KIT ? kWsC5
         : id == GW_BOARD_WROOM32 ? kWroom32 : kGeneric;
}

const Profile* byKey(const char* key) {
  const char* k = normKey(key);
  if (!k) return nullptr;
  if (strcmp(k, kGeneric.key) == 0) return &kGeneric;
  if (strcmp(k, kSlzb.key) == 0) return &kSlzb;
  if (strcmp(k, kSlzbU.key) == 0) return &kSlzbU;
  if (strcmp(k, kWsC5.key) == 0) return &kWsC5;
  if (strcmp(k, kWroom32.key) == 0) return &kWroom32;
  return nullptr;
}

const char* normKey(const char* key) {
  if (!key || !*key) return GENERIC;
  return validKeyChars(key) ? key : nullptr;
}

bool sameBoard(const char* a, const char* b) {
  const char* x = normKey(a);
  const char* y = normKey(b);
  return x && y && strcmp(x, y) == 0;
}

const char* statusLedName(const Profile& p) {
  if (p.statusLed < 0) return nullptr;
  return isSlzbU(p) ? "LED1 (status)" : "Status LED";
}
const char* linkLedName(const Profile& p) {
  if (p.linkLed < 0) return nullptr;
  return isSlzbU(p) ? "LED2 (link)" : "Link LED";
}

bool isBoardLed(const Profile& p, int pin) {
  return pin >= 0 && (pin == p.statusLed || pin == p.linkLed || pin == p.userLed);
}

const char* gpioProblem(const Profile& p, bool pinsSet) {
  if (p.gpioHeader || pinsSet) return nullptr;
  return isSlzbU(p)
             ? "the SLZB has no free GPIO header: set the pins (to pads you soldered wires to) first"
             : "this board has no free GPIO header: set the pins first";
}

const char* gpioNote(const Profile& p) {
  return p.gpioHeader ? "" : " No free GPIO header on this board: solder wires to free pads and set the pins.";
}

size_t scaled(const Profile& p, size_t full, size_t lo) {
  if (p.noPsram) return lo < full ? lo : full;
  if (!p.smallPsram) return full;
  size_t s = full * 3 / 4;
  return s < lo ? lo : s;
}

uint32_t batteryMv(const Profile& p, uint32_t pinMv) {
  if (!hasBattery(p)) return 0;
  uint32_t mv = pinMv * p.batteryDiv;
  return mv < 2500 ? 0 : mv;
}

uint8_t batteryPercent(uint32_t mv) {
  // the discharge curve of a Li-ion cell at a light load, in steps (mV, %)
  static const uint16_t V[] = {3300, 3500, 3600, 3700, 3750, 3800, 3850, 3900, 4000, 4100, 4150};
  static const uint8_t P[] = {0, 5, 10, 20, 30, 40, 50, 60, 75, 90, 100};
  const size_t n = sizeof V / sizeof V[0];
  if (mv <= V[0]) return 0;
  if (mv >= V[n - 1]) return 100;
  for (size_t i = 1; i < n; i++)
    if (mv < V[i]) return (uint8_t)(P[i - 1] + (uint32_t)(P[i] - P[i - 1]) * (mv - V[i - 1]) / (V[i] - V[i - 1]));
  return 100;
}

Settings defaults(const Profile& p) {
  Settings s;
  memset(&s, 0, sizeof s);
  s.eth = p.eth;
  s.radio = RADIO_RESET;
  s.rj45Leds = true;
  s.linkLed = p.linkLed;
  s.linkLedLow = p.linkLedLow;
  return s;
}

const char* ethPinsProblem(const Profile& p, const EthPins& e, bool need, uint8_t target) {
  static char buf[96];
  struct One {
    int8_t pin;
    const char* role;
    bool required;
    bool input;
  } pins[] = {{e.sck, "W5500 SCK", true, false}, {e.miso, "W5500 MISO", true, true}, {e.mosi, "W5500 MOSI", true, false},
              {e.cs, "W5500 CS", true, false},   {e.irq, "W5500 INT", false, true}, {e.rst, "W5500 RST", false, false}};
  const led::Target t = (led::Target)target;
  for (const One& o : pins) {
    if (o.pin < -1 || o.pin > 48) { say(buf, sizeof buf, o.role, "-1 (none) or a GPIO 0-48"); return buf; }
    if (o.pin == -1) {
      if (need && o.required) { say(buf, sizeof buf, o.role, "needed for Ethernet"); return buf; }
      continue;
    }
    // The board's own wiring is what it is: its default pins are fine even where the generic rules
    // would refuse them.
    bool boardDefault = o.pin == p.eth.sck || o.pin == p.eth.miso || o.pin == p.eth.mosi || o.pin == p.eth.cs ||
                        o.pin == p.eth.irq || o.pin == p.eth.rst;
    if (!boardDefault) {
      const char* why = led::pinProblem(o.pin, t, -1);
      // The classic ESP32's GPIO 34-39 are input only: fine for MISO and INT.
      if (why && o.input && t == led::T_ESP32 && o.pin >= 34 && o.pin <= 39) why = nullptr;
      if (why) { say(buf, sizeof buf, o.role, why); return buf; }
    }
  }
  for (size_t i = 0; i < sizeof pins / sizeof pins[0]; i++)
    for (size_t j = i + 1; j < sizeof pins / sizeof pins[0]; j++)
      if (pins[i].pin >= 0 && pins[i].pin == pins[j].pin) {
        snprintf(buf, sizeof buf, "%s and %s: the same GPIO %d", pins[i].role, pins[j].role, pins[i].pin);
        return buf;
      }
  return nullptr;
}

const char* settingsProblem(const Profile& p, const Settings& s, uint8_t target) {
  static char buf[96];
  const char* why = ethPinsProblem(p, s.eth, false, target);
  if (why) return why;
  if (s.radio > RADIO_RUN) return "radio: reset or run";
  if (s.linkLed < -1 || s.linkLed > 48) return "link LED: -1 (none) or a GPIO 0-48";
  if (s.linkLed >= 0) {
    const int8_t e[] = {s.eth.sck, s.eth.miso, s.eth.mosi, s.eth.cs, s.eth.irq, s.eth.rst};
    for (int8_t x : e)
      if (x == s.linkLed) {
        snprintf(buf, sizeof buf, "link LED: GPIO %d is one of the W5500's pins", s.linkLed);
        return buf;
      }
    if (s.linkLed == p.statusLed) return "link LED: that is the status LED's pin";
    if (!isBoardLed(p, s.linkLed)) {
      why = led::pinProblem(s.linkLed, (led::Target)target, -1);
      if (why) { say(buf, sizeof buf, "link LED", why); return buf; }
    }
  }
  return nullptr;
}

}  // namespace board
}  // namespace gw
