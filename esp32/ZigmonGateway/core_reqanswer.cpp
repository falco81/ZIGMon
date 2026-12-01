// ZIGMon ESP32 Gateway - ZIGMon's answer to an install request (see core_reqanswer.h).
#include "core_reqanswer.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace reqans {

namespace {

// printable words only: control characters and markup dropped, UTF-8 kept whole (never cut in two)
void words(char* out, size_t cap, const char* in) {
  size_t k = 0;
  for (const unsigned char* p = (const unsigned char*)(in ? in : ""); *p;) {
    unsigned char c = *p;
    size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    bool whole = len > 0;
    for (size_t i = 1; whole && i < len; i++) whole = (p[i] & 0xC0) == 0x80;
    if (!whole) { p++; continue; }                                    // a stray or cut byte: dropped
    if (len == 1 && (c < 0x20 || c == 0x7F || c == '<' || c == '>')) { p++; continue; }
    if (k + len >= cap) break;                                         // never a character cut in two
    for (size_t i = 0; i < len; i++) out[k++] = (char)p[i];
    p += len;
  }
  if (cap) out[k] = 0;
}

bool codeOk(const char* s) {
  if (!s) return true;
  size_t n = strlen(s);
  if (n >= sizeof(Answer::code)) return false;
  for (size_t i = 0; i < n; i++)
    if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_')) return false;
  return true;
}

}  // namespace

void whatOf(char* out, size_t cap, const char* versionOrMode, const char* variant) {
  if (!cap) return;
  if (variant) snprintf(out, cap, "%s:%s", versionOrMode ? versionOrMode : "", variant);
  else snprintf(out, cap, "%s", versionOrMode ? versionOrMode : "");
}

bool parse(Answer* out, const char* state, const char* code, const char* reason, uint32_t forAt, const char* forWhat,
           bool pending) {
  uint8_t st = A_NONE;
  if (!state) return false;
  if (!strcmp(state, "refused")) st = A_REFUSED;
  else if (!strcmp(state, "queued")) st = A_QUEUED;
  else if (!strcmp(state, "sending")) st = A_SENDING;
  else if (!strcmp(state, "failed")) st = A_FAILED;
  else return false;
  if (!forWhat || !*forWhat || strlen(forWhat) >= sizeof out->forWhat || !codeOk(code)) return false;
  Answer a;
  a.state = st;
  a.pending = pending && st == A_REFUSED;
  a.forAt = forAt;
  snprintf(a.forWhat, sizeof a.forWhat, "%s", forWhat);
  snprintf(a.code, sizeof a.code, "%s", code ? code : "");
  words(a.reason, sizeof a.reason, reason);
  *out = a;
  return true;
}

bool matches(const Answer& a, uint32_t reqAt, const char* reqWhat) {
  return a.state != A_NONE && a.forAt == reqAt && reqWhat && !strcmp(a.forWhat, reqWhat);
}

View view(const Answer& a, uint32_t waitedS) {
  switch (a.state) {
    case A_REFUSED: return a.pending ? V_AWAITING_ADMIN : V_REFUSED;
    case A_QUEUED: return V_QUEUED;
    case A_SENDING: return V_SENDING;
    case A_FAILED: return V_FAILED;
    default: return waitedS >= NO_ANSWER_S ? V_NO_ANSWER : V_WAITING;
  }
}

const char* viewName(View v) {
  switch (v) {
    case V_NO_ANSWER: return "no_answer";
    case V_AWAITING_ADMIN: return "awaiting_admin";
    case V_REFUSED: return "refused";
    case V_QUEUED: return "queued";
    case V_SENDING: return "sending";
    case V_FAILED: return "failed";
    default: return "waiting";
  }
}

const char* stateName(uint8_t s) {
  switch (s) {
    case A_REFUSED: return "refused";
    case A_QUEUED: return "queued";
    case A_SENDING: return "sending";
    case A_FAILED: return "failed";
    default: return "";
  }
}

uint32_t keepFor(const Answer& a, uint32_t keepS) {
  return a.state == A_REFUSED && a.pending && KEEP_PENDING_S > keepS ? KEEP_PENDING_S : keepS;
}

}  // namespace reqans
}  // namespace gw
