// ZIGMon ESP32 Gateway - system basics.
#include "core_sys.h"

#include <sys/time.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_system.h"
#include <Preferences.h>
#include <stdio.h>
#if __has_include("esp_mac.h")
#  include "esp_mac.h"      // IDF 5 (core 3.x)
#else
#  include "esp_system.h"   // IDF 4.4 (core 2.x)
#endif

#include "core_config.h"
#include "core_crypto.h"
#include "core_https.h"
#include "core_log.h"
#include "core_net.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {

static SemaphoreHandle_t g_lock = nullptr;

void lockInit() {
  if (!g_lock) g_lock = xSemaphoreCreateRecursiveMutex();
}

// (1.3.0) The one lock is held for moments. Held two minutes means it will never come back (a task that ended
// holding it froze an SLZB-06Mg26U: no web, no network, no watchdog): the gateway notes it and restarts itself,
// and System shows "Last reset: the gateway froze ..." after the start (health::begin reads the note).
Guard::Guard() {
  if (xSemaphoreTakeRecursive(g_lock, pdMS_TO_TICKS(GW_LOCK_STUCK_MS)) == pdTRUE) return;
  printf("\n[gw] the gateway lock was not free for %u s: restarting\n", (unsigned)(GW_LOCK_STUCK_MS / 1000));
  Preferences p;
  if (p.begin("zgw_health", false)) {
    p.putUChar("stuck", 1);
    p.end();
  }
  esp_restart();
}
Guard::~Guard() { xSemaphoreGiveRecursive(g_lock); }

uint32_t monoS() { return (uint32_t)(esp_timer_get_time() / 1000000LL) + 1; }

uint32_t nowUnix() {
  time_t t = time(nullptr);
  return t > 0 ? (uint32_t)t : 0;
}

bool clockSet() { return nowUnix() >= GW_CLOCK_VALID_FROM; }

void setClock(uint32_t t, const char* source) {
  struct timeval tv;
  tv.tv_sec = (time_t)t;
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);
  LOGI("time", "clock set from %s: %lu", source, (unsigned long)t);
}

static char g_id[13], g_tail[7], g_boot[9];

static void identityInit() {
  if (g_id[0]) return;
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  toHex(mac, 6, g_id);
  memcpy(g_tail, g_id + 6, 7);
  crypto::randomHex(g_boot, 4);
}

const char* gatewayId() { identityInit(); return g_id; }
const char* macTail() { identityInit(); return g_tail; }
const char* bootId() { identityInit(); return g_boot; }

const char* chipModel() {
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  return "esp32s3";
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  return "esp32c3";
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
  return "esp32c5";
#elif defined(CONFIG_IDF_TARGET_ESP32)
  return "esp32";
#elif defined(CONFIG_IDF_TARGET)
  return CONFIG_IDF_TARGET;  // e.g. "esp32c6": not in the contract's list, shown as-is
#else
  return "esp32";
#endif
}

static volatile Deferred g_def = Deferred::None;
static volatile uint32_t g_defAt = 0;

void defer(Deferred what, uint32_t delayMs) {
  // A factory reset or reboot outranks a pending Wi-Fi change.
  if (g_def == Deferred::FactoryReset) return;
  if (g_def == Deferred::Reboot && what != Deferred::FactoryReset) return;
  g_def = what;
  g_defAt = millis() + delayMs;
}

void runDeferred() {
  if (g_def == Deferred::None || (int32_t)(millis() - g_defAt) < 0) return;
  Deferred d = g_def;
  g_def = Deferred::None;
  switch (d) {
    case Deferred::Reboot:
      LOGW("sys", "rebooting");
      delay(100);
      ESP.restart();
      break;
    case Deferred::FactoryReset:
      config::factoryReset();  // erases NVS and reboots; does not return
      break;
    case Deferred::WifiApply:
      net::apply();
      https::applyRedirect();
      break;
    case Deferred::MdnsRestart:
      net::restartMdns();
      break;
    case Deferred::RedirectApply:
      https::applyRedirect();
      break;
    case Deferred::None:
      break;
  }
}

}  // namespace gw

// (1.12.0) The classic ESP32-WROOM-32 build: its IRAM (128 KB) is full of Wi-Fi, Bluetooth Classic and the code the
// Arduino core's PSRAM cache workaround keeps there - libc's localtime_r among it (newlib's own lcltime_r.o, 657 bytes,
// placed in IRAM by the core's linker script). This one is the same computation (newlib's lcltime_r.c: the zone that
// tzset() parsed, its DST limits for the year) and stays in flash; every caller is unchanged. Other boards: newlib's.
#if GW_IS_WROOM32 && defined(ESP_PLATFORM) && defined(__XTENSA__)   // (the device build: not the host syntax check)
extern "C" {
#include <sys/_tz_structs.h>   // no extern "C" of its own
int __tzcalc_limits(int year);
}
extern "C" struct tm* localtime_r(const time_t* __restrict tp, struct tm* __restrict res) {
  tzset();
  __tzinfo_type* const tz = __gettzinfo();
  struct tm u;
  gmtime_r(tp, &u);
  const int year = u.tm_year + 1900;
  int isdst = 0;
  if (_daylight) {
    if (year == tz->__tzyear || __tzcalc_limits(year))
      isdst = tz->__tznorth ? (*tp >= tz->__tzrule[0].change && *tp < tz->__tzrule[1].change)
                            : (*tp >= tz->__tzrule[0].change || *tp < tz->__tzrule[1].change);
    else
      isdst = -1;
  }
  const long offset = isdst == 1 ? tz->__tzrule[1].offset : tz->__tzrule[0].offset;
  const time_t local = *tp - (time_t)offset;
  gmtime_r(&local, res);
  res->tm_isdst = isdst;
  return res;
}
#endif
