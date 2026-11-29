// ZIGMon ESP32 Gateway - the pin registry (firmware 1.1.0, PROTOCOL.md 11.4). Portable, unit-tested.
//
// Every module records the GPIOs it drives or reads while it runs (pins::set), so another module
// can refuse a pin that is taken ("GPIO 4 is used by ir (send)"). A module that is off holds no
// pins: its configured pins are checked again when it is switched on. The rules for a GPIO itself
// (flash, PSRAM, USB, console and strapping pins) are the Status LED's (led::pinProblem), with one
// relaxation for receivers: the classic ESP32's input-only GPIO 34-39.
//
// Owners and roles are static strings (a module id, "send", "GDO0", ...). Called with the gateway
// lock held; not thread-safe by itself.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "led_logic.h"

namespace gw {
namespace pins {

static const size_t MAX_CLAIMS = 48;   // (Ethernet) a board claims its own pins too

struct Claim {
  int8_t pin;
  bool input;          // only read (a receiver's data line)
  const char* role;    // "send", "receive", "SCK", ...
  // (1.2.0) a line of a shared bus (SPI SCK/MISO/MOSI): another module may claim the same pin with
  // the same role, also shared (a CC1101 and an nRF24L01+ on one SPI bus, each with its own CSN)
  bool shared = false;
};

// Replaces `owner`'s claims with these (entries with pin < 0 are skipped). False if the registry
// is full (the claims that fit are kept).
bool set(const char* owner, const Claim* claims, size_t n);
void clear(const char* owner);
void reset();                                   // tests: forget everything

// The module that holds `pin`, other than `except` (nullptr: anyone), or nullptr when it is free.
const char* ownerOf(int pin, const char* except, const char** role = nullptr);

// nullptr when `owner` may use `pin` (as an input-only line when `input`), else why, written into
// buf ("GPIO 4 is used by led (second LED)"). -1 (none) is always fine. For target t.
// (1.2.0) busRole: the pin is wanted as that line of a shared bus ("SCK"): fine when every other
// claim of it is that same shared line.
const char* problemFor(int pin, bool input, const char* owner, led::Target t, char* buf, size_t cap,
                       const char* busRole = nullptr);
// The same for the chip this build is for.
const char* problem(int pin, bool input, const char* owner, char* buf, size_t cap, const char* busRole = nullptr);

// The claims, for the web UI: false past the end.
bool at(size_t i, int* pin, const char** owner, const char** role);
size_t count();

// nullptr when no two of pins[0..n) are the same GPIO (-1 entries ignored), else why, naming
// both roles ("SCK and GDO0: the same GPIO 12").
const char* duplicate(const int8_t* pins, const char* const* roles, size_t n, char* buf, size_t cap);

}  // namespace pins
}  // namespace gw
