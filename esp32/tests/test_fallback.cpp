// Native unit tests of the fallback rules from ZIGMon (PROTOCOL.md 20, fallback_logic.h): the rule check, the
// stored set (round trip, a damaged blob refused, the size bound), when they run (offline with the grace, never
// unpaired), the hand-over (ZIGMon back: everything waiting dropped), presses, readings as ZIGMon compares them,
// "then wait" (delayed, called off when the reading stops being true, restarted by a fresh trip), the cooldown
// (now, and at the moment a waiting action acts), the Shelly requests (Gen2 RPC, Gen1 relay), what they did (the log
// for ZIGMon), and that the set is never in a configuration backup. Run with esp32/tests/run.sh.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "../ZigmonGateway/backup_logic.h"
#include "../ZigmonGateway/fallback_logic.h"

using namespace gw;
using namespace gw::fallback;

static int g_fail = 0, g_pass = 0;

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (cond) g_pass++;                                                      \
    else { g_fail++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

#define CHECK_STR(a, b)                                                                   \
  do {                                                                                    \
    std::string _a = (a), _b = (b);                                                       \
    if (_a == _b) g_pass++;                                                               \
    else { g_fail++; printf("  FAIL %s:%d: %s\n    got  %s\n    want %s\n", __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); } \
  } while (0)

static Rule pressRule(const char* id, const char* src, const char* word, const char* target) {
  Rule r;
  defaults(&r);
  snprintf(r.id, sizeof r.id, "%s", id);
  snprintf(r.name, sizeof r.name, "Rule %s", id);
  r.trig = TR_PRESS;
  snprintf(r.source, sizeof r.source, "%s", src);
  snprintf(r.word, sizeof r.word, "%s", word);
  r.verb = DO_TOGGLE;
  snprintf(r.target, sizeof r.target, "%s", target);
  return r;
}

static Rule condRule(const char* id, const char* src, const char* attr, uint8_t op, float v, uint8_t verb) {
  Rule r;
  defaults(&r);
  snprintf(r.id, sizeof r.id, "%s", id);
  r.trig = TR_COND;
  snprintf(r.source, sizeof r.source, "%s", src);
  snprintf(r.attr, sizeof r.attr, "%s", attr);
  r.op = op;
  r.value = v;
  r.verb = verb;
  snprintf(r.target, sizeof r.target, "gpio.relay");
  return r;
}

static Rule shelly(const char* host, uint8_t ch, uint8_t gen) {
  Rule r = pressRule("b_shelly", "button.boot", "press", "");
  r.tkind = TK_SHELLY;
  r.target[0] = 0;
  snprintf(r.host, sizeof r.host, "%s", host);
  r.ch = ch;
  r.gen = gen;
  return r;
}

static void testCheck() {
  printf("the rule check\n");
  Rule r = pressRule("b_1a2b", "blesense.hall_button", "double_press", "gpio.relay");
  CHECK(check(r) == nullptr);
  Rule x = r;
  x.id[0] = 0;
  CHECK(check(x) != nullptr);
  x = r;
  snprintf(x.source, sizeof x.source, "zb:0x00158d0001:state");   // a Zigbee device of ZIGMon's: not here
  CHECK(check(x) != nullptr);
  x = r;
  snprintf(x.target, sizeof x.target, "yeelock.front");           // never a lock from a fallback rule
  CHECK(check(x) != nullptr);
  x = r;
  x.waitS = 30;                                                   // a press has no "then wait" in ZIGMon
  CHECK(check(x) != nullptr);
  x = condRule("r_1", "i2c.room", "temperature", OP_GE, 25, DO_ON);
  x.waitS = 86400;
  CHECK(check(x) == nullptr);
  x.waitS = 86401;
  CHECK(check(x) != nullptr);
  x = condRule("r_1", "i2c.room", "temperature", 9, 25, DO_ON);
  CHECK(check(x) != nullptr);
  x = condRule("r_1", "i2c.room", "temperature", OP_GE, NAN, DO_ON);
  CHECK(check(x) != nullptr);
  CHECK(check(shelly("192.168.1.50", 0, 2)) == nullptr);
  CHECK(check(shelly("plug-a.local:8080", 1, 1)) == nullptr);
  CHECK(check(shelly("http://192.168.1.50", 0, 2)) != nullptr);
  CHECK(check(shelly("admin:pw@192.168.1.50", 0, 2)) != nullptr);
  CHECK(check(shelly("192.168.1.50/rpc", 0, 2)) != nullptr);
  CHECK(check(shelly("192.168.1.50:0", 0, 2)) != nullptr);
  CHECK(check(shelly("192.168.1.50:70000", 0, 2)) != nullptr);
  CHECK(check(shelly("192.168.1.50", 8, 2)) != nullptr);
  CHECK(check(shelly("192.168.1.50", 0, 3)) != nullptr);
  CHECK(parseOp(">=") == OP_GE && parseOp("!=") == OP_NE && parseOp("=>") < 0);
  CHECK(parseVerb("toggle") == DO_TOGGLE && parseVerb("pulse") < 0);
}

static void testCompare() {
  printf("readings compared as ZIGMon compares them\n");
  CHECK(holds(OP_GE, 25.0f, 25.0f));
  CHECK(!holds(OP_GT, 25.0f, 25.0f));
  CHECK(holds(OP_LE, 0, 0) && holds(OP_LT, -1, 0) && !holds(OP_LT, 0, 0));
  CHECK(holds(OP_EQ, 1, 1) && !holds(OP_EQ, 1, 0) && holds(OP_NE, 1, 0));
  CHECK(!holds(OP_GE, NAN, 0));
  CHECK(!holds(N_OPS, 1, 0));                       // a comparison nobody knows is true of nothing
  float v = -1;
  CHECK(numericText("on", &v) && v == 1);
  CHECK(numericText("Open", &v) && v == 1);
  CHECK(numericText("occupied", &v) && v == 1);
  CHECK(numericText("closed", &v) && v == 0);
  CHECK(numericText("CLEAR", &v) && v == 0);
  CHECK(numericText("21.5", &v) && fabsf(v - 21.5f) < 1e-6f);
  CHECK(!numericText("unlocked", &v));             // as ZIGMon's numeric(): a word it does not know is no number
  CHECK(!numericText("", &v) && !numericText("12abc", &v) && !numericText("nan", &v));
  CHECK(pressMatches("", "double_press") && pressMatches("press", "press"));
  CHECK(!pressMatches("long_press", "hold_press"));   // exactly the word ZIGMon's binding names
  CHECK(!pressMatches("", ""));
}

static void testOffline() {
  printf("when they run: ZIGMon offline for the grace\n");
  CHECK(!offline(true, 0, 1000, 60));
  CHECK(!offline(true, 59, 1000, 60));
  CHECK(offline(true, 60, 1000, 60));
  CHECK(offline(true, 0xFFFFFFFFu, 61, 60));        // nothing from ZIGMon since the boot: the uptime counts
  CHECK(!offline(true, 0xFFFFFFFFu, 30, 60));
  CHECK(!offline(false, 0xFFFFFFFFu, 100000, 60));  // unpaired: no ZIGMon to stand in for
}

static void testEngine() {
  printf("the engine: press, hand-over\n");
  Engine e;
  Rule r = pressRule("b_1", "blesense.hall_button", "press", "gpio.relay");
  uint32_t t = 1000;
  CHECK(!e.active());
  CHECK(!e.press(r, 0, "blesense.hall_button", "press", t));   // ZIGMon online: nothing at all
  CHECK(!e.setActive(true));
  CHECK(e.press(r, 0, "blesense.hall_button", "press", t));
  CHECK(!e.press(r, 0, "blesense.hall_button", "double_press", t));
  CHECK(!e.press(r, 0, "blesense.other", "press", t));
  e.acted(0, t);
  CHECK(e.press(r, 0, "blesense.hall_button", "press", t + 100));   // no cooldown: every press
  r.cooldownS = 5;
  CHECK(!e.press(r, 0, "blesense.hall_button", "press", t + 4999));
  CHECK(e.press(r, 0, "blesense.hall_button", "press", t + 5000));
  // ZIGMon is back: stopped at once
  CHECK(e.setActive(false));
  CHECK(!e.setActive(false));
  CHECK(!e.press(r, 0, "blesense.hall_button", "press", t + 60000));
}

static void testReadings() {
  printf("the engine: readings, edges, priming\n");
  Engine e;
  e.setActive(true);
  Rule r = condRule("r_hot", "i2c.room", "temperature", OP_GE, 25, DO_ON);
  uint32_t t = 0;
  CHECK(!e.reading(r, 0, true, 26, t));       // the first value seen primes: already true is no change
  CHECK(!e.reading(r, 0, true, 27, t));
  CHECK(!e.reading(r, 0, true, 24, t));
  CHECK(e.reading(r, 0, true, 25, t));        // becomes true: >= as ZIGMon's
  e.acted(0, t);
  CHECK(!e.reading(r, 0, true, 26, t));       // still true: fired once
  CHECK(!e.reading(r, 0, false, 0, t));       // no reading: nothing
  CHECK(!e.reading(r, 0, true, 20, t));
  CHECK(e.reading(r, 0, true, 30, t));
  // a bool as 1 / 0: "door == 0"
  Rule d = condRule("r_door", "gpio.door", "", OP_EQ, 0, DO_OFF);
  CHECK(!e.reading(d, 1, true, 1, t));
  CHECK(e.reading(d, 1, true, 0, t));
  // a new outage primes again
  e.setActive(false);
  e.setActive(true);
  CHECK(!e.reading(r, 0, true, 30, t));
}

static void testWait() {
  printf("the engine: then wait, called off, restarted, the cooldown when it acts, the hand-over\n");
  Engine e;
  e.setActive(true);
  Rule r = condRule("r_pir", "blesense.hall_motion", "", OP_EQ, 0, DO_OFF);   // motion stops -> off in 60 s
  r.waitS = 60;
  uint32_t t = 10000;
  e.reading(r, 0, true, 1, t);                // primes
  CHECK(!e.reading(r, 0, true, 0, t));        // armed, not now
  CHECK(e.pending() == 1);
  CHECK(!e.due(r, 0, t + 59999));
  CHECK(e.due(r, 0, t + 60000));
  e.acted(0, t + 60000);
  CHECK(e.pending() == 0);
  // somebody moves again while it waits: called off
  CHECK(!e.reading(r, 0, true, 1, t + 70000));
  CHECK(!e.reading(r, 0, true, 0, t + 71000));
  CHECK(e.pending() == 1);
  CHECK(!e.reading(r, 0, true, 1, t + 80000));
  CHECK(e.pending() == 0);
  CHECK(!e.due(r, 0, t + 200000));
  // a fresh trip counts again from itself
  CHECK(!e.reading(r, 0, true, 0, t + 90000));
  CHECK(!e.reading(r, 0, true, 1, t + 91000));
  CHECK(!e.reading(r, 0, true, 0, t + 100000));
  CHECK(!e.due(r, 0, t + 150000 + 9999));
  CHECK(e.due(r, 0, t + 160000));
  e.acted(0, t + 160000);
  // the cooldown holds a waiting action back when it acts
  r.cooldownS = 300;
  CHECK(!e.reading(r, 0, true, 1, t + 161000));
  CHECK(!e.reading(r, 0, true, 0, t + 162000));
  CHECK(!e.due(r, 0, t + 222000));           // 62 s after the last action: inside 300 s
  CHECK(e.pending() == 0);
  // the hand-over: ZIGMon is back while one waits - dropped, and it does not act after another outage begins
  r.cooldownS = 0;
  CHECK(!e.reading(r, 0, true, 1, t + 300000));
  CHECK(!e.reading(r, 0, true, 0, t + 301000));
  CHECK(e.pending() == 1);
  CHECK(e.setActive(false));
  CHECK(e.pending() == 0);
  CHECK(!e.due(r, 0, t + 400000));
  e.setActive(true);
  CHECK(!e.due(r, 0, t + 400000));
  // wrap-around of millis()
  Engine w;
  w.setActive(true);
  uint32_t near = 0xFFFFFFFFu - 1000;
  w.reading(r, 0, true, 1, near);
  w.reading(r, 0, true, 0, near);
  CHECK(!w.due(r, 0, near + 500));
  CHECK(w.due(r, 0, near + 60000));
}

static void testShelly() {
  printf("the Shelly requests\n");
  char out[256];
  Rule g2 = shelly("192.168.1.50", 0, 2);
  CHECK(shellyPath(g2, DO_ON, out, sizeof out) > 0);
  CHECK_STR(out, "/rpc/Switch.Set?id=0&on=true");
  shellyPath(g2, DO_OFF, out, sizeof out);
  CHECK_STR(out, "/rpc/Switch.Set?id=0&on=false");
  shellyPath(g2, DO_TOGGLE, out, sizeof out);
  CHECK_STR(out, "/rpc/Switch.Toggle?id=0");
  Rule g1 = shelly("plug-b.local:8080", 1, 1);
  shellyPath(g1, DO_ON, out, sizeof out);
  CHECK_STR(out, "/relay/1?turn=on");
  shellyPath(g1, DO_TOGGLE, out, sizeof out);
  CHECK_STR(out, "/relay/1?turn=toggle");
  CHECK(shellyRequest(g2, DO_ON, out, sizeof out) > 0);
  CHECK_STR(out, "GET /rpc/Switch.Set?id=0&on=true HTTP/1.0\r\nHost: 192.168.1.50\r\nUser-Agent: ZIGMon-Gateway\r\nConnection: close\r\n\r\n");
  CHECK(shellyRequest(g1, DO_OFF, out, sizeof out) > 0);
  CHECK_STR(out, "GET /relay/1?turn=off HTTP/1.0\r\nHost: plug-b.local:8080\r\nUser-Agent: ZIGMon-Gateway\r\nConnection: close\r\n\r\n");
  CHECK(shellyRequest(g2, DO_ON, out, 20) == 0);   // does not fit: nothing half-written
  CHECK(out[0] == 0);
  Rule bad = shelly("192.168.1.50\r\nX: y", 0, 2);
  CHECK(shellyRequest(bad, DO_ON, out, sizeof out) == 0);
  Rule ent = pressRule("b_1", "button.boot", "press", "gpio.relay");
  CHECK(shellyPath(ent, DO_ON, out, sizeof out) == 0);
  char name[40];
  uint16_t port = 0;
  CHECK(splitHost("10.0.0.9", name, sizeof name, &port) && port == 80);
  CHECK_STR(name, "10.0.0.9");
  CHECK(splitHost("plug.local:81", name, sizeof name, &port) && port == 81);
  int st = 0;
  const char* a = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n{\"was_on\":false}";
  CHECK(shellyAnswerOk(a, strlen(a), &st) && st == 200);
  const char* u = "HTTP/1.1 401 Unauthorized\r\n\r\n";
  CHECK(!shellyAnswerOk(u, strlen(u), &st) && st == 401);
  CHECK(!shellyAnswerOk("garbage", 7, &st) && st == 0);
}

static void testStore() {
  printf("the stored set\n");
  std::vector<Rule> list;
  list.push_back(pressRule("b_1a2b", "blesense.hall_button", "double_press", "gpio.relay"));
  list.push_back(shelly("192.168.1.50", 0, 2));
  Rule c = condRule("r_pir", "blesense.hall_motion", "", OP_EQ, 0, DO_OFF);
  c.waitS = 120;
  c.cooldownS = 30;
  snprintf(c.name, sizeof c.name, "Hall: off when quiet");
  list.push_back(c);
  std::vector<uint8_t> buf(encodedMax());
  size_t n = encodeSet(list.data(), list.size(), "0123456789abcdef", 90, buf.data(), buf.size());
  CHECK(n > 0 && n < 400);
  std::vector<Rule> back(MAX_RULES);
  size_t got = 0;
  char hash[HASH_LEN];
  uint16_t grace = 0;
  CHECK(decodeSet(buf.data(), n, back.data(), back.size(), &got, hash, &grace));
  CHECK(got == 3 && grace == 90);
  CHECK_STR(hash, "0123456789abcdef");
  CHECK_STR(back[0].word, "double_press");
  CHECK_STR(back[1].host, "192.168.1.50");
  CHECK(back[1].tkind == TK_SHELLY && back[1].gen == 2);
  CHECK_STR(back[2].name, "Hall: off when quiet");
  CHECK(back[2].waitS == 120 && back[2].cooldownS == 30 && back[2].op == OP_EQ && back[2].value == 0);
  // damaged: refused whole
  CHECK(!decodeSet(buf.data(), n - 1, back.data(), back.size(), &got, hash, &grace));
  std::vector<uint8_t> bad(buf.begin(), buf.begin() + n);
  bad[2] = 9;
  CHECK(!decodeSet(bad.data(), n, back.data(), back.size(), &got, hash, &grace));
  bad = std::vector<uint8_t>(buf.begin(), buf.begin() + n);
  bad.push_back(0);
  CHECK(!decodeSet(bad.data(), bad.size(), back.data(), back.size(), &got, hash, &grace));
  // an empty set (ZIGMon switched it off) round-trips; a grace out of range is the default
  n = encodeSet(nullptr, 0, "", 5, buf.data(), buf.size());
  CHECK(n > 0 && decodeSet(buf.data(), n, back.data(), back.size(), &got, hash, &grace) && got == 0 && grace == GRACE_DEFAULT_S);
  // 32 rules, every text full: fits in encodedMax(); 33 do not go
  std::vector<Rule> full(MAX_RULES + 1);
  for (size_t i = 0; i < full.size(); i++) {
    Rule& r = full[i];
    r = shelly("plug-0123456789012345678901234567.lan", 7, 2);
    snprintf(r.id, sizeof r.id, "b_%014u", (unsigned)i);
    memset(r.name, 'n', NAME_LEN - 1);
    r.name[NAME_LEN - 1] = 0;
    memset(r.source, 'a', ENT_LEN - 1);
    r.source[0] = 'x';
    r.source[1] = '.';
    r.source[ENT_LEN - 1] = 0;
  }
  CHECK(encodeSet(full.data(), MAX_RULES + 1, "h", 60, buf.data(), buf.size()) == 0);
  n = encodeSet(full.data(), MAX_RULES, "h", 60, buf.data(), buf.size());
  CHECK(n > 0 && n <= encodedMax());
  CHECK(encodedMax() < 9000);   // bounded: one NVS blob, PSRAM while it is read
  CHECK(decodeSet(buf.data(), n, back.data(), back.size(), &got, hash, &grace) && got == MAX_RULES);
  // never in a configuration backup (ZIGMon owns the set and sends it again)
  CHECK(!backup::namespaceIncluded("zgw_fb"));
  CHECK(backup::classify("zgw_fb", "set") == backup::C_NEVER);
}

static void testLog() {
  printf("what they did, for ZIGMon\n");
  FiredLog log;
  uint32_t cur = 0;
  CHECK(!log.next(&cur, nullptr));
  Rule r = shelly("192.168.1.50", 0, 2);
  Fired* f = log.add(r, 1795900000);
  CHECK(f && f->seq == 1);
  CHECK_STR(f->target, "192.168.1.50");
  f->ok = true;
  Fired out;
  CHECK(log.next(&cur, &out) && out.seq == 1 && out.ok && cur == 1);
  CHECK(!log.next(&cur, &out));
  for (int i = 0; i < 20; i++) log.add(r, 1795900001 + i);
  CHECK(log.last() == 21);
  CHECK(log.find(21) != nullptr && log.find(5) == nullptr);   // the oldest went
  cur = 1;
  CHECK(log.next(&cur, &out) && out.seq == 6);                // a cursor too far behind: the oldest kept
}

int main() {
  testCheck();
  testCompare();
  testOffline();
  testEngine();
  testReadings();
  testWait();
  testShelly();
  testStore();
  testLog();
  printf("fallback: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
