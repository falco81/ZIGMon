// ZIGMon ESP32 Gateway - events: the seq ring plus long-poll waiters (GET /zigmon/v1/events).
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "esp_http_server.h"

namespace gw {
namespace events {

void begin();
uint32_t seq();

// Emits an event for an entity with its current STATE (serialized now, via the registry).
// what: "state" (changed), "busy" (a job started), "result" (a job ended), "added",
// "removed" (no state). Safe from any task.
void emitEntity(const char* entityId, const char* what, const char* job = "");
// (1.3.0) The same with the keys of `extraJson` (an object, at most 47 bytes) beside the event's own:
// a press of an input button, {"press":"double_press"} (PROTOCOL.md 11.10).
void emitEntityWith(const char* entityId, const char* what, const char* extraJson);

// (1.3.0) A hook that sees every event as it is pushed (the store-and-forward queue, core_datafs.h):
// seq, at, entity, what, job, state JSON, extra JSON. Called with the gateway lock held.
typedef void (*Tap)(uint32_t seq, uint32_t at, const char* entity, const char* what, const char* job,
                    const char* state, const char* extra);
void setTap(Tap t);
// (1.3.0) When ZIGMon last asked for events (monoS(); 0 = never since boot), and up to which seq.
uint32_t lastPollS();
uint32_t lastPollAfter();
// (1.3.0) GET /zigmon/v1/stored counts as ZIGMon being here, as an events poll does.
void touchPoll();
// (1.3.0) Hands each event still in the ring with after < seq < before to fn, oldest first (as the tap
// would have seen it). With the gateway lock held.
void replayAfter(uint32_t after, uint32_t before, Tap fn);

// (1.0.3) An event of the gateway itself: no entity and no state in the answer, `json` (an object)
// under "request" for what "fw_request" (PROTOCOL.md 10.4.11); (1.1.0) any other's keys sit beside
// seq/what/at (ir_received, rf_received: PROTOCOL.md 11.5).
void emitGateway(const char* what, const char* json);

// {"v":1,"boot","seq","events":[{"seq","entity","state","what","job"?,"at"?}],"gap"?:true}
void fill(uint32_t after, JsonObject out);
bool hasAfter(uint32_t after);

// Hands a signed /events request to the waiter task (async request; ESP-IDF >= 5.1).
// It answers as soon as an event after `after` exists, or after waitS seconds.
// Returns false if it could not be parked (the caller answers right away).
bool park(httpd_req_t* req, uint32_t after, uint32_t waitS, const char* nonce);

}  // namespace events
}  // namespace gw
