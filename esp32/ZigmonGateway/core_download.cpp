// ZIGMon ESP32 Gateway - downloads from the web UI (see core_download.h).
#include "core_download.h"

#include "esp_flash.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "core_auth.h"
#include "core_board.h"
#include "core_config.h"
#include "core_coredump.h"
#include "core_crypto.h"
#include "core_datafs.h"
#include "core_https.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_ota.h"
#include "core_partlogic.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace download {

namespace {

enum What : uint8_t { W_NONE = 0, W_IMAGE, W_PART, W_FLASH, W_LOG, W_COREDUMP, W_SOURCE };
const uint32_t TTL_S = 60;
const size_t PIECE = 4096;

struct Ticket {
  char token[33];
  uint8_t what;
  int slot;                 // the session that asked
  uint32_t until;           // monoS()
  uint32_t addr, len;       // the flash range (image, part, flash, coredump); len for the log
  bool zeroNvs;
  char name[64];
  const Source* src;        // (1.3.0) W_SOURCE
};
Ticket g_t;
const Source* g_src[4];
size_t g_nSrc = 0;

// (1.3.0) a source's ticket that was never fetched: let it go
void dropTicket() {
  if (g_t.what == W_SOURCE && g_t.src && g_t.src->close) g_t.src->close();
  memset(&g_t, 0, sizeof g_t);
}
volatile bool g_busy = false;

bool readFlash(void*, uint32_t off, void* buf, size_t n) {
  return esp_flash_read(nullptr, buf, off, n) == ESP_OK;
}
bool readPart(void* ctx, uint32_t off, void* buf, size_t n) {
  return esp_partition_read((const esp_partition_t*)ctx, off, buf, n) == ESP_OK;
}

const esp_partition_t* byLabel(const char* label) {
  return label && *label ? esp_partition_find_first(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, label) : nullptr;
}

bool secretPart(const esp_partition_t* p) {
  return p->type == ESP_PARTITION_TYPE_DATA &&
         (p->subtype == ESP_PARTITION_SUBTYPE_DATA_NVS || p->subtype == ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS ||
          p->subtype == ESP_PARTITION_SUBTYPE_DATA_COREDUMP);
}

uint32_t flashSize() {
  uint32_t n = 0;
  if (esp_flash_get_size(nullptr, &n) != ESP_OK) n = 0;
  return n;
}

// The NVS partitions of the table (zeroed in a backup without secrets), at most 4.
size_t nvsRanges(part::Range* out, size_t cap) {
  size_t n = 0;
  esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, nullptr);
  for (; it && n < cap; it = esp_partition_next(it)) {
    const esp_partition_t* p = esp_partition_get(it);
    if (p && (p->subtype == ESP_PARTITION_SUBTYPE_DATA_NVS || p->subtype == ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS))
      out[n++] = part::Range{p->address, p->size};
  }
  esp_partition_iterator_release(it);
  return n;
}

}  // namespace

bool addSource(const Source* s) {
  if (!s || g_nSrc >= sizeof g_src / sizeof g_src[0]) return false;
  g_src[g_nSrc++] = s;
  return true;
}

bool dropUnfetched(const Source* s) {
  Guard g;
  if (g_busy || g_t.what != W_SOURCE || g_t.src != s) return false;
  dropTicket();
  return true;
}

int offer(int slot, JsonObjectConst in, JsonObject out, String& err) {
  if (g_busy) { err = "a download is running: one at a time"; return 409; }
  dropTicket();
  const char* w = in["what"] | "";
  const char* label = in["label"] | "";
  const char* pw = in["password"] | "";
  Ticket t;
  memset(&t, 0, sizeof t);
  t.slot = slot;
  const char* host = config::net().hostname;
  bool needPw = false;
  if (strcmp(w, "image") == 0) {
    const esp_partition_t* p = byLabel(label);
    if (!p || p->type != ESP_PARTITION_TYPE_APP) { err = "label: an app partition"; return 400; }
    uint32_t n = part::imageSize(readPart, const_cast<esp_partition_t*>(p), p->size);
    if (!n) { err = "that partition holds no firmware image"; return 409; }
    const bool running = p == esp_ota_get_running_partition();
    ota::Slot s;
    ota::slot(p->label, &s);
    const bool ours = running || part::hasMarker(readPart, const_cast<esp_partition_t*>(p), n);
    char ver[18];
    copyStr(ver, sizeof ver, running ? GW_FW_VERSION : s.version);
    part::imageFileName(ours, ver, running ? board::key() : board::key(), p->label, t.name, sizeof t.name);
    t.what = W_IMAGE;
    t.addr = p->address;
    t.len = n;
  } else if (strcmp(w, "part") == 0) {
    const esp_partition_t* p = byLabel(label);
    if (!p) { err = "label: no such partition"; return 400; }
    needPw = secretPart(p);
    part::partFileName(host, p->label, t.name, sizeof t.name);
    t.what = W_PART;
    t.addr = p->address;
    t.len = p->size;
  } else if (strcmp(w, "flash") == 0) {
    needPw = true;
    t.what = W_FLASH;
    t.addr = 0;
    t.len = flashSize();
    t.zeroNvs = in["nvs"].is<bool>() && !in["nvs"].as<bool>();
    if (!t.len) { err = "the flash's size is not known"; return 500; }
    part::flashFileName(host, clockSet() ? nowUnix() : 0, t.zeroNvs, t.name, sizeof t.name);
  } else if (strcmp(w, "log") == 0) {
    if (!datafs::mounted()) { err = "the persistent log needs the data partition (System page)"; return 409; }
    t.what = W_LOG;
    t.len = (uint32_t)datafs::logBytes();
    snprintf(t.name, sizeof t.name, "%s-log.txt", host);
  } else if (strcmp(w, "coredump") == 0) {
    needPw = true;
    if (!coredump::where(&t.addr, &t.len)) { err = "there is no core dump"; return 409; }
    t.what = W_COREDUMP;
    snprintf(t.name, sizeof t.name, "%s-coredump.bin", host);
  } else {
    const Source* src = nullptr;
    for (size_t i = 0; i < g_nSrc; i++)
      if (strcmp(g_src[i]->what, w) == 0) src = g_src[i];
    if (!src) { err = "what: image, part, flash, log or coredump"; return 400; }
    needPw = src->password;
    Recheck rc = needPw ? auth::recheck(pw) : Recheck::Ok;
    if (rc != Recheck::Ok) {
      if (rc == Recheck::Locked) { err = "too many wrong passwords: wait a while"; return 429; }
      LOGW("download", "%s: wrong password", w);
      delay(1000);
      err = "the admin password is needed for this download";
      return 403;
    }
    needPw = false;
    if (!src->open(t.name, sizeof t.name, &t.len, err)) return 409;
    t.what = W_SOURCE;
    t.src = src;
  }
  if (needPw) {
    Recheck rc = auth::recheck(pw);
    if (rc == Recheck::Locked) { err = "too many wrong passwords: wait a while"; return 429; }
    if (rc != Recheck::Ok) {
      LOGW("download", "%s: wrong password", w);
      delay(1000);
      err = "the admin password is needed for this download (it holds the gateway's secrets)";
      return 403;
    }
  }
  crypto::randomHex(t.token, 16);
  t.until = monoS() + TTL_S;
  g_t = t;
  LOGI("download", "%s offered (%s, %lu bytes)%s", w, t.name, (unsigned long)t.len, t.zeroNvs ? ", NVS zeroed" : "");
  char url[48];
  snprintf(url, sizeof url, "/api/dl/%s", t.token);
  out["url"] = url;
  out["name"] = t.name;
  out["size"] = t.len;
  out["zero_nvs"] = t.zeroNvs;
  return 0;
}

esp_err_t serve(httpd_req_t* req) {
  https::Response r;
  const char* tok = req->uri + 8;   // after "/api/dl/"
  char cookie[512], sess[33];
  https::header(req, "Cookie", cookie, sizeof cookie);
  auth::tokenFromCookie(cookie, sess);
  Ticket t;
  {
    Guard g;
    int slot = auth::session(sess);
    secureZero(sess, sizeof sess);
    bool ok = slot >= 0 && g_t.token[0] && strlen(tok) == 32 && ctEqual(tok, g_t.token, 32) && slot == g_t.slot &&
              (int32_t)(g_t.until - monoS()) > 0 && !g_busy;
    if (!ok) {
      https::error(r, slot < 0 ? 401 : g_busy ? 409 : 404, slot < 0 ? "log in first" : g_busy ? "a download is running" : "no such download (it is used once, within 60 s)");
      return https::send(req, r);
    }
    t = g_t;
    memset(&g_t, 0, sizeof g_t);   // once
    g_busy = true;
  }
  httpd_resp_set_type(req, t.what == W_LOG ? "text/plain" : t.what == W_SOURCE && t.src->mime ? t.src->mime : "application/octet-stream");
  char disp[96];
  snprintf(disp, sizeof disp, "attachment; filename=\"%s\"", t.name);
  httpd_resp_set_hdr(req, "Content-Disposition", disp);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  char len[16];
  snprintf(len, sizeof len, "%lu", (unsigned long)t.len);
  httpd_resp_set_hdr(req, "X-Gw-Size", len);   // the length (the body is chunked)
  uint8_t* buf = (uint8_t*)bigAlloc(PIECE);
  esp_err_t e = buf ? ESP_OK : ESP_ERR_NO_MEM;
  part::Range zero[4];
  size_t nz = t.zeroNvs ? nvsRanges(zero, 4) : 0;
  part::Streamer st(t.len, PIECE, zero, nz);
  uint32_t off, n;
  bool z;
  uint32_t t0 = millis();
  while (e == ESP_OK && st.next(&off, &n, &z)) {
    if (z) memset(buf, 0, n);
    else if (t.what == W_LOG) n = (uint32_t)datafs::logRead(off, buf, n);
    else if (t.what == W_SOURCE) n = (uint32_t)t.src->read(off, buf, n);
    else if (!readFlash(nullptr, t.addr + off, buf, n)) e = ESP_FAIL;
    if (e == ESP_OK && n) e = httpd_resp_send_chunk(req, (const char*)buf, (ssize_t)n);
    if ((t.what == W_LOG || t.what == W_SOURCE) && !n) break;
    vTaskDelay(1);   // the idle task (and its watchdog) gets its turn
  }
  if (buf) bigFree(buf);
  if (t.what == W_SOURCE && t.src->close) t.src->close();
  if (e == ESP_OK) e = httpd_resp_send_chunk(req, nullptr, 0);
  LOGI("download", "%s: %s after %lu s", t.name, e == ESP_OK ? "sent" : "broken off", (unsigned long)((millis() - t0) / 1000));
  g_busy = false;
  return e;
}

}  // namespace download
}  // namespace gw
