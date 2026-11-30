// ZIGMon ESP32 Gateway - fallback rules from ZIGMon (PROTOCOL.md 20). The logic is fallback_logic.h.
//
// ZIGMon pushes them (signed, POST /zigmon/v1/fallback-rules) when its per-gateway setting "Fallback rules from
// ZIGMon" is on (off by default); an empty set takes them back. They are kept in NVS namespace zgw_fb (one blob,
// never in a configuration backup) and run only while ZIGMon is offline (no signed request for grace_s). Kept apart
// from the user's own local rules (mod_localrules), which they never touch; the web UI shows them read-only.
//
// Cost while ZIGMon is online: loop() checks one counter twice a second; nothing else runs. During an outage: the
// presses at once, the readings of "cond" rules once a second, a Shelly plug's request on the network worker
// (3 s to connect, 3 s for the answer), never in the loop.
#pragma once

#include <ArduinoJson.h>

#include "core_https.h"

namespace gw {
namespace fallback {

void begin();   // in setup(), after the modules (it subscribes to the local events)
void loop();    // from loop(); takes the gateway lock itself, only when there is something to do

// POST /zigmon/v1/fallback-rules: the raw body, parsed and stored outside the lock; takes the lock to swap.
void push(const uint8_t* body, size_t len, https::Response& r);
// GET /zigmon/v1/fallback-rules?after=<seq>: the set's hash and count, active or not, what they did. With the lock.
void get(uint32_t after, https::Response& r);
// hello: "fallback": 1, "fallback_hash", "fallback_seq". With the lock.
void hello(JsonObject d);
// The web UI (the Local rules page, read-only): the rules as sentences' parts, active, when received, the log.
void json(JsonObject o);
// Unpaired: ZIGMon's set goes (RAM and NVS).
void forget();

}  // namespace fallback
}  // namespace gw
