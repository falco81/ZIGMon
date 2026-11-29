// ZIGMon ESP32 Gateway - local events: presses and edges a module saw, for the gateway's own rules
// (mod_localrules.cpp). Portable, unit-tested in esp32/tests/test_generic.cpp.
//
// Tiny on purpose. A module that sees something happen (a GPIO button pressed twice, a BLE button,
// the gateway's own button) publishes it; a consumer (the local rules) reads what came since its
// cursor. Nothing is delivered from inside publish(): no callback runs on the publisher's task.
//
//   localevents::publish("gpio.doorbell", "double");
//   ...
//   uint32_t cur = 0;   // the consumer's cursor
//   localevents::Event e;
//   while (localevents::next(&cur, &e)) { ... e.entity, e.kind ... }
//
// kind is a word: a press "single" | "double" | "long" (a button), "press" (a button that tells no
// type), or an edge "on" | "off". The entity is the entity id the press belongs to ("gpio.doorbell",
// "blesense.remote"), or a module-level source ("button" for the gateway's own button).
// Call with the gateway lock held (core_sys.h): the ring is not thread-safe by itself.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace localevents {

static const size_t RING = 16;
static const size_t ENTITY_LEN = 48;
static const size_t KIND_LEN = 12;

struct Event {
  uint32_t seq;               // 1, 2, ... (never 0)
  uint32_t atMs;              // millis() when published
  char entity[ENTITY_LEN];
  char kind[KIND_LEN];
};

// Copies the event into the ring (the oldest goes when it is full). Returns its seq.
uint32_t publish(const char* entity, const char* kind, uint32_t nowMs = 0);
// The next event after *cursor into out, and moves the cursor; false when none is newer. A
// consumer that fell more than RING behind skips to the oldest one kept (*lost, if given, says so).
bool next(uint32_t* cursor, Event* out, bool* lost = nullptr);
uint32_t last();              // the newest seq (0: none yet)
void reset();                 // tests

}  // namespace localevents
}  // namespace gw
