// ZIGMon ESP32 Gateway - what the lock modules (Yeelock, Tuya locks) share about their items: a lock's own on/off
// switch (PROTOCOL.md 5.4) and the Yeelock key file's records. Portable: no Arduino, no JSON (lock_item_json.h has
// the schema and the JSON side), so tests/test_main.cpp checks it natively.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace lockitem {

// The entity event a saved item gives (core_events.h), or nullptr for none:
//   a new lock: "added" - unless it is added switched off (then ZIGMon never hears of it);
//   an edit: switched off now "removed", switched on again "added", still off nothing, else "state".
const char* savedEvent(bool editing, bool wasOff, bool nowOff);

// One lock of a Yeelock key file (zigmon-yeelock-keys.json, tools/yeelock_key_dump.py): its name (may be empty or
// null: at most 40 clean characters), serial number (EL_ dropped; 4-20 letters and digits) and sign key (hex, 8-32
// bytes, at most 100 characters as typed). False with `why` (never the key) when any of them is not right.
bool yeelockKey(const char* name, const char* sn, const char* key, char* nameOut, size_t nameCap, char* snOut,
                size_t snCap, uint8_t* keyOut, uint8_t* keyLen, char* why, size_t whyCap);

}  // namespace lockitem
}  // namespace gw
