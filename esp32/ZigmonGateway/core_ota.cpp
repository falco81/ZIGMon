// ZIGMon ESP32 Gateway - firmware updates (see core_ota.h).
#include "core_ota.h"

#include <Preferences.h>

#include "esp_ota_ops.h"
#if __has_include("esp_app_desc.h")
#  include "esp_app_desc.h"      // IDF 5: esp_app_desc_t lives in esp_app_format
#endif

#include "core_ble.h"
#include "core_config.h"
#include "core_crypto.h"
#include "core_events.h"
#include "core_log.h"
#include "core_marker.h"
#include "core_mem.h"
#include "core_net.h"
#include "core_otalogic.h"
#include "core_partlogic.h"
#include "core_signal.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"

#if defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) || defined(CONFIG_APP_ROLLBACK_ENABLE)
#  define GW_OTA_BOOTLOADER_ROLLBACK 1
#else
#  define GW_OTA_BOOTLOADER_ROLLBACK 0
#endif

// ---- the marker (PROTOCOL.md 10.1) -------------------------------------------------------------
// In rodata, with external linkage, `used`, and read by markerText(): neither the compiler nor
// the linker's --gc-sections can drop it, so ZIGMon and the gateway find it in the exported .bin.
extern const gw::marker::Text gw_fw_marker;
__attribute__((used)) const gw::marker::Text gw_fw_marker =
    gw::marker::make(GW_FW_VERSION, GW_CHIP_NAME, GW_PROTOCOL_VERSION, GW_BUILD_UNIX, GW_MARKER_BOARD);

// Arduino's initArduino() confirms a pending-verify image at once unless this says "later"
// (only when the core's bootloader has rollback): the gateway confirms or reverts it itself.
extern "C" bool verifyRollbackLater() { return true; }

namespace gw {
namespace ota {

namespace {

const char* NS = "zgw_ota";      // NVS: the rollback flag, what each partition holds, the last outcome

enum class St : uint8_t { Idle, Receiving, Verifying, Rebooting };

struct OfferEntry {
  char version[18];
  char chip[12];
  char board[17];      // (Ethernet) "" = generic
  uint32_t build;
  uint32_t size;
  char sha[65];
  char notes[GW_OTA_NOTES_MAX + 1];
};

struct PartInfo {
  char version[18];
  uint32_t build;
  char chip[12];
  bool known;      // NVS has a record for it
  bool valid;
};

struct State {
  St st = St::Idle;
  By by = By::Zigmon;
  esp_ota_handle_t h = 0;
  bool open = false;                      // h is a live esp_ota handle
  const esp_partition_t* target = nullptr;
  crypto::Sha256 sha;
  Upload up;
  MarkerScanner scan;
  uint8_t want[32] = {0};
  char version[18] = {0};
  bool downgrade = false;
  uint32_t lastMono = 0;
  bool writing = false, abortPending = false;
  bool boardChecked = false;   // (Ethernet) the marker's board field was checked
  char abortWhy[96] = {0};
  RateBucket rate{GW_OTA_BURST, GW_OTA_RATE_PER_MIN};

  VerifyTimer verify;
  char confirmBy[48] = {0};
  bool revertQueued = false;
  uint32_t revertAtMs = 0;
  char revertWhy[64] = {0};

  bool lastSet = false, lastOk = false;
  char lastMsg[128] = {0};
  uint32_t lastAt = 0;

  OfferEntry* offer = nullptr;
  size_t offerN = 0;

  bool req = false;
  char reqVersion[18] = {0};
  uint32_t reqAt = 0, reqMono = 0;
};
State g;

const char* byName(By b) { return b == By::Web ? "web" : b == By::GitHub ? "github" : "zigmon"; }
const char* byWords(By b) { return b == By::Web ? "the web UI" : b == By::GitHub ? "GitHub" : "ZIGMon"; }

// ---- NVS ---------------------------------------------------------------------------------------

void getStr(Preferences& p, const char* k, char* buf, size_t cap) {
  buf[0] = 0;
  if (p.isKey(k) && p.getString(k, buf, cap) == 0) buf[0] = 0;
}

void infoKey(const esp_partition_t* part, char key[16]) {
  snprintf(key, 16, "i_%.13s", part ? part->label : "");
}

bool loadInfo(const esp_partition_t* part, PartInfo* out) {
  memset(out, 0, sizeof *out);
  if (!part) return false;
  Preferences p;
  if (!p.begin(NS, true)) return false;
  char key[16], rec[64];
  infoKey(part, key);
  getStr(p, key, rec, sizeof rec);
  p.end();
  // "1.0.3|1764400000|esp32s3|1"
  char* f[4] = {rec, nullptr, nullptr, nullptr};
  int k = 1;
  for (char* c = rec; *c && k < 4; c++)
    if (*c == '|') { *c = 0; f[k++] = c + 1; }
  if (k != 4 || !parseVersion(f[0], nullptr)) return false;
  copyStr(out->version, sizeof out->version, f[0]);
  parseU32(f[1], &out->build);
  copyStr(out->chip, sizeof out->chip, f[2]);
  out->valid = f[3][0] == '1';
  out->known = true;
  return true;
}

void saveInfo(const esp_partition_t* part, const char* version, uint32_t build, const char* chip, bool valid) {
  if (!part) return;
  PartInfo now;
  if (loadInfo(part, &now) && strcmp(now.version, version) == 0 && now.build == build && now.valid == valid) return;
  char key[16], rec[64];
  infoKey(part, key);
  snprintf(rec, sizeof rec, "%s|%lu|%s|%c", version, (unsigned long)build, chip, valid ? '1' : '0');
  Preferences p;
  if (!p.begin(NS, false)) return;
  p.putString(key, rec);
  p.end();
}

void setValid(const esp_partition_t* part, bool valid) {
  PartInfo i;
  if (loadInfo(part, &i)) saveInfo(part, i.version, i.build, i.chip, valid);
}

void setTry(const char* tryLabel, const char* prevLabel) {
  Preferences p;
  if (!p.begin(NS, false)) return;
  if (tryLabel) {
    p.putString("try", tryLabel);
    p.putString("prev", prevLabel ? prevLabel : "");
    p.putUChar("boots", 0);
  } else {
    p.remove("try");
    p.remove("prev");
    p.remove("boots");
  }
  p.end();
}

void setLast(bool ok, const char* msg) {
  g.lastSet = true;
  g.lastOk = ok;
  copyStr(g.lastMsg, sizeof g.lastMsg, msg);
  g.lastAt = clockSet() ? nowUnix() : 0;
  Preferences p;
  if (!p.begin(NS, false)) return;
  p.putBool("l_ok", ok);
  p.putString("l_msg", g.lastMsg);
  p.putUInt("l_at", g.lastAt);
  p.end();
  if (ok) LOGI("ota", "%s", msg);
  else LOGW("ota", "%s", msg);
}

// ---- partitions -----------------------------------------------------------------------------------

const esp_partition_t* running() { return esp_ota_get_running_partition(); }
const esp_partition_t* other() { return esp_ota_get_next_update_partition(nullptr); }

// (1.3.0) the other slot's image: ours or another firmware's (core_ota.h, OtherSlot)
struct OtherScan {
  bool checked = false;
  bool image = false;
  bool ours = false;
  uint32_t len = 0;
  const esp_partition_t* part = nullptr;
  char version[33] = {0};
};
OtherScan g_other;
bool readSlot(void* ctx, uint32_t off, void* buf, size_t n) {
  return esp_partition_read((const esp_partition_t*)ctx, off, buf, n) == ESP_OK;
}
void scanOther() {
  OtherScan s;
  s.checked = true;
  const esp_partition_t* o = other();
  if (o && o != esp_ota_get_running_partition()) {
    s.part = o;
    s.len = part::imageSize(readSlot, const_cast<esp_partition_t*>(o), o->size);
    s.image = s.len != 0;
    if (s.image) s.ours = part::hasMarker(readSlot, const_cast<esp_partition_t*>(o), s.len);
    esp_app_desc_t d;
    if (s.image && esp_ota_get_partition_description(o, &d) == ESP_OK) copyStr(s.version, sizeof s.version, d.version);
  }
  Guard gd;
  g_other = s;
  if (s.image && !s.ours)
    LOGI("ota", "the other slot (%s) holds another firmware (%s, %lu KB): the next update overwrites it", o->label,
         s.version[0] ? s.version : "?", (unsigned long)(s.len / 1024));
}
const esp_partition_t* byLabel(const char* label) {
  if (!label || !*label) return nullptr;
  return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, label);
}

// What the other partition holds, and whether it can be booted.
void otherInfo(const esp_partition_t* part, PartInfo* out) {
  memset(out, 0, sizeof *out);
  if (!part) return;
  esp_app_desc_t d;
  memset(&d, 0, sizeof d);
  bool image = esp_ota_get_partition_description(part, &d) == ESP_OK;
  PartInfo nv;
  bool known = loadInfo(part, &nv);
  if (known) *out = nv;
  else if (image) copyStr(out->version, sizeof out->version, d.version);   // flashed by USB: the IDF's version text
  out->valid = image && (!known || nv.valid);
#if GW_OTA_BOOTLOADER_ROLLBACK
  esp_ota_img_states_t s;
  if (esp_ota_get_state_partition(part, &s) == ESP_OK && (s == ESP_OTA_IMG_INVALID || s == ESP_OTA_IMG_ABORTED))
    out->valid = false;
#endif
  if (!image) {
    out->version[0] = 0;
    out->build = 0;
  }
  // The update being written goes there: nothing bootable until it is done.
  if (g.st != St::Idle && g.target == part) {
    out->valid = false;
    out->version[0] = 0;
    out->build = 0;
  }
}

// ---- the update's end ------------------------------------------------------------------------------

// Abandons the update (the lock is held). If a chunk is being written right now, the HTTPS task
// finishes the abort when the write returns.
void abortLocked(const char* why) {
  if (g.st != St::Receiving && g.st != St::Verifying) return;
  if (g.writing) {
    g.abortPending = true;
    copyStr(g.abortWhy, sizeof g.abortWhy, why);
    return;
  }
  if (g.open) esp_ota_abort(g.h);
  g.open = false;
  g.h = 0;
  char msg[128];
  snprintf(msg, sizeof msg, "update to %s from %s abandoned: %s", g.version, byWords(g.by), why);
  g.st = St::Idle;
  g.up.clear();
  g.target = nullptr;
  g.abortPending = false;
  setLast(false, msg);
}

void confirmNow(const char* who) {
#if GW_OTA_BOOTLOADER_ROLLBACK
  esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
  if (e != ESP_OK) LOGW("ota", "esp_ota_mark_app_valid_cancel_rollback: %s", esp_err_to_name(e));
#endif
  setTry(nullptr, nullptr);
  saveInfo(running(), GW_FW_VERSION, buildUnix(), GW_CHIP_NAME, true);
  char msg[128];
  snprintf(msg, sizeof msg, "firmware %s confirmed (%s)", GW_FW_VERSION, who);
  setLast(true, msg);
}

// Back to the previous image now: this one was not confirmed (or the admin asked).
void revertNow(const char* why) {
  const esp_partition_t* run = running();
  const esp_partition_t* back = nullptr;
  {
    Preferences p;
    char prev[17] = {0};
    if (p.begin(NS, true)) {
      getStr(p, "prev", prev, sizeof prev);
      p.end();
    }
    back = byLabel(prev);
    if (!back || back == run) back = other();
  }
  PartInfo bi;
  otherInfo(back, &bi);
  char msg[128];
  snprintf(msg, sizeof msg, "firmware %s %s: back to %s", GW_FW_VERSION, why, bi.version[0] ? bi.version : "the previous image");
  setValid(run, false);
  saveInfo(run, GW_FW_VERSION, buildUnix(), GW_CHIP_NAME, false);
  setTry(nullptr, nullptr);
  setLast(false, msg);
  {
    Guard gd;
    g.st = St::Rebooting;
  }
  delay(200);
#if GW_OTA_BOOTLOADER_ROLLBACK
  esp_ota_mark_app_invalid_rollback_and_reboot();   // returns only if it could not
  LOGW("ota", "the bootloader's rollback refused; switching partitions directly");
#endif
  if (back && esp_ota_set_boot_partition(back) == ESP_OK) {
    delay(100);
    ESP.restart();
  }
  LOGE("ota", "could not go back to the previous image: staying on %s", GW_FW_VERSION);
  Guard gd;
  g.st = St::Idle;
}

const char* stateName() {
  switch (g.st) {
    case St::Receiving: return "receiving";
    case St::Verifying: return "verifying";
    case St::Rebooting: return "rebooting";
    case St::Idle: break;
  }
  return g.verify.pending() ? "pending_verify" : "idle";
}

bool chipOk(const char* s) {
  size_t n = s ? strlen(s) : 0;
  if (n < 3 || n > 11) return false;
  for (size_t i = 0; i < n; i++)
    if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'z'))) return false;
  return true;
}

}  // namespace

const char* markerText() { return gw_fw_marker.s; }
uint32_t buildUnix() { return (uint32_t)(GW_BUILD_UNIX); }

// ---- boot ------------------------------------------------------------------------------------------

void begin() {
  const esp_partition_t* run = running();
  char tryL[17] = {0}, prevL[17] = {0};
  uint8_t boots = 0;
  {
    Preferences p;
    if (p.begin(NS, false)) {   // read-write: the namespace exists from the first boot on
      getStr(p, "try", tryL, sizeof tryL);
      getStr(p, "prev", prevL, sizeof prevL);
      boots = p.getUChar("boots", 0);
      if (p.isKey("l_msg")) {
        g.lastSet = true;
        g.lastOk = p.getBool("l_ok", false);
        getStr(p, "l_msg", g.lastMsg, sizeof g.lastMsg);
        g.lastAt = p.getUInt("l_at", 0);
      }
      p.end();
    }
  }
  bool blPending = false;
#if GW_OTA_BOOTLOADER_ROLLBACK
  esp_ota_img_states_t s;
  if (run && esp_ota_get_state_partition(run, &s) == ESP_OK) blPending = s == ESP_OTA_IMG_PENDING_VERIFY;
#endif
  BootInput in = {run ? run->label : "", tryL, boots, GW_OTA_BOOTLOADER_ROLLBACK != 0, blPending};
  BootDecision d = decideBoot(in);
  LOGI("ota", "running %s from %s (%s rollback)%s", markerText(), run ? run->label : "?",
       GW_OTA_BOOTLOADER_ROLLBACK ? "bootloader" : "NVS", d.verdict == BootVerdict::Pending ? ", pending verify" : "");

  if (d.updateFailed) {
    const esp_partition_t* tried = byLabel(tryL);
    PartInfo ti;
    loadInfo(tried, &ti);
    setValid(tried, false);
    char msg[128];
    snprintf(msg, sizeof msg, "firmware %s did not start or was not confirmed: back to %s",
             ti.version[0] ? ti.version : "(the new image)", GW_FW_VERSION);
    setLast(false, msg);
    setTry(nullptr, nullptr);
  }
  switch (d.verdict) {
    case BootVerdict::Revert: {
      // (NVS fallback) the image restarted before it was confirmed: what ESP-IDF's bootloader
      // does with its own rollback.
      const esp_partition_t* back = byLabel(prevL);
      if (!back || back == run) back = other();
      PartInfo bi;
      otherInfo(back, &bi);
      char msg[128];
      snprintf(msg, sizeof msg, "firmware %s restarted before it was confirmed: back to %s", GW_FW_VERSION,
               bi.version[0] ? bi.version : "the previous image");
      saveInfo(run, GW_FW_VERSION, buildUnix(), GW_CHIP_NAME, false);
      setTry(nullptr, nullptr);
      setLast(false, msg);
      if (back && esp_ota_set_boot_partition(back) == ESP_OK) {
        delay(100);
        ESP.restart();
      }
      LOGE("ota", "could not switch back: staying on %s", GW_FW_VERSION);
      break;
    }
    case BootVerdict::Pending: {
      Preferences p;
      if (p.begin(NS, false)) {
        p.putUChar("boots", d.boots);
        p.end();
      }
      saveInfo(run, GW_FW_VERSION, buildUnix(), GW_CHIP_NAME, true);
      g.verify.begin(true, monoS());
      LOGW("ota", "this image is on trial: confirmed once Wi-Fi and HTTPS are up for %d s or ZIGMon calls, "
                  "else back to the previous one in %d s", GW_OTA_SETTLE_S, GW_OTA_VERIFY_S);
      break;
    }
    case BootVerdict::Normal:
      if (tryL[0] && !d.updateFailed) setTry(nullptr, nullptr);   // stale
      saveInfo(run, GW_FW_VERSION, buildUnix(), GW_CHIP_NAME, true);
      break;
  }
}

void loop() {
  VerifyTimer::Action a = VerifyTimer::Action::None;
  char who[48] = {0};
  bool revert = false;
  char why[64] = {0};
  {
    Guard gd;
    if (g.st == St::Receiving && !g.writing && monoS() - g.lastMono > GW_OTA_IDLE_S) {
      char w[48];
      snprintf(w, sizeof w, "no data for %d s", GW_OTA_IDLE_S);
      abortLocked(w);
    }
    if (g.req && monoS() - g.reqMono > GW_OTA_REQUEST_TTL_S) g.req = false;
    if (g.verify.pending()) {
      bool up = net::connected() && signal::httpsUp();
      copyStr(who, sizeof who, g.confirmBy[0] ? g.confirmBy : "Wi-Fi and HTTPS are up");
      a = g.verify.tick(monoS(), up);
    }
    if (g.revertQueued && (int32_t)(millis() - g.revertAtMs) >= 0) {
      g.revertQueued = false;
      revert = true;
      copyStr(why, sizeof why, g.revertWhy);
    }
  }
  // (1.3.0) the other slot, once, 20 s after the start and when no update runs (a few MB read)
  bool scan = false;
  {
    Guard gd;
    scan = !g_other.checked && g.st == St::Idle && millis() > 20000;
  }
  if (scan) scanOther();
  if (a == VerifyTimer::Action::MarkValid) confirmNow(who);
  else if (a == VerifyTimer::Action::Revert) {
    char w[64];
    snprintf(w, sizeof w, "was not confirmed within %d s", GW_OTA_VERIFY_S);
    revertNow(w);
  }
  if (revert) revertNow(why);
}

// ---- the writer -----------------------------------------------------------------------------------

int beginUpdate(By by, const BeginArgs& a, String& err, bool* downgradeRequired) {
  if (downgradeRequired) *downgradeRequired = false;
  Guard gd;
  if (g.verify.pending()) {
    err = "the running firmware is not confirmed yet (pending verify): wait, or confirm it first";
    return 409;
  }
  if (g.st != St::Idle || g.revertQueued) {
    err = String("an update is already in progress (") + stateName() + ", from " + byWords(g.by) + ")";
    return 409;
  }
  if (ble::busy() || ble::queued()) {
    err = "a BLE job is running: try again in a moment";
    return 409;
  }
  const esp_partition_t* target = other();
  if (!target || target == running()) {
    err = "this partition scheme has no second app (OTA) partition: build with one that has (Tools > Partition Scheme)";
    return 409;
  }
  if (a.size < GW_OTA_MIN_IMAGE || a.size > target->size) {
    err = String("size: ") + GW_OTA_MIN_IMAGE + " to " + target->size + " bytes (the app partition)";
    return 400;
  }
  if (!a.sha256 || strlen(a.sha256) != 64 || !isHex(a.sha256, 64)) {
    err = "sha256: 64 hex characters";
    return 400;
  }
  if (!parseVersion(a.version, nullptr)) {
    err = "version: x.y.z";
    return 400;
  }
  if (a.chip && *a.chip && strcmp(a.chip, GW_CHIP_NAME) != 0) {
    err = String("the image is for ") + a.chip + ", this gateway is " + GW_CHIP_NAME;
    return 400;
  }
  if (isDowngrade(a.version, GW_FW_VERSION) && !a.downgrade) {
    if (downgradeRequired) *downgradeRequired = true;
    err = String(a.version) + " is older than the running " + GW_FW_VERSION + ": a downgrade must be asked for";
    return 400;
  }
  esp_ota_handle_t h = 0;
#ifdef OTA_WITH_SEQUENTIAL_WRITES
  // Erases sector by sector as the data comes, so begin does not block for seconds.
  esp_err_t e = esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &h);
#else
  esp_err_t e = esp_ota_begin(target, a.size, &h);
#endif
  if (e != ESP_OK) {
    err = String("could not start the update: ") + esp_err_to_name(e);
    return 500;
  }
  fromHex(a.sha256, 64, g.want, 32);
  copyStr(g.version, sizeof g.version, a.version);
  g.downgrade = a.downgrade;
  g.by = by;
  g.h = h;
  g.open = true;
  g.target = target;
  g.sha.begin();
  g.scan.reset();
  g.boardChecked = false;
  g.up.begin(a.size, GW_OTA_CHUNK);
  g.rate.reset(millis());
  g.lastMono = monoS();
  g.writing = g.abortPending = false;
  g.st = St::Receiving;
  g_other = OtherScan();   // (1.3.0) the other slot is being overwritten: checked again after
  g.req = false;   // the update asked for (or another one) has started
  LOGI("ota", "update to %s from %s: %lu bytes into %s%s", a.version, byWords(by), (unsigned long)a.size, target->label,
       a.downgrade ? " (a downgrade)" : "");
  return 0;
}

int chunk(By by, uint32_t offset, const uint8_t* data, size_t len, String& err, uint32_t* received,
          uint32_t* expect, uint32_t* retryS) {
  *expect = UINT32_MAX;
  esp_ota_handle_t h;
  {
    Guard gd;
    if (g.st != St::Receiving) {
      err = "no update in progress: begin first";
      return 409;
    }
    if (g.by != by) {
      err = String("an update from ") + byWords(g.by) + " is in progress";
      return 409;
    }
    switch (g.up.check(offset, len)) {
      case Upload::Check::Ok: break;
      case Upload::Check::NotActive: err = "no update in progress"; return 409;
      case Upload::Check::WrongOffset:
        *expect = g.up.received();
        err = String("wrong offset ") + offset + ": the next byte is " + g.up.received();
        return 409;
      case Upload::Check::Empty: err = "an empty chunk"; return 400;
      case Upload::Check::TooBig: err = String("a chunk is at most ") + GW_OTA_CHUNK + " bytes"; return 413;
      case Upload::Check::Overflow:
        abortLocked("more data than the size announced");
        err = "more data than the size announced: the update is abandoned";
        return 400;
    }
    // (A BLE job meanwhile is fine: only begin waits for the radio to be free.)
    if (by == By::Zigmon && !g.rate.take(millis(), (uint32_t)len, retryS)) {
      err = "too fast: far more than 1 MB a minute";
      return 429;
    }
    if (offset == 0) {
      const char* why = imageProblem(data, len, GW_CHIP_NAME);
      if (why) {
        abortLocked(why);
        err = why;
        return 400;
      }
    }
    g.writing = true;
    h = g.h;
  }
  esp_err_t e = esp_ota_write(h, data, len);   // outside the lock: flash erase and write take a while
  Guard gd;
  g.writing = false;
  if (g.abortPending) {
    char why[96];
    copyStr(why, sizeof why, g.abortWhy);
    abortLocked(why);
    err = String("the update was abandoned: ") + why;
    return 409;
  }
  if (e != ESP_OK) {
    char why[64];
    snprintf(why, sizeof why, "writing the flash failed (%s)", esp_err_to_name(e));
    abortLocked(why);
    err = why;
    return 500;
  }
  g.sha.update(data, len);
  bool had = g.scan.found();
  g.scan.feed(data, len);
  g.up.accepted(len);
  g.lastMono = monoS();
  if (!had && g.scan.found()) {
    const Marker& m = g.scan.marker();
    if (strcmp(m.chip, GW_CHIP_NAME) != 0) {
      err = String("the image is for ") + m.chip + ", this gateway is " + GW_CHIP_NAME;
      abortLocked(err.c_str());
      return 400;
    }
    LOGI("ota", "marker found at %lu: %s for %s, built %lu", (unsigned long)g.scan.offset(), m.version, m.chip,
         (unsigned long)m.build);
  }
  // (Ethernet) the marker's board field follows its five fields: checked as soon as it is known
  if (g.scan.found() && g.scan.complete() && !g.boardChecked) {
    g.boardChecked = true;
    const Marker& m = g.scan.marker();
    if (!board::sameBoard(m.board, GW_BOARD_KEY)) {
      err = String("the image is for the board ") + (m.board[0] ? m.board : board::GENERIC) + ", this gateway is " + GW_BOARD_KEY;
      abortLocked(err.c_str());
      return 400;
    }
  }
  *received = g.up.received();
  return 0;
}

int finish(By by, String& err) {
  esp_ota_handle_t h;
  const esp_partition_t* target;
  Marker m;
  {
    Guard gd;
    if (g.st != St::Receiving) {
      err = "no update in progress";
      return 409;
    }
    if (g.by != by) {
      err = String("an update from ") + byWords(g.by) + " is in progress";
      return 409;
    }
    char why[128] = {0};
    uint8_t got[32];
    m = g.scan.marker();
    if (!g.up.complete()) {
      snprintf(why, sizeof why, "incomplete: %lu of %lu bytes", (unsigned long)g.up.received(), (unsigned long)g.up.size());
    } else {
      g.sha.finish(got);
      if (!ctEqual(got, g.want, 32)) copyStr(why, sizeof why, "the SHA-256 of the image does not match the one announced");
      else if (!g.scan.found()) copyStr(why, sizeof why, "not a ZIGMon Gateway firmware (no ZGWFW1 marker in the image)");
      else if (strcmp(m.chip, GW_CHIP_NAME) != 0) snprintf(why, sizeof why, "the image is for %s, this gateway is %s", m.chip, GW_CHIP_NAME);
      // (Ethernet) and for this board: never the other board's image (no board = the generic one)
      else if (!board::sameBoard(m.board, GW_BOARD_KEY))
        snprintf(why, sizeof why, "the image is for the board %s, this gateway is %s", board::normKey(m.board) ? board::normKey(m.board) : "?",
                 GW_BOARD_KEY);
      else if (strcmp(m.version, g.version) != 0)
        snprintf(why, sizeof why, "the image is version %s, not %s as announced", m.version, g.version);
      else if (isDowngrade(m.version, GW_FW_VERSION) && !g.downgrade)
        snprintf(why, sizeof why, "%s is older than the running %s: a downgrade must be asked for", m.version, GW_FW_VERSION);
    }
    if (why[0]) {
      abortLocked(why);
      err = why;
      return 400;
    }
    g.st = St::Verifying;
    h = g.h;
    target = g.target;
    g.open = false;   // esp_ota_end frees the handle whatever it returns
  }
  esp_err_t e = esp_ota_end(h);                        // verifies the image itself (~1 s)
  if (e == ESP_OK) e = esp_ota_set_boot_partition(target);
  Guard gd;
  if (e != ESP_OK) {
    err = e == ESP_ERR_OTA_VALIDATE_FAILED ? "the image does not verify: damaged, or not an app image for this chip"
                                           : String("could not finish the update: ") + esp_err_to_name(e);
    g.st = St::Receiving;   // so abortLocked() ends it (the handle is already closed)
    abortLocked(err.c_str());
    return 400;
  }
  const esp_partition_t* run = running();
  saveInfo(target, m.version, m.build, m.chip, true);
  setTry(target->label, run ? run->label : "");
  char msg[128];
  snprintf(msg, sizeof msg, "firmware %s installed from %s: restarting into it (on trial for %d s)", m.version,
           byWords(g.by), GW_OTA_VERIFY_S);
  setLast(true, msg);
  g.st = St::Rebooting;
  g.up.clear();
  defer(Deferred::Reboot, 1000);
  return 0;
}

void abort(const char* who) {
  Guard gd;
  if (g.st != St::Receiving) return;
  char why[64];
  snprintf(why, sizeof why, "aborted (%s)", who);
  abortLocked(why);
}

int rollback(const char* who, String& err) {
  const esp_partition_t* back;
  PartInfo bi;
  {
    Guard gd;
    if (g.st != St::Idle || g.revertQueued) {
      err = String("an update is in progress (") + stateName() + ")";
      return 409;
    }
    if (g.verify.pending()) {
      // On trial: back now, as the timer would (after the answer is out).
      g.verify.begin(false, 0);
      g.revertQueued = true;
      g.revertAtMs = millis() + 1000;
      snprintf(g.revertWhy, sizeof g.revertWhy, "was rolled back by %s", who);
      g.st = St::Rebooting;
      return 0;
    }
    back = other();
    otherInfo(back, &bi);
    if (!back || back == running() || !bi.valid) {
      err = "the other partition holds no valid firmware";
      return 409;
    }
    g.st = St::Rebooting;   // no update may begin meanwhile
  }
  esp_err_t e = esp_ota_set_boot_partition(back);       // checks the image (~1 s), outside the lock
  Guard gd;
  if (e != ESP_OK) {
    g.st = St::Idle;
    setValid(back, false);
    err = String("the other image does not verify (") + esp_err_to_name(e) + ")";
    return 409;
  }
  const esp_partition_t* run = running();
  setTry(back->label, run ? run->label : "");
  char msg[128];
  snprintf(msg, sizeof msg, "rolling back to %s (%s): restarting into it", bi.version[0] ? bi.version : back->label, who);
  setLast(true, msg);
  defer(Deferred::Reboot, 1000);
  return 0;
}

int markValid(const char* who, String& err) {
  {
    Guard gd;
    if (!g.verify.pending()) {
      err = "nothing to confirm: the running firmware is not on trial";
      return 409;
    }
    g.verify.confirm();
    g.verify.tick(monoS(), false);   // MarkValid: it is no longer pending
  }
  confirmNow(who);
  return 0;
}

void zigmonContact() {
  Guard gd;
  if (g.verify.pending() && !g.confirmBy[0]) {
    copyStr(g.confirmBy, sizeof g.confirmBy, "a signed request from ZIGMon");
    g.verify.confirm();
  }
}

bool busy() {
  Guard gd;
  return g.st != St::Idle || g.revertQueued;
}

void slot(const char* label, Slot* out) {
  memset(out, 0, sizeof *out);
  Guard gd;
  const esp_partition_t* part = byLabel(label);
  if (!part) return;
  if (part == running()) {
    copyStr(out->version, sizeof out->version, GW_FW_VERSION);
    out->image = out->valid = true;
    out->pending = g.verify.pending();
    return;
  }
  PartInfo pi;
  otherInfo(part, &pi);
  copyStr(out->version, sizeof out->version, pi.version);
  out->image = pi.version[0] != 0;
  out->valid = pi.valid;
}

void otherSlot(OtherSlot* out) {
  memset(out, 0, sizeof *out);
  Guard gd;
  out->checked = g_other.checked;
  out->image = g_other.image;
  out->ours = g_other.ours;
  out->imageLen = g_other.len;
  if (g_other.part) copyStr(out->label, sizeof out->label, g_other.part->label);
  copyStr(out->version, sizeof out->version, g_other.version);
}

int bootOther(const char* who, String& err) {
  const esp_partition_t* back;
  {
    Guard gd;
    if (g.st != St::Idle || g.revertQueued) {
      err = String("an update is in progress (") + stateName() + ")";
      return 409;
    }
    if (!g_other.checked) { err = "the other slot is still being checked: try again in a few seconds"; return 409; }
    if (!g_other.image || !g_other.part) { err = "the other slot holds no firmware"; return 409; }
    if (g_other.ours) { err = "the other slot holds this firmware: use Roll back"; return 409; }
    back = g_other.part;
    g.st = St::Rebooting;
  }
  esp_err_t e = esp_ota_set_boot_partition(back);
  Guard gd;
  if (e != ESP_OK) {
    g.st = St::Idle;
    err = String("the other firmware does not verify (") + esp_err_to_name(e) + ")";
    return 409;
  }
  char msg[128];
  snprintf(msg, sizeof msg, "booting the other firmware in %s (%s, %s): ZIGMon's gateway firmware stays in the running slot",
           back->label, g_other.version[0] ? g_other.version : "?", who);
  setLast(true, msg);
  LOGW("ota", "%s", msg);
  defer(Deferred::Reboot, 1000);
  return 0;
}

bool pendingVerify() {
  Guard gd;
  return g.verify.pending();
}

// ---- the offer and the install request ----------------------------------------------------------------

int setOffer(JsonArrayConst vs, String& err, size_t* kept) {
  if (vs.isNull() || vs.size() > GW_OTA_OFFER_MAX) {
    err = String("versions: a list of at most ") + GW_OTA_OFFER_MAX;
    return 400;
  }
  size_t n = vs.size();
  OfferEntry* list = n ? (OfferEntry*)bigAlloc(n * sizeof(OfferEntry)) : nullptr;
  if (n && !list) {
    err = "no memory for the offer";
    return 500;
  }
  size_t i = 0;
  for (JsonVariantConst v : vs) {
    OfferEntry& o = list[i];
    const char* bad = nullptr;
    const char* ver = v["version"] | (const char*)nullptr;
    const char* chip = v["chip"] | (const char*)nullptr;
    const char* sha = v["sha256"] | (const char*)nullptr;
    JsonVariantConst notes = v["notes"];
    if (!v.is<JsonObjectConst>()) bad = "";
    else if (!parseVersion(ver, nullptr)) bad = "version";
    else if (!chipOk(chip)) bad = "chip";
    else if (!v["build"].is<uint32_t>()) bad = "build";
    else if (!v["size"].is<uint32_t>() || v["size"].as<uint32_t>() == 0) bad = "size";
    else if (!sha || strlen(sha) != 64 || !isHex(sha, 64)) bad = "sha256";
    else if (!notes.isNull() && !notes.is<const char*>()) bad = "notes";
    // (Ethernet) optional: the board the image is for (missing = generic)
    else if (!v["board"].isNull() && (!v["board"].is<const char*>() || !board::normKey(v["board"].as<const char*>())))
      bad = "board";
    if (bad) {
      bigFree(list);
      err = String("versions[") + i + "]" + (*bad ? "." : "") + bad + " is not valid";
      return 400;
    }
    copyStr(o.version, sizeof o.version, ver);
    copyStr(o.chip, sizeof o.chip, chip);
    copyStr(o.board, sizeof o.board, v["board"] | "");
    o.build = v["build"].as<uint32_t>();
    o.size = v["size"].as<uint32_t>();
    for (int k = 0; k < 64; k++) o.sha[k] = (char)tolower((unsigned char)sha[k]);
    o.sha[64] = 0;
    const char* nt = notes.isNull() ? "" : notes.as<const char*>();
    size_t nl = strlen(nt);
    if (nl > GW_OTA_NOTES_MAX) {
      nl = GW_OTA_NOTES_MAX;
      while (nl && ((uint8_t)nt[nl] & 0xC0) == 0x80) nl--;   // never cut a UTF-8 character in two
    }
    memcpy(o.notes, nt, nl);
    o.notes[nl] = 0;
    i++;
  }
  Guard gd;
  bigFree(g.offer);
  g.offer = list;
  g.offerN = n;
  if (g.req) {
    bool still = false;
    for (size_t k = 0; k < n; k++) still = still || strcmp(list[k].version, g.reqVersion) == 0;
    if (!still) g.req = false;
  }
  if (kept) *kept = n;
  LOGD("ota", "ZIGMon offers %u version(s)", (unsigned)n);
  return 0;
}

int requestInstall(const char* version, String& err) {
  char json[96];
  {
    Guard gd;
    if (!config::paired()) {
      err = "not paired with ZIGMon";
      return 409;
    }
    if (g.st != St::Idle || g.verify.pending()) {
      err = String("not now: the firmware is ") + stateName();
      return 409;
    }
    const OfferEntry* hit = nullptr;
    for (size_t k = 0; k < g.offerN; k++)
      if (strcmp(g.offer[k].version, version ? version : "") == 0 && strcmp(g.offer[k].chip, GW_CHIP_NAME) == 0 &&
          board::sameBoard(g.offer[k].board, GW_BOARD_KEY))   // (Ethernet) and this board
        hit = &g.offer[k];
    if (!hit) {
      err = "ZIGMon does not offer that version for this chip and board";
      return 404;
    }
    g.req = true;
    copyStr(g.reqVersion, sizeof g.reqVersion, hit->version);
    g.reqAt = clockSet() ? nowUnix() : 0;
    g.reqMono = monoS();
    snprintf(json, sizeof json, "{\"version\":\"%s\",\"at\":%lu,\"by\":\"web\"}", g.reqVersion, (unsigned long)g.reqAt);
    LOGI("ota", "install of %s requested from the web UI: waiting for ZIGMon", g.reqVersion);
  }
  events::emitGateway("fw_request", json);
  return 0;
}

void cancelRequest() {
  Guard gd;
  if (g.req) LOGI("ota", "install request for %s cancelled", g.reqVersion);
  g.req = false;
}

// ---- status ----------------------------------------------------------------------------------------------

void status(JsonObject o) {
  Guard gd;
  const esp_partition_t* run = running();
  JsonObject r = o["running"].to<JsonObject>();
  r["version"] = GW_FW_VERSION;
  r["chip"] = GW_CHIP_NAME;
  r["board"] = GW_BOARD_KEY;   // (Ethernet) additive
  r["build"] = buildUnix();
  r["partition"] = run ? run->label : "";
  r["protocol"] = GW_PROTOCOL_VERSION;
  const esp_partition_t* oth = other();
  if (oth && oth != run) {
    PartInfo pi;
    otherInfo(oth, &pi);
    JsonObject x = o["other"].to<JsonObject>();
    x["version"] = pi.version;
    x["build"] = pi.build;
    x["valid"] = pi.valid;
    x["partition"] = oth->label;
    if (g_other.checked && g_other.part == oth) {   // (1.3.0) ours, or another firmware (SLZB OS)
      x["checked"] = true;
      x["image"] = g_other.len;
      x["zigmon"] = g_other.image && g_other.ours;
      x["foreign"] = g_other.image && !g_other.ours;
      if (g_other.image && !g_other.ours) x["foreign_version"] = g_other.version;
    } else {
      x["checked"] = false;
    }
  } else {
    o["other"] = nullptr;
  }
  o["state"] = stateName();
  uint8_t prog = 0;
  if (g.st == St::Receiving) prog = g.up.progress();
  else if (g.st != St::Idle || g.verify.pending()) prog = 100;
  o["progress"] = prog;
  o["chunk"] = GW_OTA_CHUNK;
  o["max_size"] = oth && oth != run ? oth->size : 0;
  o["rollback"] = GW_OTA_BOOTLOADER_ROLLBACK ? "bootloader" : "nvs";
  if (g.st != St::Idle) {
    JsonObject u = o["update"].to<JsonObject>();
    u["version"] = g.version;
    u["size"] = g.up.size();
    u["received"] = g.up.received();
    u["by"] = byName(g.by);
    u["downgrade"] = g.downgrade;
  } else {
    o["update"] = nullptr;
  }
  if (g.verify.pending()) o["pending_left"] = g.verify.left(monoS());
  if (g.lastSet) {
    JsonObject l = o["last"].to<JsonObject>();
    l["ok"] = g.lastOk;
    l["msg"] = g.lastMsg;
    l["at"] = g.lastAt;
  } else {
    o["last"] = nullptr;
  }
  JsonArray off = o["offer"].to<JsonArray>();
  for (size_t k = 0; k < g.offerN; k++) {
    const OfferEntry& e = g.offer[k];
    JsonObject x = off.add<JsonObject>();
    x["version"] = e.version;
    x["chip"] = e.chip;
    x["board"] = board::normKey(e.board) ? board::normKey(e.board) : board::GENERIC;   // (Ethernet)
    x["build"] = e.build;
    x["notes"] = e.notes;
    x["size"] = e.size;
    x["sha256"] = e.sha;
  }
  if (g.req) {
    JsonObject q = o["request"].to<JsonObject>();
    q["version"] = g.reqVersion;
    q["at"] = g.reqAt;
    q["by"] = "web";
  } else {
    o["request"] = nullptr;
  }
}

void printStatus(Print& p) {
  Guard gd;
  const esp_partition_t* run = running();
  p.printf("running   %s  (%s, built %s, partition %s)\n", GW_FW_VERSION, GW_CHIP_NAME,
           net::formatLocal(buildUnix()).c_str(), run ? run->label : "?");
  const esp_partition_t* oth = other();
  if (oth && oth != run) {
    PartInfo pi;
    otherInfo(oth, &pi);
    if (pi.version[0])
      p.printf("other     %s  (%s%s%s)\n", pi.version, oth->label, pi.build ? ", built " : "",
               pi.build ? net::formatLocal(pi.build).c_str() : "");
    else
      p.printf("other     empty  (%s)\n", oth->label);
    p.printf("          %s\n", pi.valid ? "valid: `fw rollback` boots it" : "not bootable");
  } else {
    p.println("other     none: this partition scheme has no second app partition (no updates)");
  }
  p.printf("state     %s", stateName());
  if (g.st == St::Receiving)
    p.printf(" %s from %s: %lu of %lu bytes (%u%%)", g.version, byWords(g.by), (unsigned long)g.up.received(),
             (unsigned long)g.up.size(), (unsigned)g.up.progress());
  if (g.verify.pending()) p.printf(", back to the previous image in %lu s unless confirmed (`fw mark-valid`)",
                                   (unsigned long)g.verify.left(monoS()));
  p.println();
  p.printf("rollback  %s\n", GW_OTA_BOOTLOADER_ROLLBACK ? "by the bootloader (ESP-IDF app rollback)" : "by an NVS flag (the bootloader has none)");
  if (g.lastSet) p.printf("last      %s: %s\n", g.lastOk ? "ok" : "FAILED", g.lastMsg);
  for (size_t k = 0; k < g.offerN; k++)
    p.printf("offered   %s (%s)%s\n", g.offer[k].version, g.offer[k].chip,
             g.req && strcmp(g.reqVersion, g.offer[k].version) == 0 ? "  <- install requested" : "");
}

}  // namespace ota
}  // namespace gw
