// ZIGMon ESP32 Gateway - log ring buffer.
#include "core_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "core_mem.h"
#include "gw_config.h"

namespace gw {
namespace log {

static SemaphoreHandle_t g_mx = nullptr;
static LineSink g_sink = nullptr;   // (1.3.0) the persistent log
static char* g_ring = nullptr;    // lines x GW_LOG_LINE_LEN
static size_t g_lines = 0;        // capacity
static size_t g_len = GW_LOG_LINE_LEN;   // (1.5.1) a line in the ring: longer with PSRAM
static size_t g_next = 0;         // total lines written
static Level g_level = L_INFO;
static PrintedHook g_hook = nullptr;
static volatile bool g_clock = false;   // (1.0.2) local wall-clock time instead of the uptime
static volatile bool g_h12 = false;

void begin() {
  if (!g_mx) g_mx = xSemaphoreCreateMutex();
  if (!g_ring) {
    // 4x the lines when there is PSRAM: it costs nothing there.
    g_lines = havePsram() ? GW_LOG_LINES * 4 : GW_LOG_LINES;
#if GW_IS_LINUX
    g_lines = 5000;   // (Pi) RAM is plentiful (~1 MB); the journal keeps everything
#endif
    g_len = havePsram() ? GW_LOG_LINE_LEN_PSRAM : GW_LOG_LINE_LEN;
    g_ring = (char*)bigAlloc(g_lines * g_len);
    if (!g_ring) g_lines = 0;
  }
}

void setLevel(Level l) { g_level = l > L_DEBUG ? L_DEBUG : l; }
Level level() { return g_level; }
void setPrintedHook(PrintedHook h) { g_hook = h; }
void setClockFormat(bool useClock, bool h12) {
  g_clock = useClock;
  g_h12 = h12;
}

const char* levelName(Level l) {
  switch (l) {
    case L_ERROR: return "error";
    case L_WARN: return "warn";
    case L_INFO: return "info";
    case L_DEBUG: return "debug";
  }
  return "info";
}

bool parseLevel(const char* s, Level* out) {
  if (!s) return false;
  for (uint8_t i = 0; i <= L_DEBUG; i++) {
    if (strcmp(s, levelName((Level)i)) == 0) { *out = (Level)i; return true; }
  }
  return false;
}

void write(Level l, const char* tag, const char* fmt, ...) {
  if (l > g_level) return;
  static const char kL[] = "EWID";
  char line[GW_LOG_LINE_LEN_PSRAM];
  int n;
  time_t now = time(nullptr);
  if (g_clock && now >= (time_t)GW_CLOCK_VALID_FROM) {
    // Local time in the configured zone (the TZ variable), once the clock is set.
    struct tm lt;
    localtime_r(&now, &lt);
    if (g_h12) {
      int hh = lt.tm_hour % 12;
      n = snprintf(line, sizeof line, "%2d:%02d:%02d%c %c %s: ", hh ? hh : 12, lt.tm_min, lt.tm_sec,
                   lt.tm_hour < 12 ? 'a' : 'p', kL[l], tag);
    } else {
      n = snprintf(line, sizeof line, "%02d:%02d:%02d %c %s: ", lt.tm_hour, lt.tm_min, lt.tm_sec, kL[l], tag);
    }
  } else {
    unsigned long ms = millis();
    n = snprintf(line, sizeof line, "%6lu.%01lu %c %s: ", ms / 1000, (ms / 100) % 10, kL[l], tag);
  }
  if (n < 0) return;
  if ((size_t)n < sizeof line) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
  }
  // No control characters in the ring (a lock's notification bytes etc. come hex-encoded).
  for (char* p = line; *p; p++)
    if ((uint8_t)*p < 0x20) *p = ' ';

  if (g_mx) xSemaphoreTake(g_mx, portMAX_DELAY);
  if (g_ring && g_lines) {
    char* slot = g_ring + (g_next % g_lines) * g_len;
    memcpy(slot, line, g_len);
    slot[g_len - 1] = 0;
    g_next++;
  }
  Serial.print("\r");
  Serial.println(line);
  if (g_mx) xSemaphoreGive(g_mx);
  if (g_hook) g_hook();
  if (g_sink) g_sink(line);
}

void setLineSink(LineSink s) { g_sink = s; }

void tail(LineFn fn, void* ctx, size_t maxLines) {
  if (!g_ring || !g_lines) return;
  if (g_mx) xSemaphoreTake(g_mx, portMAX_DELAY);
  size_t have = g_next < g_lines ? g_next : g_lines;
  size_t n = have < maxLines ? have : maxLines;
  for (size_t i = g_next - n; i < g_next; i++) fn(g_ring + (i % g_lines) * g_len, ctx);
  if (g_mx) xSemaphoreGive(g_mx);
}

size_t since(LineFn fn, void* ctx, size_t from, size_t maxLines, size_t* first) {
  if (!g_ring || !g_lines) { if (first) *first = from; return from; }
  if (g_mx) xSemaphoreTake(g_mx, portMAX_DELAY);
  size_t oldest = g_next > g_lines ? g_next - g_lines : 0;
  size_t a = from < oldest || from > g_next ? oldest : from;   // gone from the ring, or a count from before a restart
  if (g_next - a > maxLines) a = g_next - maxLines;
  if (first) *first = a;
  for (size_t i = a; i < g_next; i++) fn(g_ring + (i % g_lines) * g_len, ctx);
  size_t next = g_next;
  if (g_mx) xSemaphoreGive(g_mx);
  return next;
}

}  // namespace log
}  // namespace gw
