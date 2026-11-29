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
    0,
    true,
    0,
    true,                        // an N16R8: octal PSRAM
    false,
    false,
    nullptr, 0,
    "",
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
    46, true, 2,                 // LED1: active low, status
    45, true,                    // LED2: active low, the Ethernet link
    1, true,                     // the RJ45 LEDs: enabled low
    21, true, 16,                // EFR32 RESET (low = reset), BOOT
    0,
    false,                       // no free GPIO header
    2u * 1024u * 1024u,
    false,                       // quad PSRAM: GPIO 33-37 are free (but not wired out)
    true,
    true,                        // the CLI on USB-C: GPIO 43/44 are the board's I2C
    kSlzbFixed, sizeof kSlzbFixed / sizeof kSlzbFixed[0],
    "SMLIGHT slzb-esphome hw_defs/06xu/r1_73.yaml; ostaninkf/slzb-06mu-bridge main/board.h (read over JTAG)",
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
#else
  return kGeneric;
#endif
}

const Profile& of(uint8_t id) { return id == GW_BOARD_SLZB06MG26U ? kSlzb : kGeneric; }

const Profile* byKey(const char* key) {
  const char* k = normKey(key);
  if (!k) return nullptr;
  if (strcmp(k, kGeneric.key) == 0) return &kGeneric;
  if (strcmp(k, kSlzb.key) == 0) return &kSlzb;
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
  return p.id == GW_BOARD_SLZB06MG26U ? "LED1 (status)" : "Status LED";
}
const char* linkLedName(const Profile& p) {
  if (p.linkLed < 0) return nullptr;
  return p.id == GW_BOARD_SLZB06MG26U ? "LED2 (link)" : "Link LED";
}

bool isBoardLed(const Profile& p, int pin) {
  return pin >= 0 && (pin == p.statusLed || pin == p.linkLed);
}

const char* gpioProblem(const Profile& p, bool pinsSet) {
  if (p.gpioHeader || pinsSet) return nullptr;
  return p.id == GW_BOARD_SLZB06MG26U
             ? "the SLZB-06Mg26U has no free GPIO header: set the pins (to pads you soldered wires to) first"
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
