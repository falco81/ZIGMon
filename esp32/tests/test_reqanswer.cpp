// ZIGMon ESP32 Gateway - native tests of ZIGMon's answer to an install request asked on the gateway's page
// (core_reqanswer: PROTOCOL.md 10.2 / 14.7 / 14.8 "request_answer"): what the page's banner shows - waiting, ZIGMon has
// not answered (an older ZIGMon, or offline), refused with its reason, waiting for an administrator in ZIGMon, queued,
// sending, failed - an answer only for the request it names, the words cleaned, how long a request is kept.
#include <stdio.h>
#include <string.h>

#include "../ZigmonGateway/core_reqanswer.h"

using namespace gw::reqans;

static int g_fail = 0, g_ok = 0;
#define CHECK(c)                                                         \
  do {                                                                   \
    if (c) g_ok++;                                                       \
    else {                                                               \
      g_fail++;                                                          \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);       \
    }                                                                    \
  } while (0)

static void testWhat() {
  char w[48];
  whatOf(w, sizeof w, "1.3.2");
  CHECK(!strcmp(w, "1.3.2"));
  whatOf(w, sizeof w, "zigbee_router", "64children");
  CHECK(!strcmp(w, "zigbee_router:64children"));
  whatOf(w, sizeof w, "zigbee_router", "");   // the standard build
  CHECK(!strcmp(w, "zigbee_router:"));
}

static void testParse() {
  Answer a;
  // every state; anything else refused, the answer then untouched
  CHECK(parse(&a, "refused", "not_allowed", "ZIGMon ignores install requests from gateways", 1700000000, "zigbee_router:64children", true));
  CHECK(a.state == A_REFUSED && a.pending && a.forAt == 1700000000 && !strcmp(a.code, "not_allowed"));
  CHECK(parse(&a, "queued", nullptr, nullptr, 5, "1.3.2", true) && a.state == A_QUEUED && !a.pending);   // pending: refusals only
  CHECK(parse(&a, "sending", "", "", 5, "1.3.2", false) && a.state == A_SENDING);
  CHECK(parse(&a, "failed", "error", "it refused to begin", 5, "1.3.2", false) && a.state == A_FAILED);
  Answer b = a;
  CHECK(!parse(&b, "accepted", "", "", 5, "1.3.2", false));
  CHECK(!parse(&b, nullptr, "", "", 5, "1.3.2", false));
  CHECK(!parse(&b, "refused", "Not Allowed", "", 5, "1.3.2", false));       // a code: [a-z0-9_]
  CHECK(!parse(&b, "refused", "a_code_far_too_long_for_it", "", 5, "1.3.2", false));
  CHECK(!parse(&b, "refused", "busy", "", 5, "", false));                    // names no request
  CHECK(b.state == A_FAILED && !strcmp(b.reason, "it refused to begin"));    // untouched
  // the reason in words: no markup, no control characters; UTF-8 kept whole, never cut in two
  CHECK(parse(&a, "refused", "busy", "<b>Zigmon\x01SLZB-GW</b> is being updated \xe2\x80\x94 later", 5, "1.3.2", false));
  CHECK(!strcmp(a.reason, "bZigmonSLZB-GW/b is being updated \xe2\x80\x94 later"));
  char longr[400];
  memset(longr, 'x', sizeof longr);
  memcpy(longr + 157, "\xe2\x80\x94", 3);    // a dash across the end of the room
  longr[399] = 0;
  CHECK(parse(&a, "failed", "", longr, 5, "1.3.2", false));
  CHECK(strlen(a.reason) == 157 && a.reason[156] == 'x');
  CHECK(parse(&a, "failed", "", "cut \xe2\x80", 5, "1.3.2", false) && !strcmp(a.reason, "cut "));
}

static void testMatches() {
  Answer a;
  CHECK(!matches(a, 0, "1.3.2"));            // none
  CHECK(parse(&a, "refused", "not_allowed", "", 1700000000, "zigbee_router:64children", true));
  CHECK(matches(a, 1700000000, "zigbee_router:64children"));
  CHECK(!matches(a, 1700000001, "zigbee_router:64children"));   // asked again: a new request
  CHECK(!matches(a, 1700000000, "zigbee_router:"));             // the standard build is another request
  CHECK(!matches(a, 1700000000, nullptr));
}

static void testView() {
  Answer none;
  // no answer yet: waiting, and after two minutes "ZIGMon has not answered" (an older ZIGMon, or offline)
  CHECK(view(none, 0) == V_WAITING && view(none, NO_ANSWER_S - 1) == V_WAITING);
  CHECK(view(none, NO_ANSWER_S) == V_NO_ANSWER && view(none, 3600) == V_NO_ANSWER);
  CHECK(!strcmp(viewName(view(none, 0)), "waiting") && !strcmp(viewName(view(none, 600)), "no_answer"));
  Answer a;
  // refused because install requests are not allowed: waiting for an administrator in ZIGMon (Send now there)
  CHECK(parse(&a, "refused", "not_allowed", "ZIGMon ignores install requests from gateways", 9, "1.3.2", true));
  CHECK(view(a, 0) == V_AWAITING_ADMIN && view(a, 99999) == V_AWAITING_ADMIN && !strcmp(viewName(view(a, 0)), "awaiting_admin"));
  CHECK(parse(&a, "refused", "not_in_repository", "not in ZIGMon's repository for this board", 9, "1.3.2", false));
  CHECK(view(a, 0) == V_REFUSED && !strcmp(viewName(V_REFUSED), "refused"));
  CHECK(parse(&a, "queued", "", "", 9, "1.3.2", false) && view(a, 999) == V_QUEUED && !strcmp(viewName(V_QUEUED), "queued"));
  CHECK(parse(&a, "sending", "", "", 9, "1.3.2", false) && view(a, 999) == V_SENDING && !strcmp(viewName(V_SENDING), "sending"));
  CHECK(parse(&a, "failed", "error", "x", 9, "1.3.2", false) && view(a, 0) == V_FAILED && !strcmp(viewName(V_FAILED), "failed"));
  CHECK(!strcmp(stateName(A_REFUSED), "refused") && !strcmp(stateName(A_SENDING), "sending") && !strcmp(stateName(A_NONE), ""));
}

static void testKeep() {
  Answer a;
  CHECK(keepFor(a, 1800) == 1800);                          // no answer: as before (30 min)
  CHECK(parse(&a, "refused", "not_allowed", "", 9, "1.3.2", true));
  CHECK(keepFor(a, 1800) == KEEP_PENDING_S && KEEP_PENDING_S == 24 * 3600);   // an administrator may still send it
  CHECK(parse(&a, "refused", "ignored", "", 9, "1.3.2", false) && keepFor(a, 1800) == 1800);
  CHECK(parse(&a, "sending", "", "", 9, "1.3.2", false) && keepFor(a, 1800) == 1800);
}

int main() {
  testWhat();
  testParse();
  testMatches();
  testView();
  testKeep();
  printf("reqanswer: %d checks, %d failed\n", g_ok + g_fail, g_fail);
  return g_fail ? 1 : 0;
}
