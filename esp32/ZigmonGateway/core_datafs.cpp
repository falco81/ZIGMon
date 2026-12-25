// ZIGMon ESP32 Gateway - the data partition (see core_datafs.h).
#include "core_datafs.h"

#include "gw_config.h"
#if GW_WITH_DATAFS
#include <FFat.h>
#include <LittleFS.h>
#include <Preferences.h>

#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "core_config.h"
#include "core_events.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_partlogic.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace datafs {

namespace {

const char* const BASE = "/data";
const char* const LOG_NOW = "/log/gw.log";
const char* const LOG_OLD = "/log/gw.1.log";
const char* const QUEUE = "/saf/queue.log";
const size_t LOG_ROTATE = 256 * 1024;
const size_t LOG_BUF = 4096;
const uint32_t LOG_FLUSH_MS = 15000;
const size_t QUEUE_MAX = 512 * 1024;

enum class St : uint8_t { Off, Formatting, Mounted, Failed };

SemaphoreHandle_t g_mx = nullptr;
St g_st = St::Off;
bool g_on = false;              // the switch (NVS zgw "dfs_on")
bool g_fat = false;             // the partition is a FAT one (FFat), else LittleFS
char g_label[17] = "";
uint32_t g_partSize = 0;
fs::FS* g_fs = nullptr;
char g_err[80] = "";
char g_by[40] = "";

char* g_logBuf = nullptr;       // lines waiting for the flush
size_t g_logLen = 0;
uint32_t g_logDropped = 0;
uint32_t g_flushAt = 0;
volatile bool g_inLog = false;  // our own log lines while flushing are not queued again

void take() { if (g_mx) xSemaphoreTakeRecursive(g_mx, portMAX_DELAY); }
void give() { if (g_mx) xSemaphoreGiveRecursive(g_mx); }
struct Hold {
  Hold() { take(); }
  ~Hold() { give(); }
};

// The data partition: the first data partition with a file system subtype, "spiffs"/"ffat"/"littlefs" first.
const esp_partition_t* findPart() {
  static const char* const kLabels[] = {"spiffs", "ffat", "littlefs", "fat"};
  for (const char* l : kLabels) {
    const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, l);
    if (p && (p->subtype == ESP_PARTITION_SUBTYPE_DATA_FAT || p->subtype == ESP_PARTITION_SUBTYPE_DATA_SPIFFS ||
              (uint8_t)p->subtype == part::SUB_LITTLEFS))
      return p;
  }
  return nullptr;
}

void discover() {
  const esp_partition_t* p = findPart();
  if (!p) {
    g_label[0] = 0;
    g_partSize = 0;
    return;
  }
  copyStr(g_label, sizeof g_label, p->label);
  g_fat = p->subtype == ESP_PARTITION_SUBTYPE_DATA_FAT;
  g_partSize = p->size;
}

// ---- the file system, in the loop task --------------------------------------------------------------
bool mountNow(bool format) {
  if (!g_label[0]) {
    copyStr(g_err, sizeof g_err, "this partition table has no data partition");
    return false;
  }
  bool ok;
  if (g_fat) {
    if (format) {
      FFat.end();
      if (!FFat.format(FFAT_WIPE_QUICK, g_label)) {
        copyStr(g_err, sizeof g_err, "FAT: the format failed");
        return false;
      }
    }
    ok = FFat.begin(false, BASE, 4, g_label);
    g_fs = ok ? (fs::FS*)&FFat : nullptr;
  } else {
    if (format) {
      LittleFS.begin(false, BASE, 4, g_label);   // for its label: format() works on it
      LittleFS.end();
      if (!LittleFS.format()) {
        copyStr(g_err, sizeof g_err, "LittleFS: the format failed");
        return false;
      }
    }
    ok = LittleFS.begin(false, BASE, 4, g_label);
    g_fs = ok ? (fs::FS*)&LittleFS : nullptr;
  }
  if (!ok) {
    snprintf(g_err, sizeof g_err, "%s on %s: does not mount (switch it on again to format it)", g_fat ? "FAT" : "LittleFS", g_label);
    return false;
  }
  g_fs->mkdir("/log");
  g_fs->mkdir("/saf");
  g_fs->mkdir("/blob");
  g_err[0] = 0;
  return true;
}

void unmountNow() {
  if (g_fat) FFat.end();
  else LittleFS.end();
  g_fs = nullptr;
}

// ---- the queue's backend: one file ---------------------------------------------------------------------
class FileBackend : public saf::Backend {
 public:
  size_t size() override {
    if (!g_fs) return 0;
    File f = g_fs->open(QUEUE, "r");
    if (!f) return 0;
    size_t n = f.size();
    f.close();
    return n;
  }
  size_t read(size_t off, char* buf, size_t n) override {
    if (!g_fs) return 0;
    File f = g_fs->open(QUEUE, "r");
    if (!f) return 0;
    size_t got = 0;
    if (f.seek(off)) got = f.read((uint8_t*)buf, n);
    f.close();
    return got;
  }
  bool append(const char* data, size_t n) override {
    if (!g_fs) return false;
    File f = g_fs->open(QUEUE, "a");
    if (!f) return false;
    bool ok = f.write((const uint8_t*)data, n) == n;
    f.close();
    return ok;
  }
  bool keepFrom(size_t off) override {
    if (!g_fs) return false;
    File in = g_fs->open(QUEUE, "r");
    if (!in) return false;
    File out = g_fs->open("/saf/queue.tmp", "w");
    if (!out) { in.close(); return false; }
    uint8_t* buf = bigScratch<uint8_t, 1024>();   // (1.3.0, RAM) in PSRAM, not in .bss
    bool ok = buf && in.seek(off);
    while (ok) {
      size_t n = in.read(buf, 1024);
      if (!n) break;
      ok = out.write(buf, n) == n;
    }
    in.close();
    out.close();
    if (!ok) { g_fs->remove("/saf/queue.tmp"); return false; }
    g_fs->remove(QUEUE);
    return g_fs->rename("/saf/queue.tmp", QUEUE);
  }
  void clear() override {
    if (g_fs) g_fs->remove(QUEUE);
  }
};
FileBackend g_backend;
saf::Queue g_queue;
bool g_flushedRing = false;     // the RAM ring's undelivered events went into the queue when ZIGMon left

// ---- the events tap (core_events.h): with the gateway lock held ---------------------------------------
void appendEventJson(String& j, uint32_t seq, uint32_t at, const char* entity, const char* what, const char* job,
                     const char* state, const char* extra) {
  j = "{\"seq\":";
  j += seq;
  j += ",\"boot\":\"";
  j += bootId();
  j += "\"";
  const bool gw = strcmp(entity, "gateway") == 0;
  if (!gw) {
    j += ",\"entity\":\"";
    j += entity;
    j += "\",\"state\":";
    j += state && *state ? state : "null";
  } else if (state && strlen(state) > 2) {   // a gateway event's keys beside seq/what (ir_received ...)
    j += ",";
    j += String(state + 1).substring(0, strlen(state) - 2);
  }
  j += ",\"what\":\"";
  j += what;
  j += "\"";
  if (job && *job) {
    j += ",\"job\":\"";
    j += job;
    j += "\"";
  }
  if (at) {
    j += ",\"at\":";
    j += at;
  }
  if (extra && strlen(extra) > 2) {
    j += ",";
    j += String(extra + 1).substring(0, strlen(extra) - 2);
  }
  j += ",\"replayed\":true}";
}

void enqueue(uint32_t seq, uint32_t at, const char* entity, const char* what, const char* job, const char* state,
             const char* extra) {
  if (!saf::keep(what)) return;
  String j;
  appendEventJson(j, seq, at, entity, what, job, state, extra);
  Hold h;
  if (g_st == St::Mounted) g_queue.push(j.c_str());
}

void onEvent(uint32_t seq, uint32_t at, const char* entity, const char* what, const char* job, const char* state,
             const char* extra) {
  if (g_st != St::Mounted || !zigmonAway()) {
    g_flushedRing = false;
    return;
  }
  if (!g_flushedRing) {
    // ZIGMon is away since its last poll: what it had not fetched by then goes first
    g_flushedRing = true;
    events::replayAfter(events::lastPollAfter(), seq, enqueue);
  }
  enqueue(seq, at, entity, what, job, state, extra);
}

// ---- the log -----------------------------------------------------------------------------------------
void flushLog() {
  if (!g_logBuf) return;
  char* out = bigScratch<char, LOG_BUF>();   // (1.3.0, RAM) in PSRAM, not in .bss
  if (!out) return;   // kept in the RAM buffer for the next flush
  size_t n;
  {
    Hold h;
    n = g_logLen;
    if (!n) return;
    memcpy(out, g_logBuf, n);
    g_logLen = 0;
  }
  if (g_st != St::Mounted) return;
  Hold h;
  g_inLog = true;
  File f = g_fs->open(LOG_NOW, "a");
  if (f) {
    f.write((const uint8_t*)out, n);
    size_t sz = f.size();
    f.close();
    if (sz > LOG_ROTATE) {
      g_fs->remove(LOG_OLD);
      g_fs->rename(LOG_NOW, LOG_OLD);
    }
  }
  g_inLog = false;
}

void saveSwitch(bool on) {
  Preferences p;
  if (p.begin(GW_NVS_NAMESPACE, false)) {
    p.putBool("dfs_on", on);
    p.end();
  }
}

bool g_formatQueued = false;

}  // namespace

void begin() {
  if (!g_mx) g_mx = xSemaphoreCreateRecursiveMutex();
  discover();
  Preferences p;
  if (p.begin(GW_NVS_NAMESPACE, true)) {
    g_on = p.getBool("dfs_on", false);
    p.end();
  }
  if (!g_on) {
    LOGI("datafs", "the data partition (%s) is not used", g_label[0] ? g_label : "none");
    return;
  }
  g_logBuf = (char*)bigAlloc(LOG_BUF);
  if (mountNow(false)) {
    g_st = St::Mounted;
    g_queue.open(&g_backend, QUEUE_MAX);
    LOGI("datafs", "%s on %s mounted: %u KB used of %u KB; %u event(s) waiting for ZIGMon", fsName(), g_label,
         (unsigned)(g_fat ? FFat.usedBytes() / 1024 : LittleFS.usedBytes() / 1024),
         (unsigned)(g_fat ? FFat.totalBytes() / 1024 : LittleFS.totalBytes() / 1024), (unsigned)g_queue.count());
  } else {
    g_st = St::Failed;
    LOGE("datafs", "%s", g_err);
  }
  events::setTap(onEvent);
  log::setLineSink(logLine);
}

void loop() {
  if (g_formatQueued) {
    g_formatQueued = false;
    LOGW("datafs", "formatting %s as %s (asked by %s): its contents are erased", g_label, g_fat ? "FAT" : "LittleFS", g_by);
    bool ok = mountNow(true);
    {
      Hold h;
      if (ok) {
        g_st = St::Mounted;
        g_queue.open(&g_backend, QUEUE_MAX);
      } else {
        g_st = St::Failed;
      }
    }
    if (ok) {
      if (!g_logBuf) g_logBuf = (char*)bigAlloc(LOG_BUF);
      events::setTap(onEvent);
      log::setLineSink(logLine);
      LOGI("datafs", "%s on %s ready: the log, the event queue and the learned codes are kept there", fsName(), g_label);
    } else {
      LOGE("datafs", "%s", g_err);
    }
  }
  uint32_t now = (uint32_t)millis();
  if (g_st == St::Mounted && (now - g_flushAt >= LOG_FLUSH_MS || g_logLen > LOG_BUF * 3 / 4)) {
    g_flushAt = now;
    flushLog();
  }
}

bool enabled() { return g_on; }
bool mounted() { return g_st == St::Mounted; }
const char* state() {
  switch (g_st) {
    case St::Formatting: return "formatting";
    case St::Mounted: return "mounted";
    case St::Failed: return "failed";
    default: return "off";
  }
}
const char* fsName() { return g_label[0] ? (g_fat ? "FAT" : "LittleFS") : ""; }
const char* label() { return g_label; }

int setEnabled(bool on, const char* confirm, const char* by, String& err) {
  discover();
  if (on) {
    if (!g_label[0]) { err = "this partition table has no data partition"; return 409; }
    if (g_st == St::Mounted) return 0;
    if (!confirm || strcmp(confirm, "erase") != 0) {
      err = "type erase to confirm: the partition's contents are erased";
      return 400;
    }
    g_on = true;
    saveSwitch(true);
    copyStr(g_by, sizeof g_by, by ? by : "?");
    Hold h;
    g_st = St::Formatting;
    g_formatQueued = true;
    return 0;
  }
  if (!g_on && g_st == St::Off) return 0;
  flushLog();
  events::setTap(nullptr);
  log::setLineSink(nullptr);
  {
    Hold h;
    if (g_st == St::Mounted) unmountNow();
    g_st = St::Off;
    g_on = false;
  }
  saveSwitch(false);
  LOGI("datafs", "the data partition is not used any more (%s)", by ? by : "?");
  return 0;
}

void toJson(JsonObject o) {
  discover();
  o["label"] = g_label;
  o["fs"] = fsName();
  o["size"] = g_partSize;
  o["enabled"] = g_on;
  o["state"] = state();
  if (g_err[0] && g_st == St::Failed) o["error"] = g_err;
  if (g_st != St::Mounted) return;
  Hold h;
  o["total"] = (uint32_t)(g_fat ? FFat.totalBytes() : LittleFS.totalBytes());
  o["used"] = (uint32_t)(g_fat ? FFat.usedBytes() : LittleFS.usedBytes());
  o["log_bytes"] = (uint32_t)logBytes();
  JsonObject q = o["queue"].to<JsonObject>();
  q["count"] = (uint32_t)g_queue.count();
  q["bytes"] = (uint32_t)g_queue.bytes();
  q["dropped"] = g_queue.dropped();
  q["first"] = g_queue.firstRid();
  q["last"] = g_queue.lastRid();
  q["away"] = zigmonAway();
}

// ---- the log -------------------------------------------------------------------------------------------
void logLine(const char* line) {
  if (!g_logBuf || g_st != St::Mounted || g_inLog) return;
  char stamp[32] = "";
  time_t now = time(nullptr);
  if (now >= (time_t)GW_CLOCK_VALID_FROM) {   // the date (the line carries the time of day)
    struct tm lt;
    localtime_r(&now, &lt);
    snprintf(stamp, sizeof stamp, "%04d-%02d-%02d ", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
  }
  size_t a = strlen(stamp), b = strlen(line);
  Hold h;
  if (g_logLen + a + b + 1 > LOG_BUF) { g_logDropped++; return; }
  memcpy(g_logBuf + g_logLen, stamp, a);
  memcpy(g_logBuf + g_logLen + a, line, b);
  g_logBuf[g_logLen + a + b] = '\n';
  g_logLen += a + b + 1;
}

size_t logBytes() {
  if (g_st != St::Mounted) return 0;
  Hold h;
  size_t n = 0;
  for (const char* p : {LOG_OLD, LOG_NOW}) {
    File f = g_fs->open(p, "r");
    if (f) { n += f.size(); f.close(); }
  }
  return n;
}

size_t logRead(size_t off, uint8_t* buf, size_t n) {
  if (g_st != St::Mounted) return 0;
  Hold h;
  for (const char* p : {LOG_OLD, LOG_NOW}) {
    File f = g_fs->open(p, "r");
    if (!f) continue;
    size_t sz = f.size();
    if (off < sz) {
      size_t got = f.seek(off) ? f.read(buf, n) : 0;
      f.close();
      return got;
    }
    off -= sz;
    f.close();
  }
  return 0;
}

void logClear() {
  if (g_st != St::Mounted) return;
  Hold h;
  g_fs->remove(LOG_OLD);
  g_fs->remove(LOG_NOW);
}

// ---- store-and-forward ------------------------------------------------------------------------------
saf::Queue* queue() { return g_st == St::Mounted ? &g_queue : nullptr; }
void lock() { take(); }
void unlock() { give(); }

bool zigmonAway() {
  if (!config::paired()) return false;
  uint32_t p = events::lastPollS();
  return (p ? monoS() - p : monoS()) > AWAY_S;
}

size_t queued() {
  Hold h;
  return g_st == St::Mounted ? g_queue.count() : 0;
}

// ---- blobs ------------------------------------------------------------------------------------------------
static bool blobPath(const char* ns, const char* key, char* out, size_t cap) {
  if (!isSlug(ns, 15) || !isSlug(key, 15)) return false;
  snprintf(out, cap, "/blob/%s/%s", ns, key);
  return true;
}

bool blobPut(const char* ns, const char* key, const void* data, size_t n) {
  char p[48];
  if (g_st != St::Mounted || !blobPath(ns, key, p, sizeof p)) return false;
  Hold h;
  char dir[24];
  snprintf(dir, sizeof dir, "/blob/%s", ns);
  g_fs->mkdir(dir);
  char tmp[52];
  snprintf(tmp, sizeof tmp, "%s.tmp", p);
  File f = g_fs->open(tmp, "w");
  if (!f) return false;
  bool ok = f.write((const uint8_t*)data, n) == n;
  f.close();
  if (!ok) { g_fs->remove(tmp); return false; }
  g_fs->remove(p);
  return g_fs->rename(tmp, p);
}

size_t blobGet(const char* ns, const char* key, void* buf, size_t cap) {
  char p[48];
  if (g_st != St::Mounted || !blobPath(ns, key, p, sizeof p)) return 0;
  Hold h;
  File f = g_fs->open(p, "r");
  if (!f) return 0;
  size_t n = f.size();
  if (n > cap) { f.close(); return 0; }
  size_t got = f.read((uint8_t*)buf, n);
  f.close();
  return got == n ? n : 0;
}

bool blobRemove(const char* ns, const char* key) {
  char p[48];
  if (g_st != St::Mounted || !blobPath(ns, key, p, sizeof p)) return false;
  Hold h;
  return g_fs->remove(p);
}

size_t freeBytes() {
  if (g_st != St::Mounted) return 0;
  Hold h;
  size_t t = g_fat ? FFat.totalBytes() : LittleFS.totalBytes(), u = g_fat ? FFat.usedBytes() : LittleFS.usedBytes();
  return t > u ? t - u : 0;
}

}  // namespace datafs
}  // namespace gw

#else  // GW_WITH_DATAFS: (1.12.0) no data partition in this image (the WROOM-32's 4 MB): always off, nothing stored

#include "core_config.h"
#include "core_events.h"
#include "core_sys.h"

namespace gw {
namespace datafs {

void begin() {}
void loop() {}
bool enabled() { return false; }
bool mounted() { return false; }
const char* state() { return "off"; }
const char* fsName() { return ""; }
const char* label() { return ""; }
int setEnabled(bool on, const char*, const char*, String& err) {
  if (!on) return 0;
  err = "this partition table has no data partition";
  return 409;
}
void toJson(JsonObject o) {
  o["label"] = "";
  o["fs"] = "";
  o["size"] = 0;
  o["enabled"] = false;
  o["state"] = "off";
}
void logLine(const char*) {}
size_t logBytes() { return 0; }
size_t logRead(size_t, uint8_t*, size_t) { return 0; }
void logClear() {}
saf::Queue* queue() { return nullptr; }
void lock() {}
void unlock() {}
bool zigmonAway() {
  if (!config::paired()) return false;
  uint32_t p = events::lastPollS();
  return (p ? monoS() - p : monoS()) > AWAY_S;
}
size_t queued() { return 0; }
bool blobPut(const char*, const char*, const void*, size_t) { return false; }
size_t blobGet(const char*, const char*, void*, size_t) { return 0; }
bool blobRemove(const char*, const char*) { return false; }
size_t freeBytes() { return 0; }

}  // namespace datafs
}  // namespace gw

#endif  // GW_WITH_DATAFS
