// ZIGMon ESP32 Gateway - Silent mode (core_silent.h).
#include "core_silent.h"

#include <Preferences.h>
#include <atomic>
#include <time.h>

#include "core_board_hw.h"
#include "core_log.h"
#include "core_sys.h"
#include "gw_config.h"

namespace gw {
namespace silent {
namespace {

const char* const K_OLD = "silent";      // 1.6.3: a bool (always / off)
const char* const K_SET = "silent2";     // 1.6.4: the packed record (pack())

// The settings in one word, so the loop task and the web server never see half a change:
// mode 2 bits, keep 4 bits, from 11 bits, to 11 bits; bit 31 = loaded.
constexpr uint32_t LOADED = 1u << 31;
std::atomic<uint32_t> g_set{0};
std::atomic<int8_t> g_active{-1};        // what tick() last applied (-1: not yet)
uint32_t g_lastTick = 0;

uint32_t pack(const Settings& s) {
  return LOADED | (uint32_t)(s.mode & 3) | ((uint32_t)(s.keep & 15) << 2) | ((uint32_t)(s.from & 2047) << 6) |
         ((uint32_t)(s.to & 2047) << 17);
}
Settings unpack(uint32_t v) {
  Settings s;
  s.mode = (uint8_t)(v & 3);
  s.keep = (uint8_t)((v >> 2) & 15);
  s.from = (uint16_t)((v >> 6) & 2047);
  s.to = (uint16_t)((v >> 17) & 2047);
  return s;
}

void load() {
  if (g_set.load() & LOADED) return;
  Settings s;
  Preferences p;
  if (p.begin(GW_NVS_NAMESPACE, true)) {
    if (p.isKey(K_SET)) {
      Settings t = unpack(p.getUInt(K_SET, 0));
      if (valid(t)) s = t;
    } else if (p.getBool(K_OLD, false)) {
      s.mode = M_ALWAYS;   // 1.6.3's switch on
    }
    p.end();
  }
  g_set.store(pack(s));
}

bool computeActive(const Settings& s) {
  bool clk = clockSet();
  int m = 0;
  if (clk && s.mode == M_WINDOW) {
    time_t t = (time_t)nowUnix();
    struct tm lt;
    localtime_r(&t, &lt);
    m = lt.tm_hour * 60 + lt.tm_min;
  }
  return activeAt(s, clk, m);
}

void save(const Settings& s, const char* source) {
  g_set.store(pack(s));
  Preferences p;
  if (p.begin(GW_NVS_NAMESPACE, false)) {
    p.putUInt(K_SET, pack(s));
    p.remove(K_OLD);
    p.end();
  }
  bool a = computeActive(s);
  g_active.store(a ? 1 : 0);
  board::ledsApply();
  char f[6], t[6];
  formatHm(s.from, f);
  formatHm(s.to, t);
  LOGI("system", "silent mode %s%s%s (keep:%s%s%s%s) by %s: the LEDs %s now", modeName(s.mode),
       s.mode == M_WINDOW ? " " : "", s.mode == M_WINDOW ? (String(f) + "-" + t).c_str() : "",
       s.keep & K_STATUS ? " status" : "", s.keep & K_LINK ? " link" : "", s.keep & K_RJ45 ? " rj45" : "",
       s.keep & K_BRIEF ? " identify" : "", source, a ? "dark" : "as set");
}

}  // namespace

Settings settings() {
  load();
  return unpack(g_set.load());
}

bool on() {
  int8_t a = g_active.load();
  if (a < 0) {
    a = computeActive(settings()) ? 1 : 0;
    g_active.store(a);
  }
  return a == 1;
}

bool dark(uint8_t bit) { return darkAt(settings(), on(), bit); }
bool brief() { return (settings().keep & K_BRIEF) != 0; }

void tick() {
  uint32_t now = (uint32_t)millis();
  if (g_lastTick && now - g_lastTick < 1000) return;
  g_lastTick = now ? now : 1;
  Settings s = settings();
  if (s.mode != M_WINDOW && g_active.load() >= 0) return;   // nothing changes by itself
  int8_t a = computeActive(s) ? 1 : 0;
  int8_t was = g_active.exchange(a);
  if (was != a) {
    board::ledsApply();
    if (was >= 0) LOGI("system", "silent mode: the time window %s, the LEDs %s", a ? "starts" : "ends", a ? "dark" : "as set");
  }
}

void toJson(JsonObject o) {
  Settings s = settings();
  char f[6], t[6];
  formatHm(s.from, f);
  formatHm(s.to, t);
  o["mode"] = modeName(s.mode);
  o["from"] = f;
  o["to"] = t;
  o["keep_status"] = (s.keep & K_STATUS) != 0;
  o["keep_link"] = (s.keep & K_LINK) != 0;
  o["keep_rj45"] = (s.keep & K_RJ45) != 0;
  o["keep_brief"] = (s.keep & K_BRIEF) != 0;
  o["active"] = on();
  o["clock_set"] = clockSet();
}

int setJson(JsonObjectConst in, const char* source, String& err) {
  Settings s = settings();
  JsonVariantConst v = in["silent"];   // 1.6.3
  if (!v.isNull()) {
    if (!v.is<bool>()) { err = "silent: true or false"; return 400; }
    s.mode = v.as<bool>() ? M_ALWAYS : M_OFF;
  }
  v = in["mode"];
  if (!v.isNull() && !parseMode(v.as<const char*>(), &s.mode)) { err = "mode: off, always or window"; return 400; }
  v = in["from"];
  if (!v.isNull() && !parseHm(v.as<const char*>(), &s.from)) { err = "from: HH:MM, 00:00 to 23:59"; return 400; }
  v = in["to"];
  if (!v.isNull() && !parseHm(v.as<const char*>(), &s.to)) { err = "to: HH:MM, 00:00 to 23:59"; return 400; }
  static const struct { const char* key; uint8_t bit; } kKeep[] = {
      {"keep_status", K_STATUS}, {"keep_link", K_LINK}, {"keep_rj45", K_RJ45}, {"keep_brief", K_BRIEF}};
  for (const auto& k : kKeep) {
    v = in[k.key];
    if (v.isNull()) continue;
    if (!v.is<bool>()) { err = String(k.key) + ": true or false"; return 400; }
    s.keep = v.as<bool>() ? (uint8_t)(s.keep | k.bit) : (uint8_t)(s.keep & ~k.bit);
  }
  if (!valid(s)) { err = "mode: not valid"; return 400; }
  save(s, source);
  return 0;
}

void set(bool o) {
  Settings s = settings();
  uint8_t m = o ? M_ALWAYS : M_OFF;
  if (s.mode == m) return;
  s.mode = m;
  save(s, "ZIGMon");
}

}  // namespace silent
}  // namespace gw
