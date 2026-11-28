// Native unit tests of the ir and rf433 modules' portable parts (firmware 1.1.0): the code storage
// (raw timing packing and its caps, the records), the climate state machine and its NVS record,
// the binary_sensor hold, on/off pair matching and the repeat filter, the settings checks, the
// /config list lines and the pin registry. Run with esp32/tests/run.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "../ZigmonGateway/core_pins.h"
#include "../ZigmonGateway/irrf_codes.h"
#include "../ZigmonGateway/irrf_logic.h"

using namespace gw;
using namespace gw::irrf;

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

// A NEC frame as a TSOP receiver delivers it: header, 32 bits, stop; with a little jitter.
static std::vector<uint16_t> necFrame(uint32_t value, int jitter) {
  std::vector<uint16_t> t;
  auto j = [&](int us, int k) { return (uint16_t)(us + ((k * 37) % (2 * jitter + 1)) - jitter); };
  int k = 0;
  t.push_back(j(9000, k++));
  t.push_back(j(4500, k++));
  for (int b = 31; b >= 0; b--) {
    t.push_back(j(560, k++));
    t.push_back(j((value >> b) & 1 ? 1690 : 560, k++));
  }
  t.push_back(j(560, k++));
  return t;
}

static bool within(uint16_t got, uint16_t want, double pct, int us) {
  double d = (double)got - (double)want;
  if (d < 0) d = -d;
  return d <= want * pct + us;
}

static void testRawPacking() {
  printf("raw timings: packing, caps\n");
  std::vector<uint16_t> nec = necFrame(0x20DF10EF, 40);
  CHECK(nec.size() == 67);
  uint8_t buf[RAW_BYTES_MAX];
  const char* why = nullptr;
  size_t len = packRaw(nec.data(), nec.size(), buf, sizeof buf, &why);
  CHECK(len > 0 && why == nullptr);
  CHECK(buf[0] == RAW_DICT);
  CHECK(buf[1] >= 3 && buf[1] <= 6);                 // 560, 1690, 4500, 9000 (+ jitter splits)
  CHECK(len <= 2 + 2 * 6 + 2 + 34);                  // ~50 bytes for 67 timings
  CHECK(rawCount(buf, len) == 67);
  uint16_t back[RAW_MAX];
  size_t n = unpackRaw(buf, len, back, RAW_MAX);
  CHECK(n == 67);
  bool ok = true;
  for (size_t i = 0; i < n; i++) ok = ok && within(back[i], nec[i], 0.15, 40);
  CHECK(ok);
  CHECK(rawHash(back, n) == rawHash(nec.data(), nec.size()));
  CHECK(rawSimilar(back, n, nec.data(), nec.size()));
  // another value: another hash, not similar
  std::vector<uint16_t> other = necFrame(0x20DF906F, 40);
  CHECK(rawHash(other.data(), other.size()) != rawHash(nec.data(), nec.size()));
  CHECK(!rawSimilar(other.data(), other.size(), nec.data(), nec.size()));
  // a too-small output buffer
  CHECK(packRaw(nec.data(), nec.size(), buf, 10, &why) == 0 && why != nullptr);

  // more than 15 distinct lengths: the varint form, still within tolerance (8 µs units)
  std::vector<uint16_t> many;
  double v = 300;
  for (int i = 0; i < 20; i++, v *= 1.2) many.push_back((uint16_t)v);   // 20 lengths, each 20 % apart
  len = packRaw(many.data(), many.size(), buf, sizeof buf, &why);
  CHECK(len > 0 && buf[0] == RAW_VARINT);
  n = unpackRaw(buf, len, back, RAW_MAX);
  CHECK(n == many.size());
  ok = true;
  for (size_t i = 0; i < n; i++) ok = ok && within(back[i], many[i], 0.0, 4);
  CHECK(ok);

  // caps: more than RAW_MAX timings; a code that packs to more than RAW_BYTES_MAX bytes
  std::vector<uint16_t> lng(RAW_MAX + 1, 560);
  why = nullptr;
  CHECK(packRaw(lng.data(), lng.size(), buf, sizeof buf, &why) == 0 && why && strstr(why, "400"));
  lng.resize(RAW_MAX);
  CHECK(packRaw(lng.data(), lng.size(), buf, sizeof buf, &why) > 0);   // 400 of one length: 205 bytes
  std::vector<uint16_t> noisy;
  for (int i = 0; i < 300; i++) noisy.push_back((uint16_t)(1000 + (i * 7919) % 50000));
  why = nullptr;
  CHECK(packRaw(noisy.data(), noisy.size(), buf, sizeof buf, &why) == 0 && why && strstr(why, "256"));
  uint16_t zero[3] = {560, 0, 560};
  CHECK(packRaw(zero, 3, buf, sizeof buf, &why) == 0);
  CHECK(packRaw(nullptr, 0, buf, sizeof buf, &why) == 0);

  // damaged data unpacks to nothing
  len = packRaw(nec.data(), nec.size(), buf, sizeof buf, &why);
  CHECK(unpackRaw(buf, len - 1, back, RAW_MAX) == 0);
  uint8_t bad[RAW_BYTES_MAX];
  memcpy(bad, buf, len);
  bad[0] = 9;
  CHECK(unpackRaw(bad, len, back, RAW_MAX) == 0);
  memcpy(bad, buf, len);
  bad[1] = 16;
  CHECK(unpackRaw(bad, len, back, RAW_MAX) == 0);
  CHECK(unpackRaw(buf, len, back, 10) == 0);          // more than the caller's room
  uint8_t trunc[4] = {RAW_VARINT, 3, 0, 0x80};
  CHECK(unpackRaw(trunc, 4, back, RAW_MAX) == 0);
}

static void testCodes() {
  printf("IR codes: text forms, matching, button records\n");
  IrCode c;
  bool keep = false;
  const char* why = nullptr;
  CHECK(parseCode("NEC:32:0x20DF10EF", &c, &keep, &why) && !keep);
  CHECK(c.kind == K_PROTO && c.bits == 32 && c.value == 0x20DF10EFull);
  CHECK_STR(c.proto, "NEC");
  char t[200];
  codeText(c, t, sizeof t);
  CHECK_STR(t, "NEC:32:0x20DF10EF");
  CHECK(parseCode("SONY:12:2704", &c, &keep, &why) && c.value == 2704);
  codeText(c, t, sizeof t);
  CHECK_STR(t, "SONY:12:0xA90");
  CHECK(parseCode("RC5:13:0x0", &c, &keep, &why));
  codeText(c, t, sizeof t);
  CHECK_STR(t, "RC5:13:0x0");
  CHECK(!parseCode("NEC:12:0x20DF10EF", &c, &keep, &why));    // more bits than 12
  CHECK(!parseCode("nec:32:1", &c, &keep, &why));              // the library's upper-case names
  CHECK(!parseCode("NEC:0:1", &c, &keep, &why));
  CHECK(!parseCode("NEC:32:0xZZ", &c, &keep, &why));
  CHECK(!parseCode("NEC:64:0x1FFFFFFFFFFFFFFFF", &c, &keep, &why));   // overflow
  CHECK(!parseCode("NEC32", &c, &keep, &why));
  CHECK(!parseCode("", &c, &keep, &why));
  // AC state
  CHECK(parseCode("GREE:state:0904205000200040", &c, &keep, &why));
  CHECK(c.kind == K_STATE && c.len == 8 && c.bits == 64 && c.data[0] == 0x09 && c.data[7] == 0x40);
  codeText(c, t, sizeof t);
  CHECK_STR(t, "GREE:state:0904205000200040");
  CHECK(!parseCode("GREE:state:090", &c, &keep, &why));
  // raw, typed in, and the "keep the stored one" form
  CHECK(parseCode("raw:38:9000,4500,560,560,560,1690,560", &c, &keep, &why) && !keep);
  CHECK(c.kind == K_RAW && c.khz == 38 && rawCount(c.data, c.len) == 7);
  codeText(c, t, sizeof t);
  CHECK_STR(t, "raw:38:#7");
  IrCode k2;
  CHECK(parseCode(t, &k2, &keep, &why) && keep);
  CHECK(!parseCode("raw:99:560,560", &c, &keep, &why));
  CHECK(!parseCode("raw:38:560,0", &c, &keep, &why));
  CHECK(!parseCode("raw:38:560,70000", &c, &keep, &why));

  // sameCode
  IrCode a, b;
  parseCode("NEC:32:0x20DF10EF", &a, &keep, &why);
  parseCode("NEC:32:0x20DF10EF", &b, &keep, &why);
  CHECK(sameCode(a, b));
  parseCode("NEC:32:0x20DF10EE", &b, &keep, &why);
  CHECK(!sameCode(a, b));
  parseCode("raw:38:9000,4500,560,560,560,1690,560", &a, &keep, &why);
  parseCode("raw:38:9100,4400,600,520,580,1650,540", &b, &keep, &why);
  CHECK(sameCode(a, b));
  parseCode("raw:38:9100,4400,600,1650,580,560,540", &b, &keep, &why);
  CHECK(!sameCode(a, b));

  // a button record round trip, for each kind; sizes stay within the bound
  const char* codes[] = {"NEC:32:0x20DF10EF", "DAIKIN:state:11da2700c50000d7", "raw:36:9000,4500,560,560,560,1690,560"};
  for (const char* cs : codes) {
    IrButton btn, out;
    memset(&btn, 0, sizeof btn);
    strcpy(btn.id, "tv_power");
    strcpy(btn.name, "TV power");
    strcpy(btn.remote, "Living room TV");
    btn.repeat = 1;
    CHECK(parseCode(cs, &btn.code, &keep, &why));
    uint8_t rec[BUTTON_BYTES_MAX];
    size_t n = encodeButton(btn, rec, sizeof rec);
    CHECK(n > 0 && n <= BUTTON_BYTES_MAX);
    CHECK(decodeButton(rec, n, &out));
    CHECK_STR(out.id, "tv_power");
    CHECK_STR(out.name, "TV power");
    CHECK_STR(out.remote, "Living room TV");
    CHECK(out.repeat == 1 && sameCode(out.code, btn.code));
    CHECK(!decodeButton(rec, n - 1, &out));       // truncated
    rec[0] = 2;
    CHECK(!decodeButton(rec, n, &out));           // another version
    CHECK(encodeButton(btn, rec, 10) == 0);       // no room
  }
  // the biggest possible record fits the bound
  IrButton big;
  memset(&big, 'x', sizeof big);
  big.id[ID_LEN - 1] = big.name[NAME_LEN - 1] = big.remote[GROUP_LEN - 1] = big.code.proto[PROTO_LEN - 1] = 0;
  big.code.len = DATA_MAX;
  uint8_t rec[BUTTON_BYTES_MAX];
  CHECK(encodeButton(big, rec, sizeof rec) > 0);
}

static void testRfCodes() {
  printf("433 MHz codes: text, records\n");
  RfCode c;
  const char* why = nullptr;
  CHECK(rfParse("1:24:5393:350", &c, &why));
  CHECK(c.proto == 1 && c.bits == 24 && c.value == 5393 && c.pulse == 350);
  char t[40];
  rfText(c, t, sizeof t);
  CHECK_STR(t, "1:24:5393:350");
  CHECK(rfParse("2:24:0x1511", &c, &why) && c.value == 0x1511 && c.pulse == 650);   // the protocol's pulse
  CHECK(!rfParse("13:24:1:350", &c, &why));
  CHECK(!rfParse("1:33:1:350", &c, &why));
  CHECK(!rfParse("1:4:16:350", &c, &why));          // 16 needs 5 bits
  CHECK(!rfParse("1:24:5393:20", &c, &why));
  CHECK(!rfParse("1:24", &c, &why));
  CHECK(!rfParse("1:24:5:350:9", &c, &why));
  CHECK(rfParse("1:32:4294967295:350", &c, &why));
  CHECK(!rfParse("1:32:4294967296:350", &c, &why));

  RfEntry e, out;
  memset(&e, 0, sizeof e);
  strcpy(e.id, "socket_a");
  strcpy(e.name, "Socket A");
  e.kind = RK_SWITCH;
  rfParse("1:24:5393:350", &e.on, &why);
  rfParse("1:24:5396:350", &e.off, &why);
  uint8_t rec[RF_BYTES_MAX];
  size_t n = encodeRf(e, rec, sizeof rec);
  CHECK(n > 0 && n <= RF_BYTES_MAX);
  CHECK(decodeRf(rec, n, &out) && out.kind == RK_SWITCH && rfSame(out.on, e.on) && rfSame(out.off, e.off));
  CHECK_STR(out.name, "Socket A");
  CHECK(!decodeRf(rec, n - 1, &out));
  e.off = e.on;
  n = encodeRf(e, rec, sizeof rec);
  CHECK(!decodeRf(rec, n, &out));                   // a switch with one code twice
  e.kind = RK_SENSOR;
  e.holdS = 0;
  n = encodeRf(e, rec, sizeof rec);
  CHECK(!decodeRf(rec, n, &out));                   // a sensor without a hold
  e.holdS = 5;
  n = encodeRf(e, rec, sizeof rec);
  CHECK(decodeRf(rec, n, &out) && out.holdS == 5);
}

// A fake NVS: what Preferences::putBytes/getBytes see, per namespace and key.
struct FakeNvs {
  std::map<std::string, std::vector<uint8_t>> kv;
  void put(const std::string& k, const uint8_t* p, size_t n) { kv[k] = std::vector<uint8_t>(p, p + n); }
  size_t get(const std::string& k, uint8_t* p, size_t cap) const {
    auto it = kv.find(k);
    if (it == kv.end() || it->second.size() > cap) return 0;
    memcpy(p, it->second.data(), it->second.size());
    return it->second.size();
  }
};

static void testClimate() {
  printf("climate: the state machine, the NVS record\n");
  using namespace climate;
  State s = defaults();
  CHECK(!s.power && s.mode == M_COOL && s.target == 24 && s.fan == F_AUTO && s.swing == S_OFF);
  CHECK_STR(shownMode(s), "off");
  State before = s;
  CHECK(setAttr(&s, "mode", "heat", false, 0, T_MIN, T_MAX) == nullptr);
  CHECK(s.power && s.mode == M_HEAT);
  CHECK_STR(shownMode(s), "heat");
  CHECK(needsSend(before, s));
  before = s;
  CHECK(setAttr(&s, "target", nullptr, true, 21.4, T_MIN, T_MAX) == nullptr && s.target == 21);
  CHECK(setAttr(&s, "target", nullptr, true, 21.5, T_MIN, T_MAX) == nullptr && s.target == 22);   // .5 rounds up
  CHECK(setAttr(&s, "target", "23", false, 0, T_MIN, T_MAX) == nullptr && s.target == 23);
  CHECK(setAttr(&s, "target", nullptr, true, 31, T_MIN, T_MAX) != nullptr && s.target == 23);
  CHECK(setAttr(&s, "target", nullptr, true, 15, T_MIN, T_MAX) != nullptr);
  CHECK(setAttr(&s, "target", "warm", false, 0, T_MIN, T_MAX) != nullptr);
  CHECK(strstr(setAttr(&s, "target", nullptr, true, 40, 18, 28), "18 to 28") != nullptr);   // a unit's own range
  CHECK(needsSend(before, s));
  CHECK(setAttr(&s, "fan", "high", false, 0, T_MIN, T_MAX) == nullptr && s.fan == F_HIGH);
  CHECK(setAttr(&s, "fan", "turbo", false, 0, T_MIN, T_MAX) != nullptr && s.fan == F_HIGH);
  CHECK(setAttr(&s, "swing", "on", false, 0, T_MIN, T_MAX) == nullptr && s.swing == S_ON);
  CHECK(setAttr(&s, "swing", "false", false, 0, T_MIN, T_MAX) == nullptr && s.swing == S_OFF);
  CHECK(setAttr(&s, "speed", "1", false, 0, T_MIN, T_MAX) != nullptr);
  CHECK(setAttr(&s, nullptr, "1", false, 0, T_MIN, T_MAX) != nullptr);
  // mode off = power off; the mode is kept for the next "on"
  before = s;
  CHECK(setAttr(&s, "mode", "off", false, 0, T_MIN, T_MAX) == nullptr);
  CHECK(!s.power && s.mode == M_HEAT && needsSend(before, s));
  CHECK_STR(shownMode(s), "off");
  // changes while off are kept, not sent
  before = s;
  setAttr(&s, "target", nullptr, true, 19, T_MIN, T_MAX);
  setAttr(&s, "fan", "low", false, 0, T_MIN, T_MAX);
  CHECK(s != before && !needsSend(before, s));
  before = s;
  CHECK(action(&s, "on") == nullptr && s.power && s.mode == M_HEAT && s.target == 19 && s.fan == F_LOW);
  CHECK(needsSend(before, s));
  before = s;
  CHECK(action(&s, "on") == nullptr && !needsSend(before, s));   // already on: nothing new
  CHECK(action(&s, "off") == nullptr && !s.power);
  CHECK(action(&s, "toggle") != nullptr);
  CHECK(parseMode("dry") == M_DRY && parseMode("Dry") == -1 && parseFan("medium") == F_MEDIUM && parseSwing("on") == S_ON);
  CHECK_STR(modeName(M_AUTO), "auto");
  CHECK_STR(fanName(F_MEDIUM), "medium");

  // the record, through a fake NVS, for three units, and a reboot that reads them back
  FakeNvs nvs;
  State units[3] = {defaults(), defaults(), defaults()};
  setAttr(&units[0], "mode", "cool", false, 0, T_MIN, T_MAX);
  setAttr(&units[0], "target", "22", false, 0, T_MIN, T_MAX);
  setAttr(&units[1], "mode", "dry", false, 0, T_MIN, T_MAX);
  setAttr(&units[1], "swing", "on", false, 0, T_MIN, T_MAX);
  action(&units[1], "off");
  setAttr(&units[2], "fan", "high", false, 0, T_MIN, T_MAX);
  for (int i = 0; i < 3; i++) {
    uint8_t r[RECORD_LEN];
    encode(units[i], r);
    nvs.put("c" + std::to_string(i), r, sizeof r);
  }
  for (int i = 0; i < 3; i++) {
    uint8_t r[16];
    size_t n = nvs.get("c" + std::to_string(i), r, sizeof r);
    State back = defaults();
    CHECK(n == RECORD_LEN && decode(r, n, &back));
    CHECK(back == units[i]);
  }
  CHECK(!units[1].power && units[1].mode == M_DRY);   // off, and comes back as dry on "on"
  // a damaged, missing or foreign record keeps the defaults
  uint8_t r[RECORD_LEN];
  encode(units[0], r);
  State keepIt = defaults();
  r[3] ^= 1;
  CHECK(!decode(r, sizeof r, &keepIt) && keepIt == defaults());
  encode(units[0], r);
  CHECK(!decode(r, sizeof r - 1, &keepIt));
  CHECK(!decode(nullptr, 0, &keepIt));
  r[0] = 2;
  r[6] = crc8(r, 6);
  CHECK(!decode(r, sizeof r, &keepIt));
  encode(units[0], r);
  r[2] = M_OFF;                 // the stored mode is never off
  r[6] = crc8(r, 6);
  CHECK(!decode(r, sizeof r, &keepIt));
  encode(units[0], r);
  r[3] = 60;
  r[6] = crc8(r, 6);
  CHECK(!decode(r, sizeof r, &keepIt));
}

static void testHoldAndRepeat() {
  printf("binary_sensor hold, repeat filter\n");
  Hold h;
  CHECK(!h.on(0) && !h.expired(0));
  h.trigger(1000, 5000);
  CHECK(h.on(1000) && h.on(5999) && !h.on(6000));
  CHECK(h.leftMs(2000) == 4000);
  CHECK(!h.expired(5999));
  CHECK(h.expired(6000));
  CHECK(!h.expired(6001));       // once
  CHECK(!h.on(6001) && h.leftMs(6001) == 0);
  // another code while on extends it
  h.trigger(10000, 5000);
  h.trigger(13000, 5000);
  CHECK(h.on(16000) && !h.expired(16000) && h.expired(18000));
  // across the millis() wrap
  h.trigger(0xFFFFF000u, 5000);
  CHECK(h.on(0xFFFFFFFFu) && h.on(100) && !h.on(0x00000F00u + 1000) );
  CHECK(h.expired(4000));

  Repeat rp;
  CHECK(rp.fresh(7, 1000));
  CHECK(!rp.fresh(7, 1100));      // the remote repeating its code
  CHECK(!rp.fresh(7, 1700));      // still within 700 ms of the last repeat
  CHECK(rp.fresh(7, 2500));       // a new press
  CHECK(rp.fresh(8, 2510));       // another code at once
  CHECK(rp.fresh(7, 2520));
}

static void testMatching() {
  printf("433 MHz: matching a received code, on/off pairs\n");
  RfEntry e[4];
  const char* why;
  CHECK(parseRfLine("bell | Doorbell | button | 1:24:1000:350", &e[0], &why));
  CHECK(parseRfLine(" | Socket A | switch | 1:24:5393:350 | 1:24:5396:350", &e[1], &why));
  CHECK_STR(e[1].id, "socket_a");
  CHECK(parseRfLine("pir | Hall PIR | sensor | 1:24:9000 | 30", &e[2], &why) && e[2].holdS == 30);
  CHECK(parseRfLine("door | Door | sensor | 1:24:7000", &e[3], &why) && e[3].holdS == HOLD_DEFAULT_S);
  RfCode rx;
  size_t i = 99;
  rfParse("1:24:5393:330", &rx, &why);          // another pulse length: the same code
  CHECK(match(e, 4, rx, &i) == H_ON && i == 1);
  rfParse("1:24:5396:360", &rx, &why);
  CHECK(match(e, 4, rx, &i) == H_OFF && i == 1);
  rfParse("1:24:9000:350", &rx, &why);
  CHECK(match(e, 4, rx, &i) == H_SENSOR && i == 2);
  rfParse("1:24:1000:350", &rx, &why);
  CHECK(match(e, 4, rx, &i) == H_BUTTON && i == 0);
  rfParse("2:24:5393:650", &rx, &why);          // another protocol
  CHECK(match(e, 4, rx, &i) == H_NONE);
  rfParse("1:20:5393:350", &rx, &why);          // another length
  CHECK(match(e, 4, rx, &i) == H_NONE);
  CHECK(match(e, 0, rx, &i) == H_NONE);
  // pairs
  RfCode a, b;
  rfParse("1:24:5393", &a, &why);
  rfParse("1:24:5396", &b, &why);
  CHECK(looksLikePair(a, b));
  rfParse("1:24:5393", &b, &why);
  CHECK(!looksLikePair(a, b));                  // the same code
  rfParse("1:24:10000000", &b, &why);
  CHECK(!looksLikePair(a, b));                  // too different
  rfParse("2:24:5396", &b, &why);
  CHECK(!looksLikePair(a, b));
  // lines that are refused
  RfEntry x;
  CHECK(!parseRfLine("s | S | switch | 1:24:5393 | 1:24:5393", &x, &why));
  CHECK(!parseRfLine("s | S | switch | 1:24:5393", &x, &why));
  CHECK(!parseRfLine("s | S | button | 1:24:5393 | 1:24:1", &x, &why));
  CHECK(!parseRfLine("s | S | sensor | 1:24:5393 | 0", &x, &why));
  CHECK(!parseRfLine("s | S | lamp | 1:24:5393", &x, &why));
  CHECK(!parseRfLine("S P | S | button | 1:24:5393", &x, &why));   // a bad id
  CHECK(!parseRfLine("s |  | button | 1:24:5393", &x, &why));
  char line[160];
  rfLine(e[1], line, sizeof line);
  CHECK_STR(line, "socket_a | Socket A | switch | 1:24:5393:350 | 1:24:5396:350");
  RfEntry back;
  CHECK(parseRfLine(line, &back, &why) && rfSame(back.off, e[1].off));
  rfLine(e[2], line, sizeof line);
  CHECK_STR(line, "pir | Hall PIR | sensor | 1:24:9000:350 | 30");
  CHECK(parseRfLine("pir | Hall PIR | sensor | 1:24:9000 | 30s", &back, &why) && back.holdS == 30);
}

static void testSettings() {
  printf("settings: ir, rf433\n");
  IrSettings ir = irDefaults();
  CHECK(!ir.enabled && ir.txPin == -1 && ir.rxPin == -1 && ir.khz == 38 && !ir.report);
  CHECK(checkIr(ir) == nullptr);                  // off with no pins: fine
  ir.enabled = true;
  CHECK(checkIr(ir) != nullptr);                  // on, but no pin at all
  ir.txPin = 4;
  CHECK(checkIr(ir) == nullptr);                  // send only
  ir.rxPin = 4;
  CHECK(checkIr(ir) != nullptr && strncmp(checkIr(ir), "recv_pin", 8) == 0);
  ir.rxPin = 5;
  ir.khz = 29;
  CHECK(checkIr(ir) != nullptr && strncmp(checkIr(ir), "carrier", 7) == 0);
  ir.khz = 56;
  CHECK(checkIr(ir) == nullptr);

  char buf[80];
  RfSettings rf = rfDefaults();
  CHECK(!rf.enabled && rf.radio == R_CC1101 && rf.freqKhz == 433920 && rf.repeat == 10 && rf.report);
  CHECK(checkRf(rf, buf, sizeof buf) == nullptr);
  rf.enabled = true;
  CHECK(checkRf(rf, buf, sizeof buf) != nullptr);          // CC1101 pins missing
  rf.sck = 12; rf.miso = 13; rf.mosi = 11; rf.csn = 10;
  CHECK(strncmp(checkRf(rf, buf, sizeof buf), "gdo0", 4) == 0);
  rf.gdo0 = 6;
  CHECK(checkRf(rf, buf, sizeof buf) == nullptr);          // GDO2 is optional
  rf.gdo2 = 12;
  const char* d = checkRf(rf, buf, sizeof buf);
  CHECK(d && strstr(d, "SCK and GDO2") && strstr(d, "12"));
  rf.gdo2 = 7;
  rf.freqKhz = 370000;
  CHECK(checkRf(rf, buf, sizeof buf) != nullptr);          // between the CC1101's bands
  rf.freqKhz = 868300;
  CHECK(checkRf(rf, buf, sizeof buf) == nullptr);
  rf.freqKhz = 200000;
  CHECK(checkRf(rf, buf, sizeof buf) != nullptr);
  rf.freqKhz = 433920;
  rf.repeat = 0;
  CHECK(checkRf(rf, buf, sizeof buf) != nullptr);
  rf.repeat = 10;
  rf.radio = R_OOK;                                       // the plain pair: its own two pins
  CHECK(checkRf(rf, buf, sizeof buf) != nullptr);
  rf.rxPin = 7;
  CHECK(checkRf(rf, buf, sizeof buf) == nullptr);          // receive only
  rf.txPin = 7;
  CHECK(checkRf(rf, buf, sizeof buf) != nullptr);
  rf.txPin = 6;
  rf.freqKhz = 370000;                                    // a plain module is fixed-frequency: not checked against the CC1101
  CHECK(checkRf(rf, buf, sizeof buf) == nullptr);
  CHECK(cc1101FreqOk(315000) && cc1101FreqOk(433920) && cc1101FreqOk(915000) && !cc1101FreqOk(500000));
  int8_t p[8];
  const char* roles[8];
  bool in[8];
  CHECK(rfPins(rf, p, roles, in) == 2 && p[0] == 6 && in[1]);
  rf.radio = R_CC1101;
  CHECK(rfPins(rf, p, roles, in) == 6 && strcmp(roles[4], "GDO0") == 0 && in[1] && !in[0]);
  CHECK(parseRadio("ook") == R_OOK && parseRadio("cc1101") == R_CC1101 && parseRadio("x") == -1);
}

static void testLines() {
  printf("/config lines: AC units, IR buttons; ids\n");
  char id[ID_LEN];
  makeId("Living room AC", id);
  CHECK_STR(id, "living_room_ac");
  makeId("  TV -- Power!! ", id);
  CHECK_STR(id, "tv_power");
  makeId("Ložnice klima", id);
  CHECK_STR(id, "lonice_klima");          // letters outside ASCII are left out
  makeId("ééé", id);
  CHECK_STR(id, "item");
  makeId("A very long name for an AC unit", id);
  CHECK(strlen(id) == 16);

  AcUnit u;
  const char* why;
  CHECK(parseUnitLine(" | Living room | GREE | 1", &u, &why));
  CHECK_STR(u.id, "living_room");
  CHECK_STR(u.proto, "GREE");
  CHECK(u.model == 1 && u.tMin == 16 && u.tMax == 30);
  CHECK(parseUnitLine("bed | Bedroom | DAIKIN", &u, &why) && u.model == -1);
  char line[160];
  unitLine(u, line, sizeof line);
  CHECK_STR(line, "bed | Bedroom | DAIKIN");
  CHECK(!parseUnitLine("bed | Bedroom | daikin", &u, &why));
  CHECK(!parseUnitLine("bed | Bedroom", &u, &why));
  CHECK(!parseUnitLine("bed | Bedroom | GREE | x", &u, &why));
  CHECK(!parseUnitLine("Bed! | Bedroom | GREE", &u, &why));
  parseUnitLine("bed | Bedroom | MITSUBISHI_AC | 2", &u, &why);
  uint8_t rec[UNIT_BYTES_MAX];
  size_t n = encodeUnit(u, rec, sizeof rec);
  AcUnit back;
  CHECK(n > 0 && decodeUnit(rec, n, &back) && back.model == 2 && strcmp(back.proto, "MITSUBISHI_AC") == 0);
  CHECK(!decodeUnit(rec, n - 1, &back));
  CHECK(encodeUnit(u, rec, 5) == 0);

  IrButton b;
  bool keep;
  CHECK(parseButtonLine("tv_power | TV power | Living room TV | NEC:32:0x20DF10EF", &b, &keep, &why) && !keep);
  buttonLine(b, line, sizeof line);
  CHECK_STR(line, "tv_power | TV power | Living room TV | NEC:32:0x20DF10EF");
  CHECK(parseButtonLine(" | Fan on |  | raw:38:#97", &b, &keep, &why) && keep);
  CHECK_STR(b.id, "fan_on");
  CHECK_STR(b.remote, "");
  CHECK(!parseButtonLine("tv | TV | remote", &b, &keep, &why));
  CHECK(!parseButtonLine("tv | TV | remote | NEC:32", &b, &keep, &why));
  char parts[] = " a |b| c ";
  char* pp[4];
  CHECK(splitLine(parts, pp, 4) == 3 && strcmp(pp[0], "a") == 0 && strcmp(pp[2], "c") == 0);
}

static void testPins() {
  printf("pin registry\n");
  pins::reset();
  char buf[96];
  pins::Claim led[1] = {{48, false, "RGB LED"}};
  CHECK(pins::set("led", led, 1));
  pins::Claim ir[2] = {{4, false, "send"}, {5, true, "receive"}};
  CHECK(pins::set("ir", ir, 2));
  CHECK(pins::count() == 3);
  const char* role = nullptr;
  CHECK(pins::ownerOf(4, nullptr, &role) && strcmp(pins::ownerOf(4, nullptr), "ir") == 0 && strcmp(role, "send") == 0);
  CHECK(pins::ownerOf(4, "ir") == nullptr);                    // its own pin
  CHECK(pins::ownerOf(6, nullptr) == nullptr);
  const char* why = pins::problemFor(4, false, "rf433", led::T_ESP32S3, buf, sizeof buf);
  CHECK(why && strstr(why, "used by ir (send)"));
  CHECK(pins::problemFor(4, false, "ir", led::T_ESP32S3, buf, sizeof buf) == nullptr);
  CHECK(pins::problemFor(6, false, "rf433", led::T_ESP32S3, buf, sizeof buf) == nullptr);
  CHECK(pins::problemFor(-1, false, "rf433", led::T_ESP32S3, buf, sizeof buf) == nullptr);
  why = pins::problemFor(35, false, "rf433", led::T_ESP32S3, buf, sizeof buf);   // octal PSRAM
  CHECK(why && strstr(why, "GPIO 35"));
  CHECK(pins::problemFor(19, true, "ir", led::T_ESP32S3, buf, sizeof buf) != nullptr);   // native USB
  CHECK(pins::problemFor(48, false, "ir", led::T_ESP32S3, buf, sizeof buf) != nullptr);  // the LED has it
  // the classic ESP32's input-only pins: fine for a receiver, not for a transmitter
  CHECK(pins::problemFor(36, true, "ir", led::T_ESP32, buf, sizeof buf) == nullptr);
  CHECK(pins::problemFor(36, false, "ir", led::T_ESP32, buf, sizeof buf) != nullptr);
  CHECK(pins::problemFor(36, true, "ir", led::T_ESP32S3, buf, sizeof buf) != nullptr);
  // replacing and clearing an owner's claims
  pins::Claim ir2[1] = {{7, false, "send"}};
  pins::set("ir", ir2, 1);
  CHECK(pins::ownerOf(4, nullptr) == nullptr && pins::ownerOf(7, nullptr));
  int pin;
  const char *ow, *rl;
  CHECK(pins::at(0, &pin, &ow, &rl) && !pins::at(2, &pin, &ow, &rl));
  pins::clear("ir");
  CHECK(pins::count() == 1 && pins::ownerOf(7, nullptr) == nullptr);
  // a full registry keeps what fits
  pins::reset();
  pins::Claim many[pins::MAX_CLAIMS + 2];
  for (size_t i = 0; i < pins::MAX_CLAIMS + 2; i++) many[i] = {(int8_t)i, false, "x"};
  CHECK(!pins::set("big", many, pins::MAX_CLAIMS + 2) && pins::count() == pins::MAX_CLAIMS);
  pins::reset();
  int8_t dp[3] = {4, -1, 4};
  const char* dr[3] = {"send", "x", "receive"};
  CHECK(pins::duplicate(dp, dr, 3, buf, sizeof buf) != nullptr);
  dp[2] = -1;
  CHECK(pins::duplicate(dp, dr, 3, buf, sizeof buf) == nullptr);
}

int main() {
  testRawPacking();
  testCodes();
  testRfCodes();
  testClimate();
  testHoldAndRepeat();
  testMatching();
  testSettings();
  testLines();
  testPins();
  printf("\nir/rf433: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
