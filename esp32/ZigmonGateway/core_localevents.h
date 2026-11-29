// ZIGMon ESP32 Gateway - local events (1.3.0): what happens on the gateway itself, for code on the
// gateway that wants to react to it without going through ZIGMon (the local rules, a module).
//
// Sources today: the board's button (mod_button: "press", "double_press", "long_press", ...), BLE
// buttons and dimmers (blesense: a Shelly BLU Button's presses), BLE binary sensors (blesense: motion,
// window, ... "on"/"off") and the gateway's own state changes later on. Each event names its entity
// (the ZIGMon entity id, "button.boot", "blesense.hall_button"), a kind and a word.
//
//   localevents::subscribe(fn, ctx)   at most MAX_SUBSCRIBERS; fn runs on the publisher's task WITH
//                                     the gateway lock held: keep it short, hand slow work to a job
//   localevents::publish(e)           from a module, with the gateway lock held
//
// Nothing is queued or kept: a subscriber that is not there misses it. Portable (no Arduino):
// unit-tested in esp32/tests/test_main.cpp.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace localevents {

enum Kind : uint8_t {
  K_PRESS = 1,      // a button: word = "press", "double_press", "triple_press", "long_press", "hold_press", ...
  K_BINARY = 2,     // a binary sensor changed: word = "on" | "off"
  K_DIMMER = 3,     // a dimmer turned: word = "rotate_left" | "rotate_right", value = steps
  K_COMMAND = 4,    // a remote's command: word = "on", "off", "toggle", "step_up", "step_down"
  K_STATE = 5,      // any other entity state change worth a rule: word = the new value as text
};
const char* kindName(uint8_t k);   // "press", "binary", "dimmer", "command", "state"

struct Event {
  const char* entity;   // "button.boot", "blesense.hall_button2"
  uint8_t kind;         // Kind
  const char* word;     // see Kind
  int32_t value;        // a count (presses, steps), else 0
  uint32_t at;          // Unix s (0: the clock is not set)
};

typedef void (*Fn)(const Event& e, void* ctx);
static const size_t MAX_SUBSCRIBERS = 6;

bool subscribe(Fn fn, void* ctx);    // false when full (or fn is already there)
void unsubscribe(Fn fn, void* ctx);
size_t publish(const Event& e);      // returns how many subscribers got it
size_t subscribers();
uint32_t published();                // since boot

}  // namespace localevents
}  // namespace gw
