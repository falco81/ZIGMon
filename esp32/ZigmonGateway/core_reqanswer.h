// ZIGMon ESP32 Gateway - ZIGMon's answer to an install request asked on the gateway's own page (PROTOCOL.md 10.2,
// 14.7, 14.8: "request_answer"), portable and unit-tested natively (tests/test_reqanswer.cpp).
//
// The gateway asks ZIGMon for an image (Install / Install… / Switch… under "From ZIGMon"); ZIGMon answers in the offer
// it pushes anyway (POST /firmware/offer, /radio-firmware/offer: "request_answer", "mode_request_answer") - refused
// with a reason (install requests from gateways not allowed: waiting for an administrator there; not in its repository;
// another image now; busy), queued, sending, or failed. An older ZIGMon never answers: after NO_ANSWER_S the page says
// so instead of waiting forever. An answer counts only for the request it names (its "at" and what was asked).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace reqans {

static const uint32_t NO_ANSWER_S = 120;               // no word from ZIGMon this long: "ZIGMon has not answered"
static const uint32_t KEEP_PENDING_S = 24 * 3600;      // a request waiting for an administrator in ZIGMon is kept this long

enum State : uint8_t { A_NONE = 0, A_REFUSED, A_QUEUED, A_SENDING, A_FAILED };

struct Answer {
  uint8_t state = A_NONE;
  bool pending = false;       // refused for now, but kept in ZIGMon for an administrator's "Send now"
  uint32_t forAt = 0;         // the request it answers: its "at" ...
  char forWhat[48] = {0};     // ... and what was asked ("1.3.2", "zigbee_router:64children")
  char code[24] = {0};        // not_allowed, ignored, not_in_repository, another_image, busy, error, ...
  char reason[160] = {0};     // in words, printable (no markup)
};

// What a request asked, as an answer names it: a version, or "mode:variant" ("zigbee_router:" for the standard build).
void whatOf(char* out, size_t cap, const char* versionOrMode, const char* variant = nullptr);

// ZIGMon's answer in fields (already taken out of the offer's JSON). False (out untouched): not a valid answer.
bool parse(Answer* out, const char* state, const char* code, const char* reason, uint32_t forAt, const char* forWhat,
           bool pending);

// Whether the answer is for this request (the same "at" and what was asked).
bool matches(const Answer& a, uint32_t reqAt, const char* reqWhat);

// What the page shows for a request: its answer (matching, else A_NONE) and how long it has waited.
enum View : uint8_t { V_WAITING = 0, V_NO_ANSWER, V_AWAITING_ADMIN, V_REFUSED, V_QUEUED, V_SENDING, V_FAILED };
View view(const Answer& a, uint32_t waitedS);
const char* viewName(View v);
const char* stateName(uint8_t s);

// How long a request is kept: KEEP_PENDING_S while an administrator may still approve it in ZIGMon, else keepS.
uint32_t keepFor(const Answer& a, uint32_t keepS);

// ZIGMon's answer object of an offer ({"at","version"|"mode"+"variant","state","code"?,"reason"?,"pending"?}) for the request
// asked of what reqWhat says (whatOf), at reqAt: taken into *out only when it is valid and names exactly that request.
// (A template over ArduinoJson's JsonObjectConst: the logic above stays portable.)
template <class J>
bool fromJson(Answer* out, J o, uint32_t reqAt, const char* reqWhat) {
  if (o.isNull() || !o["at"].template is<uint32_t>()) return false;
  char what[48];
  if (o["mode"].template is<const char*>()) whatOf(what, sizeof what, o["mode"].template as<const char*>(), o["variant"] | "");
  else if (o["version"].template is<const char*>()) whatOf(what, sizeof what, o["version"].template as<const char*>());
  else return false;
  Answer a;
  if (!parse(&a, o["state"] | (const char*)nullptr, o["code"] | (const char*)nullptr, o["reason"] | "", o["at"].template as<uint32_t>(),
             what, o["pending"] | false))
    return false;
  if (!matches(a, reqAt, reqWhat)) return false;
  *out = a;
  return true;
}

// The request's "answer", "view" and "waited_s" in GET /firmware, /radio-firmware and the pages' fw calls.
template <class J>
void toJson(J r, const Answer& a, uint32_t waitedS) {
  if (a.state != A_NONE) {
    r["answer"]["state"] = stateName(a.state);
    r["answer"]["code"] = a.code;
    r["answer"]["reason"] = a.reason;
    r["answer"]["pending"] = a.pending;
  } else {
    r["answer"] = nullptr;
  }
  r["view"] = viewName(view(a, waitedS));
  r["waited_s"] = waitedS;
}

}  // namespace reqans
}  // namespace gw
