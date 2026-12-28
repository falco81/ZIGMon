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
};

// (1.14.0) the M5Stack Core2 (v1.0 and v1.1): M5Stack's schematics and M5Unified's board table (M5Unified.cpp,
// board_M5StackCore2; M5GFX's panel and touch for it). Internal I2C: SDA 21, SCL 22 (the power chip, touch FT6336U
// at 0x38, RTC BM8563, IMU MPU6886). The display ILI9342C on SPI: SCLK 18, MOSI 23, MISO 38, CS 5, DC 15. The SD card
// CS 4. The speaker NS4168 on I2S: BCLK 12, LRCK 0, DOUT 2; the microphone SPM1423 (PDM): CLK 0, DATA 34. Touch INT 39.
// The Port A (Grove, red) is the same I2C on GPIO 32 / 33.
const Reserved kCore2Fixed[] = {
    {0, "speaker LRCK / microphone clock"}, {1, "serial console TX"},   {2, "speaker data"},
    {3, "serial console RX"},              {4, "SD card CS"},           {5, "display CS"},
    {12, "speaker bit clock"},             {15, "display D/C"},         {18, "display SPI clock"},
    {21, "internal I2C SDA"},              {22, "internal I2C SCL"},    {23, "display SPI MOSI"},
    {34, "microphone data"},               {38, "display SPI MISO"},    {39, "touch interrupt"},
};

const Profile kCore2 = {
    GW_BOARD_M5CORE2,
    "m5stack-core2",
    "M5Stack Core2",
    false,
    {-1, -1, -1, -1, -1, -1},
    0,
    0,                           // Wi-Fi
    -1,                          // no WS2812
    -1, false, 0,                // no plain status LED on a GPIO (the green one is the power chip's)
    -1, false,
    -1, false,
    -1, true, -1,                // no second radio
    -1,                          // no button on a GPIO: the three touch buttons under the display
    true,                        // Port A (GPIO 32/33) and the M-Bus pins for wires
    8u * 1024u * 1024u,
    false,                       // quad PSRAM on a classic ESP32 (GPIO 16/17 are the PSRAM's)
    false,
    false,                       // the CLI on the USB-UART bridge (UART0)
    -1, 0, "the power chip's green LED is set by silent mode where the chip allows it",
    kCore2Fixed, sizeof kCore2Fixed / sizeof kCore2Fixed[0],
    "M5Stack Core2 schematics (v1.0 AXP192, v1.1 AXP2101); M5Unified/M5GFX board tables",
};

// (Pi) the Raspberry Pi Zero 2 W (BCM2710A1, 512 MB): the Linux build. Its 40-pin header's BCM numbers; the ACT LED
// is the kernel's (/sys/class/leds/ACT), not a GPIO. Pinout: raspberrypi.com, the Zero 2 W product brief.
// I2C (GPIO 2/3) is the I2C module's when it is on (its own claim), not held here.
const Reserved kPiFixed[] = {
    {14, "UART TX (header pin 8)"}, {15, "UART RX (header pin 10)"},
};

const Profile kPi = {
    GW_BOARD_RPIZERO2W,
    "rpi-zero2w",
    "Raspberry Pi Zero 2 W",
    false,
    {-1, -1, -1, -1, -1, -1},
    0,
    0,                           // Wi-Fi
    -1,                          // no WS2812
#if GW_IS_LINUX
    GW_PI_ACT_LED, false, 2,     // the green ACT LED: the status (led::M2_STATUS), identify; dark in silent mode
#else
    -1, false, 0,
#endif
    -1, false,
    -1, false,
    -1, true, -1,                // no second radio
    -1,                          // no button
    true,                        // the 40-pin header
    0,                           // 512 MB of RAM, no PSRAM to speak of
    false,
    false,
    false,
    -1, 0, "the power LED (not on the Zero 2 W: it has only ACT)",
    kPiFixed, sizeof kPiFixed / sizeof kPiFixed[0],
    "Raspberry Pi Zero 2 W product brief and pinout (raspberrypi.com)",
};

// (Pico) the Raspberry Pi Pico 2 W (RP2350A, 520 KB SRAM, 4 MB flash, CYW43439 Wi-Fi + Bluetooth 5.2). Its GPIO numbers;
// the onboard LED is the Wi-Fi chip's WL_GPIO0 (GW_PICO_LED), not a GPIO. GPIO 23-25 and 29 are the CYW43439's SPI
// (WL_ON, data, CS, clock) and the VSYS sense: not on the header. The BOOTSEL button is the flash chip's CS (read
// through the bootrom, not a GPIO). Pinout: raspberrypi.com, the Pico 2 W datasheet.
const Reserved kPicoFixed[] = {
    {23, "CYW43439 power (WL_ON)"}, {24, "CYW43439 SPI data"}, {25, "CYW43439 SPI chip select"},
    {29, "CYW43439 SPI clock / VSYS sense"},
};

const Profile kPico = {
    GW_BOARD_PICO2W,
    "rpi-pico2w",
    "Raspberry Pi Pico 2 W",
    false,
    {-1, -1, -1, -1, -1, -1},
    0,
    0,                           // Wi-Fi
    -1,                          // no WS2812
#if GW_IS_PICO
    GW_PICO_LED, false, 2,       // the green onboard LED (CYW43439 WL_GPIO0): the status, identify; dark in silent mode
#else
    -1, false, 0,
#endif
    -1, false,
    -1, false,
    -1, true, -1,                // no second radio
    -1,                          // BOOTSEL is not a GPIO
    true,                        // the 40-pin edge (GPIO 0-22, 26-28)
    0,                           // no PSRAM
    false,
    false,
    true,                        // the CLI on the RP2350's USB (CDC)
    -1, 0, "none (the Pico 2 W has only the green LED)",
    kPicoFixed, sizeof kPicoFixed / sizeof kPicoFixed[0],
    "Raspberry Pi Pico 2 W datasheet and pinout (raspberrypi.com)",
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

// (Pico) what the Raspberry Pi Pico 2 W cannot run (esp32/README.md section 31)
static const Unavailable kPicoMissing[] = {
    {"wifisniff", "Wi-Fi sniffer", "the CYW43439's Wi-Fi firmware on the Pico 2 W has no monitor (promiscuous) mode"},
    {"ir", "Infrared", "IRremoteESP8266 drives the ESP32's RMT peripheral; the RP2350 has none (not ported)"},
    {"rf433", "433 MHz", "rc-switch and the CC1101 driver are built for the ESP32 here; not ported to the RP2350"},
    {"lightremote", "Light remotes", "BLE advertising and the nRF24 are not in the Pico build (BTstack has no NimBLE server)"},
    {"blehid", "Bluetooth remote", "the BLE GATT server (HID over GATT) is NimBLE's; BTstack's is not wired in the Pico build"},
    {"efr32radio", "Second radio", "the Pico 2 W has no EFR32 or CC2652 radio chip"},
    {"screen", "Screen", "the Pico 2 W has no display or touch panel"},
    {"deck", "Deck", "the Pico 2 W has no display or touch panel"},
};

const Unavailable* unavailable(const Profile& p, size_t* n) {
  if (isPico(p)) {
    *n = sizeof kPicoMissing / sizeof kPicoMissing[0];
    return kPicoMissing;
  }
  *n = 0;
  return nullptr;
}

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
#elif GW_BOARD == GW_BOARD_M5CORE2
  return kCore2;
#elif GW_BOARD == GW_BOARD_RPIZERO2W
  return kPi;
#elif GW_BOARD == GW_BOARD_PICO2W
  return kPico;
#else
  return kGeneric;
#endif
}

const Profile& of(uint8_t id) {
  return id == GW_BOARD_SLZB06MG26U ? kSlzb : id == GW_BOARD_SLZB06U ? kSlzbU : id == GW_BOARD_WS_C5KIT ? kWsC5
         : id == GW_BOARD_M5CORE2 ? kCore2 : id == GW_BOARD_RPIZERO2W ? kPi
         : id == GW_BOARD_PICO2W ? kPico : kGeneric;
}

const Profile* byKey(const char* key) {
  const char* k = normKey(key);
  if (!k) return nullptr;
  if (strcmp(k, kGeneric.key) == 0) return &kGeneric;
  if (strcmp(k, kSlzb.key) == 0) return &kSlzb;
  if (strcmp(k, kSlzbU.key) == 0) return &kSlzbU;
  if (strcmp(k, kWsC5.key) == 0) return &kWsC5;
  if (strcmp(k, kCore2.key) == 0) return &kCore2;
  if (strcmp(k, kPi.key) == 0) return &kPi;
  if (strcmp(k, kPico.key) == 0) return &kPico;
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
  return pin >= 0 && (pin == p.statusLed || pin == p.linkLed);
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
