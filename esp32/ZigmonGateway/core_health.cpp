// ZIGMon ESP32 Gateway - health and recovery (see core_health.h).
#include "core_health.h"

#include "esp_timer.h"

#include <Preferences.h>
#include <time.h>

#include "core_config.h"
#include "core_log.h"
#include "core_net.h"
#include "core_netcfg.h"
#include "core_signal.h"
#include "core_sys.h"
#include "core_util.h"
#include "esp_system.h"
#include "health_logic.h"
#include "irrf_common.h"

namespace gw {
namespace health {

namespace {

const char* const NS = "zgw_health";

struct CfgRec {
  uint8_t ver;   // 1
  uint8_t weeklyOn, days;
  uint16_t minute;
  uint8_t watch;
  uint16_t watchMin;
};

Weekly g_week = {false, 1u << 0, 4 * 60};       // off; Sundays 04:00 when switched on
Watchdog g_wd = {W_OFF, 30};
bool g_safe = false;
uint8_t g_early = 0;
char g_reason[96] = "";
const char* g_resetName = "";
uint8_t g_streak = 0;
uint32_t g_lastSlot = 0;
bool g_stableDone = false;
uint32_t g_missingSince = 0;     // monoS() when what the watchdog watches went missing (0: it is there)
uint32_t g_lastCheck = 0;

uint8_t resetKind(esp_reset_reason_t r, const char** name) {
  switch (r) {
    case ESP_RST_POWERON: *name = "power on"; return RK_POWER;
    case ESP_RST_EXT: *name = "reset pin"; return RK_POWER;
    case ESP_RST_SW: *name = "restart"; return RK_SOFTWARE;
    case ESP_RST_PANIC: *name = "a crash (panic)"; return RK_CRASH;
    case ESP_RST_INT_WDT: *name = "the interrupt watchdog"; return RK_CRASH;
    case ESP_RST_TASK_WDT: *name = "the task watchdog"; return RK_CRASH;
    case ESP_RST_WDT: *name = "a watchdog"; return RK_CRASH;
    case ESP_RST_BROWNOUT: *name = "a brown-out (the power dipped)"; return RK_CRASH;
    case ESP_RST_DEEPSLEEP: *name = "deep sleep"; return RK_OTHER;
    default: *name = "unknown"; return RK_OTHER;
  }
}

void saveCfg() {
  CfgRec r{1, (uint8_t)(g_week.on ? 1 : 0), g_week.days, g_week.minute, g_wd.what, g_wd.minutes};
  Preferences p;
  if (!p.begin(NS, false)) return;
  p.putBytes("cfg", &r, sizeof r);
  p.end();
}

void putBoot(const BootRecord& b) {
  Preferences p;
  if (!p.begin(NS, false)) return;
  uint8_t v[2] = {b.early, (uint8_t)(b.running ? 1 : 0)};
  p.putBytes("boot", v, 2);
  p.end();
}

}  // namespace

void begin() {
  Preferences p;
  BootRecord last = {0, false};
  if (p.begin(NS, true)) {
    CfgRec r;
    if (p.getBytesLength("cfg") == sizeof r && p.getBytes("cfg", &r, sizeof r) == sizeof r && r.ver == 1) {
      g_week.on = r.weeklyOn == 1;
      g_week.days = r.days & 0x7F;
      g_week.minute = r.minute < 1440 ? r.minute : 240;
      g_wd.what = r.watch <= W_ZIGMON ? r.watch : (uint8_t)W_OFF;
      g_wd.minutes = r.watchMin >= 5 && r.watchMin <= 1440 ? r.watchMin : 30;
    }
    uint8_t v[2];
    if (p.getBytesLength("boot") == 2 && p.getBytes("boot", v, 2) == 2) last = BootRecord{v[0], v[1] == 1};
    g_streak = p.getUChar("wd", 0);
    g_lastSlot = p.getUInt("slot", 0);
    p.end();
  }
  uint8_t kind = resetKind(esp_reset_reason(), &g_resetName);
  {   // (1.3.0) core_sys's Guard restarted the gateway: its lock was held for minutes (a frozen gateway)
    Preferences q;
    if (q.begin(NS, false)) {
      if (q.getUChar("stuck", 0)) {
        q.remove("stuck");
        g_resetName = "the gateway froze (its lock held for 2 minutes) and restarted itself";
        kind = RK_CRASH;
      }
      q.end();
    }
  }
  BootRecord now = onBoot(last, kind, &g_safe);
  g_early = now.early;
  putBoot(now);
  if (g_safe) {
    snprintf(g_reason, sizeof g_reason, "the last %u starts ended within a minute, the last by %s", (unsigned)now.early, g_resetName);
    LOGE("health", "SAFE MODE: %s. Only the network and the web UI run; the modules stay off.", g_reason);
  } else if (kind == RK_CRASH) {
    LOGW("health", "the last start ended by %s", g_resetName);
  }
}

bool safeMode() { return g_safe; }
const char* lastReset() { return g_resetName; }
const char* safeReason() { return g_reason; }

void leaveSafeMode(const char* by) {
  putBoot(BootRecord{0, false});
  LOGW("health", "safe mode left by %s: restarting normally", by ? by : "?");
  defer(Deferred::Reboot, 1000);
}

void loop() {
  uint32_t up = monoS();
  // (1.15.9) how long THIS start has run - not monoS(), which on a Raspberry Pi is the Pi's own uptime (a service that
  // crashed at its start counted as stable at once, so its safe mode never came)
  const uint32_t ranS = (uint32_t)(esp_timer_get_time() / 1000000LL);
  if (!g_stableDone && ranS >= STABLE_S) {
    g_stableDone = true;
    if (!g_safe) putBoot(onStable(BootRecord{g_early, true}));   // safe mode stays until it is left
  }
  if (up - g_lastCheck < 5) return;
  g_lastCheck = up;
  Guard g;
  // the weekly reboot
  if (g_week.on && clockSet()) {
    time_t t = (time_t)nowUnix();
    struct tm lt;
    localtime_r(&t, &lt);
    uint32_t day = (uint32_t)(netcfg::civilToEpoch(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, 0, 0, 0) / 86400);
    uint32_t slot = 0;
    if (weeklyDue(g_week, true, lt.tm_wday, lt.tm_hour * 60 + lt.tm_min, day, up, g_lastSlot, &slot)) {
      g_lastSlot = slot;
      Preferences p;
      if (p.begin(NS, false)) {
        p.putUInt("slot", slot);
        p.end();
      }
      LOGW("health", "the weekly reboot");
      defer(Deferred::Reboot, 1000);
      return;
    }
  }
  // the connectivity watchdog
  if (g_wd.what == W_OFF) { g_missingSince = 0; return; }
  bool there;
  if (g_wd.what == W_NETWORK) there = net::connected();
  else {
    uint32_t ago = signal::zigmonAgoS();
    there = !config::paired() || (ago != 0xFFFFFFFFu && ago < 120);
  }
  if (there) {
    g_missingSince = 0;
    if (g_streak) {
      g_streak = 0;
      Preferences p;
      if (p.begin(NS, false)) {
        p.putUChar("wd", 0);
        p.end();
      }
    }
    return;
  }
  if (!g_missingSince) g_missingSince = up;
  if (watchDue(g_wd, up - g_missingSince + 1, g_streak)) {
    Preferences p;
    if (p.begin(NS, false)) {
      p.putUChar("wd", (uint8_t)(g_streak < 30 ? g_streak + 1 : 30));
      p.end();
    }
    LOGW("health", "watchdog: no %s for %lu min: rebooting", g_wd.what == W_NETWORK ? "network" : "ZIGMon",
         (unsigned long)((up - g_missingSince) / 60));
    defer(Deferred::Reboot, 1000);
    g_missingSince = up;
  }
}

// ---- settings --------------------------------------------------------------------------------------------
void schema(JsonObject s) {
  JsonArray f = s["settings"].to<JsonArray>();
  irrf::fieldOut(f, "weekly_reboot", "Weekly reboot", "bool", "Off by default. Restarts the gateway once a week (it needs the clock)");
  JsonObject o = irrf::fieldOut(f, "reboot_days", "On", "text", "daily, weekdays, weekend or sun,mon,... (Sunday by default)");
  o["max"] = 27;
  o = irrf::fieldOut(f, "reboot_at", "At", "text", "HH:MM, local time");
  o["max"] = 5;
  o = irrf::fieldOut(f, "watchdog", "Connectivity watchdog", "select",
                     "Off by default. Restarts the gateway when the network, or ZIGMon, has been missing for a while; "
                     "the wait doubles after each restart that did not help (up to a day)");
  JsonArray w = o["options"].to<JsonArray>();
  irrf::optionOut(w, "off", "Off");
  irrf::optionOut(w, "network", "No network");
  irrf::optionOut(w, "zigmon", "No ZIGMon");
  o = irrf::fieldOut(f, "watchdog_min", "After", "number", nullptr);
  o["min"] = 5;
  o["max"] = 1440;
  o["unit"] = "min";
}

static void daysText(uint8_t days, char* out, size_t cap) {
  static const char* const k[7] = {"sun", "mon", "tue", "wed", "thu", "fri", "sat"};
  if ((days & 0x7F) == 0x7F) { snprintf(out, cap, "daily"); return; }
  if (days == 0x3E) { snprintf(out, cap, "weekdays"); return; }
  if (days == 0x41) { snprintf(out, cap, "weekend"); return; }
  size_t n = 0;
  out[0] = 0;
  for (int i = 0; i < 7; i++)
    if (days & (1u << i)) n += (size_t)snprintf(out + n, n < cap ? cap - n : 0, "%s%s", n ? "," : "", k[i]);
}

void get(JsonObject v) {
  v["weekly_reboot"] = g_week.on;
  char d[32], t[12];
  daysText(g_week.days, d, sizeof d);
  v["reboot_days"] = d;
  snprintf(t, sizeof t, "%02u:%02u", (unsigned)(g_week.minute / 60) % 24, (unsigned)(g_week.minute % 60));
  v["reboot_at"] = t;
  v["watchdog"] = watchName(g_wd.what);
  v["watchdog_min"] = g_wd.minutes;
}

int set(JsonObjectConst in, const char* by, String& err) {
  Weekly w = g_week;
  Watchdog wd = g_wd;
  if (!in["weekly_reboot"].isNull()) {
    if (!in["weekly_reboot"].is<bool>()) { err = "weekly_reboot: true or false"; return 400; }
    w.on = in["weekly_reboot"].as<bool>();
  }
  if (!in["reboot_days"].isNull()) {
    const char* s = in["reboot_days"] | "";
    static const char* const k[7] = {"sun", "mon", "tue", "wed", "thu", "fri", "sat"};
    uint8_t m = 0;
    if (!strcmp(s, "daily")) m = 0x7F;
    else if (!strcmp(s, "weekdays")) m = 0x3E;
    else if (!strcmp(s, "weekend")) m = 0x41;
    else {
      char buf[32];
      copyStr(buf, sizeof buf, s);
      for (char* p = strtok(buf, ", "); p; p = strtok(nullptr, ", ")) {
        int f = -1;
        for (int i = 0; i < 7; i++)
          if (!strcmp(p, k[i])) f = i;
        if (f < 0) { err = "reboot_days: daily, weekdays, weekend or sun,mon,..."; return 400; }
        m |= (uint8_t)(1u << f);
      }
    }
    if (!m) { err = "reboot_days: at least one day"; return 400; }
    w.days = m;
  }
  if (!in["reboot_at"].isNull()) {
    int h = -1, mi = -1;
    char extra;
    if (sscanf(in["reboot_at"] | "", "%d:%d%c", &h, &mi, &extra) != 2 || h < 0 || h > 23 || mi < 0 || mi > 59) {
      err = "reboot_at: HH:MM";
      return 400;
    }
    w.minute = (uint16_t)(h * 60 + mi);
  }
  if (!in["watchdog"].isNull()) {
    int x = parseWatch(in["watchdog"] | "");
    if (x < 0) { err = "watchdog: off, network or zigmon"; return 400; }
    wd.what = (uint8_t)x;
  }
  if (!in["watchdog_min"].isNull()) {
    long m;
    if (!irrf::jsonLong(in["watchdog_min"], &m) || m < 5 || m > 1440) { err = "watchdog_min: 5 to 1440"; return 400; }
    wd.minutes = (uint16_t)m;
  }
  g_week = w;
  g_wd = wd;
  g_missingSince = 0;
  saveCfg();
  LOGI("health", "settings changed by %s: weekly reboot %s, watchdog %s", by ? by : "?", w.on ? "on" : "off", watchName(wd.what));
  return 0;
}

void status(JsonObject out) {
  get(out["settings"].to<JsonObject>());
  out["safe_mode"] = g_safe;
  out["safe_reason"] = g_reason;
  out["last_reset"] = g_resetName;
  out["early_crashes"] = g_early;
  out["watchdog_streak"] = g_streak;
  uint32_t up = monoS();
  out["watchdog_missing_s"] = g_missingSince ? up - g_missingSince : 0;
  out["watchdog_wait_s"] = watchWaitS(g_wd, g_streak);
}

}  // namespace health
}  // namespace gw
