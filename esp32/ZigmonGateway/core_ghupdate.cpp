// ZIGMon ESP32 Gateway - updates straight from GitHub (see core_ghupdate.h).
#include "core_ghupdate.h"

#include <Preferences.h>

#include "core_cli.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_ota_ops.h"
#if __has_include("esp_crt_bundle.h")
#  include "esp_crt_bundle.h"
#  include "esp_http_client.h"
#  define GW_HAVE_GH_UPDATE 1
#else
#  define GW_HAVE_GH_UPDATE 0
#endif

#include "core_ed25519.h"
#if GW_IS_LINUX
#include "linux_platform.h"
#endif
#include "core_ghlogic.h"
#include "core_json.h"
#include "core_log.h"
#include "core_marker.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_netcfg.h"
#include "core_ota.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"
#if GW_WITH_GECKO
#  include "core_crypto.h"
#  include "core_efr32.h"
#  include "core_radiofw.h"
#  include "efr_update.h"
#  include "mod_efr32radio.h"
#endif
#if GW_WITH_TI
#  include "core_crypto.h"
#  include "core_ti.h"
#  include "mod_tiradio.h"
static const char* const TI_TARGET = "cc2652p";
#endif

#ifndef GW_GH_STACK
#  define GW_GH_STACK 12288      // TLS (~12 KB, as the network worker), in internal RAM: it writes the flash
#endif
// (1.10.0) 16 KB, as ZIGMon's chunks (GW_OTA_CHUNK, the most the writer takes): a quarter of the flash writes and their
// locking of 4 KB pieces (the buffer is in PSRAM)
#define GW_GH_PIECE GW_OTA_CHUNK  // bytes handed to the OTA writer at a time
static_assert(GW_GH_PIECE <= GW_OTA_CHUNK, "the OTA writer takes at most GW_OTA_CHUNK bytes at a time");
#define GW_GH_TIMEOUT_MS 20000

namespace gw {
namespace ghupdate {

namespace {

const char* NS = "zgw_gh";

enum class Phase : uint8_t { Idle, Checking, Downloading };

struct State {
  // the setting
  bool on = false;
  char url[gh::URL_MAX + 1] = {0};
  char rurl[gh::URL_MAX + 1] = {0};   // (1.3.1) the radio images' own source: "" the gateway's (url)
  // the job
  Phase phase = Phase::Idle;
  bool install = false, downgrade = false;
  char who[32] = {0};
  uint32_t received = 0, total = 0;
  // the last look
  bool known = false;
  gh::Manifest latest;
  uint32_t checkedAt = 0;          // unix (0: the clock was not set)
  uint32_t checkedMono = 0;
  char error[200] = {0};
  uint32_t errorAt = 0;
  // (1.3.0) the radio's job and its last look (the same task, one job at a time)
  bool radio = false;
  bool radioKnown = false;
  gh::RadioManifest radioLatest;
  uint32_t radioAt = 0, radioMono = 0;
  char radioError[200] = {0};
  uint32_t radioErrorAt = 0;
#if GW_WITH_GECKO
  // (radio modes, PROTOCOL.md 14.8) the third-party images pinned in the signed firmware.json: a look, or one fetched
  int8_t modeJob = -1;             // -1 none, MODE_COUNT: just look, else the mode whose image is fetched and installed
  char modeVariant[24] = {0};     // (variants) the variant of the mode's image the job fetches ("": the standard build)
  bool tpKnown = false;
  efr::ThirdParty tp[efr::MAX_THIRD_PARTY];
  uint8_t tpCount = 0;
  uint32_t tpAt = 0;
  char tpError[200] = {0};
  uint32_t tpErrorAt = 0;
#endif
#if GW_WITH_TI
  // (1.8.0) the TI radio's pinned Z-Stack images (firmware.json "radio_ti"): a look, or one fetched and installed
  int8_t tiJob = -1;               // -1 none, ti::MODE_COUNT: just look, else the mode whose image is installed
  char tiVariant[24] = {0};
  bool tiKnown = false;
  efr::ThirdParty ti[efr::MAX_THIRD_PARTY];
  uint8_t tiCount = 0;
  uint32_t tiAt = 0;
  char tiError[200] = {0};
  uint32_t tiErrorAt = 0;
#endif
};
State& ghs() {   // (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM)
  static State* p = bigNew<State>();
  return *p;
}

void setError(const char* fmt, const char* a = "", const char* b = "") {
  char buf[200];
  snprintf(buf, sizeof buf, fmt, a, b);
  Guard gd;
  copyStr(ghs().error, sizeof ghs().error, buf);
  ghs().errorAt = clockSet() ? nowUnix() : 0;
  LOGW("github", "%s", buf);
}

const char* phaseName(Phase p) {
  switch (p) {
    case Phase::Checking: return "checking";
    case Phase::Downloading: return "downloading";
    case Phase::Idle: break;
  }
  return "idle";
}

uint32_t partitionMax() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  const esp_partition_t* oth = esp_ota_get_next_update_partition(nullptr);
  return oth && oth != run ? oth->size : 0;
}

#if GW_HAVE_GH_UPDATE
// ---- HTTPS ---------------------------------------------------------------------------------------

struct Get {
  esp_http_client_handle_t c = nullptr;
  int64_t length = -1;
};

void closeGet(Get& r) {
  if (r.c) {
    esp_http_client_close(r.c);
    esp_http_client_cleanup(r.c);   // the TLS context and its socket are freed here, before any next GET
  }
  r.c = nullptr;
}

// What the client says about a failure: the TLS layer's last error (cleared), the socket's errno, internal RAM.
void collect(Get& r, gh::GetFailure& f) {
  int code = 0, flags = 0;
  esp_err_t te = r.c ? esp_http_client_get_and_clear_last_tls_error(r.c, &code, &flags) : ESP_OK;
  f.lastName = te != ESP_OK ? esp_err_to_name(te) : nullptr;
  f.tlsCode = code;
  f.tlsFlags = flags;
  f.sockErrno = r.c ? esp_http_client_get_errno(r.c) : 0;
  if (f.sockErrno < 0) f.sockErrno = 0;
  f.oom = netcfg::tlsOutOfMemory(code, f.lastName ? f.lastName : f.retName) || code == -netcfg::MBEDTLS_ALLOC_FAILED;
  mem::Stats s = mem::stats();
  f.intFree = s.intFree;
  f.intLargest = s.intLargest;
}

// The reason of f as text into err (a certificate that is not accepted says which check failed).
void failText(const gh::GetFailure& f, const char* url, String& err) {
  char host[64];
  gh::urlHost(url, host, sizeof host);
  if (f.stage == gh::GetStage::Connect && f.tlsFlags && !f.oom) {
    char fl[96];
    err = String("the certificate of ") + host + " is not accepted: " + netcfg::x509FlagsText((uint32_t)f.tlsFlags, fl, sizeof fl);
    return;
  }
  char t[170];
  gh::getFailureText(f, host, GW_GH_TIMEOUT_MS / 1000, t, sizeof t);
  err = t;
}

esp_http_client_handle_t newClient(const char* url, int rx, int tx, const char* accept) {
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.method = HTTP_METHOD_GET;
  cfg.timeout_ms = GW_GH_TIMEOUT_MS;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;   // verified TLS, hostname checked
  cfg.buffer_size = rx;
  cfg.buffer_size_tx = tx;
  cfg.disable_auto_redirect = true;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return nullptr;
  esp_http_client_set_header(c, "User-Agent", "ZIGMon-Gateway/" GW_FW_VERSION);
  esp_http_client_set_header(c, "Accept", accept);
  return c;
}

// One try: opens a GET of url and reads the headers. True on a 200; else f says why (the client is cleaned up).
bool openGetOnce(const char* url, Get& r, gh::GetFailure& f) {
  f = gh::GetFailure();
  r.c = newClient(url, 2048, 1024, "*/*");
  if (!r.c) {
    f.oom = true;
    f.retName = "ESP_ERR_NO_MEM";
    return false;
  }
  mem::log("github", "before TLS");
  esp_err_t e = esp_http_client_open(r.c, 0);
  if (e != ESP_OK) {
    f.stage = gh::GetStage::Connect;
    f.ret = e;
    f.retName = esp_err_to_name(e);
    collect(r, f);
    closeGet(r);
    return false;
  }
  r.length = esp_http_client_fetch_headers(r.c);
  int st = esp_http_client_get_status_code(r.c);
  if (r.length < 0 || st < 0) {   // no status line read: this was "HTTP -1"
    f.stage = gh::GetStage::Headers;
    f.ret = (int)r.length;
    collect(r, f);
    f.status = st;
    closeGet(r);
    return false;
  }
  if (st != 200) {
    f.stage = gh::GetStage::Status;
    f.status = st;
    closeGet(r);
    return false;
  }
  return true;
}

// Waits before the next try of url as gh::getRetryMs says; false: no more tries.
bool retryAfter(const gh::GetFailure& f, const char* url, const String& err, int tries, bool* oomRetried) {
  bool drop = false;
  uint32_t ms = gh::getRetryMs(f, tries, *oomRetried, &drop);
  if (!ms) return false;
  char host[64];
  gh::urlHost(url, host, sizeof host);
  LOGW("github", "%s: %s; trying again in %lu ms", host, err.c_str(), (unsigned long)ms);
  if (drop) {
    https::dropSessions();          // the web server's sessions make room, once
    *oomRetried = true;
  }
  delay(ms);
  return true;
}

// Opens a GET of url with a fresh client per try (gh::getRetryMs: once after an out-of-memory, once after a
// connection that broke or closed without an answer). True on a 200; else why into err. Redirects are not followed
// (a 3xx is an error), the certificate is checked against the core's bundle.
bool openGet(const char* url, Get& r, String& err) {
  bool oomRetried = false;
  for (int tries = 1;; tries++) {
    gh::GetFailure f;
    if (openGetOnce(url, r, f)) return true;
    failText(f, url, err);
    if (!retryAfter(f, url, err, tries, &oomRetried)) return false;
  }
}

// A small file whole into a buffer of its own (bigAlloc; the caller frees). At most max bytes. A connection that
// breaks during the answer is tried once more.
bool fetchSmall(const char* url, size_t max, uint8_t** out, size_t* len, String& err) {
  *out = nullptr;
  *len = 0;
  uint8_t* buf = (uint8_t*)bigAlloc(max + 1);
  if (!buf) {
    err = "out of memory";
    return false;
  }
  bool oomRetried = false;
  for (int tries = 1;; tries++) {
    err = "";
    Get r;
    if (!openGet(url, r, err)) break;
    if (r.length > (int64_t)max) {
      err = String("the answer is bigger than ") + (unsigned)max + " bytes";
      closeGet(r);
      break;
    }
    size_t n = 0;
    bool broke = false;
    gh::GetFailure f;
    for (;;) {
      int k = esp_http_client_read(r.c, (char*)buf + n, (int)(max + 1 - n));
      if (k < 0) {
        broke = true;
        f.stage = gh::GetStage::Body;
        f.ret = k;
        collect(r, f);
        break;
      }
      if (k == 0) break;
      n += (size_t)k;
      if (n > max) {
        err = String("the answer is bigger than ") + (unsigned)max + " bytes";
        break;
      }
    }
    int64_t want = r.length;
    closeGet(r);
    if (err.length()) break;
    if (!broke && want >= 0 && (int64_t)n != want) {
      broke = true;
      f = gh::GetFailure();
      f.stage = gh::GetStage::Body;
      f.lastName = "ESP_ERR_HTTP_INCOMPLETE_DATA";
    }
    if (!broke) {
      *out = buf;
      *len = n;
      return true;
    }
    failText(f, url, err);
    if (!retryAfter(f, url, err, tries, &oomRetried)) break;   // once (openGet has tries of its own)
  }
  bigFree(buf);
  return false;
}

// (1.3.0) firmware.json and firmware.json.sig, one after the other (each its own client, the first cleaned up before
// the second opens), the signature checked by the caller. True with both (bigAlloc: the caller frees them).
bool fetchSigned(const char* base, uint8_t** man, size_t* manLen, uint8_t** sig, size_t* sigLen, String& err) {
  char u[gh::URL_MAX + 32];
  *man = *sig = nullptr;
  *manLen = *sigLen = 0;
  if (!gh::joinUrl(base, "firmware.json", u, sizeof u)) {
    err = "the source URL is not valid";
    return false;
  }
  if (!fetchSmall(u, gh::MANIFEST_MAX, man, manLen, err)) {
    err = String("firmware.json: ") + err;
    return false;
  }
  gh::joinUrl(base, "firmware.json.sig", u, sizeof u);
  if (!fetchSmall(u, 256, sig, sigLen, err)) {
    bigFree(*man);
    *man = nullptr;
    err = String("firmware.json.sig: ") + err;
    return false;
  }
  return true;
}

#if GW_WITH_RADIO_BRIDGE
#if GW_WITH_GECKO
// (1.3.0) firmware.json and its signature, then the radio build of this board (efr::checkSignedRadio).
bool fetchRadioManifest(const char* base, gh::RadioManifest* m, String& err) {
  uint8_t *man = nullptr, *sig = nullptr;
  size_t manLen = 0, sigLen = 0;
  if (!fetchSigned(base, &man, &manLen, &sig, &sigLen, err)) return false;
  char why[120] = {0};
  const char* bad = efr::checkSignedRadio((const char*)man, manLen, sig, sigLen, gh::RELEASE_KEY, radiofw::TARGET, GW_BOARD_KEY,
                                          m, why, sizeof why);
  bigFree(man);
  bigFree(sig);
  if (bad) {
    err = bad;
    return false;
  }
  return true;
}

// The radio image into PSRAM, its SHA-256 as it streams, checked (efr::checkRadioImage), then installed.
bool downloadRadio(const char* base, const gh::RadioManifest& m, String& err) {
  char u[gh::URL_MAX + 96];
  Get r;
  uint8_t* buf = nullptr;
  crypto::Sha256 h;
  h.begin();
  uint32_t off = 0;
  if (!gh::joinUrl(base, m.build.file, u, sizeof u)) {
    err = "the radio file name in firmware.json is not valid";
    return false;
  }
  if (!openGet(u, r, err)) {
    err = String(m.build.file) + ": " + err;
    return false;
  }
  if (r.length >= 0 && r.length != (int64_t)m.build.size) {
    err = String(m.build.file) + " is " + (long)r.length + " bytes, firmware.json says " + (unsigned long)m.build.size;
    closeGet(r);
    return false;
  }
  buf = (uint8_t*)bigAlloc(m.build.size);
  if (!buf) {
    err = "out of memory for the radio image";
    closeGet(r);
    return false;
  }
  while (off < m.build.size) {
    int k = esp_http_client_read(r.c, (char*)buf + off, (int)(m.build.size - off));
    if (k <= 0) break;
    h.update(buf + off, (size_t)k);
    off += (uint32_t)k;
    Guard gd;
    ghs().received = off;
  }
  char extra;
  bool longer = off == m.build.size && esp_http_client_read(r.c, &extra, 1) > 0;
  closeGet(r);
  uint8_t dig[32];
  h.finish(dig);
  const char* bad = longer ? "the radio image is longer than firmware.json says: refused"
                           : efr::checkRadioImage(m.build, buf, off, dig);
  if (bad) {
    err = bad;
    bigFree(buf);
    return false;
  }
  LOGI("github", "ZIGMon radio %s from GitHub checked (%lu bytes): installing it", m.build.version, (unsigned long)off);
  return efr32::installFrom(buf, off, "github", err);   // takes buf over (freed when refused)
}
#endif  // GW_WITH_GECKO

// (radio modes) A GET of an absolute https URL, following up to 4 redirects (a GitHub release asset answers 302 to its
// storage host): the certificate of every host is checked; what is fetched is checked by its SHA-256 anyway.
bool openGetFollowOnce(const char* url, Get& r, String& err, gh::GetFailure& f) {
  f = gh::GetFailure();
  r.c = newClient(url, 4096, 2048, "application/octet-stream");   // a redirect's Location is long (a signed storage URL)
  if (!r.c) { err = "out of memory for the HTTP client"; f.oom = true; return false; }
  for (int hop = 0; hop < 5; hop++) {
    esp_err_t e = esp_http_client_open(r.c, 0);
    if (e != ESP_OK) {
      f.stage = gh::GetStage::Connect;
      f.ret = e;
      f.retName = esp_err_to_name(e);
      collect(r, f);
    } else {
      r.length = esp_http_client_fetch_headers(r.c);
      int st = esp_http_client_get_status_code(r.c);
      if (r.length < 0 || st < 0) {
        f.stage = gh::GetStage::Headers;
        f.ret = (int)r.length;
        collect(r, f);
      } else if (st == 200) {
        return true;
      } else if (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) {
        esp_http_client_set_redirection(r.c);   // the Location header becomes the URL
        esp_http_client_close(r.c);
        continue;
      } else {
        f.stage = gh::GetStage::Status;
        f.status = st;
      }
    }
    failText(f, url, err);
    if (hop && f.stage != gh::GetStage::Status) err = String("where the download was redirected: ") + err;
    closeGet(r);
    return false;
  }
  err = "too many redirects";
  closeGet(r);
  return false;
}

bool openGetFollow(const char* url, Get& r, String& err) {
  bool oomRetried = false;
  for (int tries = 1;; tries++) {
    gh::GetFailure f;
    if (openGetFollowOnce(url, r, err, f)) return true;
    if (!retryAfter(f, url, err, tries, &oomRetried)) return false;
  }
}

#if GW_WITH_GECKO
// (radio modes) firmware.json (signed), its third-party images for this target and board
bool fetchThirdParty(const char* base, String& err) {
  uint8_t *man = nullptr, *sig = nullptr;
  size_t manLen = 0, sigLen = 0;
  if (!fetchSigned(base, &man, &manLen, &sig, &sigLen, err)) return false;
  bool good = sigLen == gh::SIG_LEN && ed25519::verify(sig, gh::RELEASE_KEY, man, manLen);
  // (variants) several pins per mode: in PSRAM, not on this task's stack
  efr::ThirdParty* tp = (efr::ThirdParty*)bigAlloc(sizeof(efr::ThirdParty) * efr::MAX_THIRD_PARTY);
  char why[160] = {0};
  int n = good && tp ? gh::parseRadioThirdParty((const char*)man, manLen, radiofw::TARGET, GW_BOARD_KEY, tp, efr::MAX_THIRD_PARTY, why,
                                                sizeof why)
                     : -1;
  bigFree(man);
  bigFree(sig);
  if (!good) { bigFree(tp); err = "firmware.json is not signed by the ZIGMon release key: refused"; return false; }
  if (!tp) { err = "out of memory for the pinned images"; return false; }
  if (n < 0) { bigFree(tp); err = why; return false; }
  Guard gd;
  memcpy(ghs().tp, tp, sizeof(efr::ThirdParty) * n);
  bigFree(tp);
  ghs().tpCount = (uint8_t)n;
  ghs().tpKnown = true;
  ghs().tpAt = clockSet() ? nowUnix() : 0;
  return true;
}

// (radio modes) the pinned image of mode (and variant: "" the standard build; never another variant's): into PSRAM, its
// SHA-256 as it streams, checked (efr::checkThirdParty), installed
bool downloadThirdParty(const char* base, int mode, const char* variant, String& err) {
  efr::ThirdParty t;
  bool have = false;
  {
    Guard gd;
    for (uint8_t i = 0; i < ghs().tpCount; i++)
      if (efr::modeFromId(ghs().tp[i].mode) == mode && !strcmp(ghs().tp[i].variant, variant)) { t = ghs().tp[i]; have = true; }
  }
  if (!have) {
    err = String("the signed firmware.json pins no image for ") + efr::modeInfo(mode).label + (*variant ? String(" (variant ") + variant + ")" : String("")) +
          " on this board: upload its .gbl";
    return false;
  }
  // shipped beside firmware.json (no url of its own): from the same source; else from its pinned URL
  char url[gh::URL_MAX + 84];
  if (t.url[0]) copyStr(url, sizeof url, t.url);
  else if (!gh::joinUrl(base, t.file, url, sizeof url)) { err = "the source URL is not valid"; return false; }
  Get r;
  if (!openGetFollow(url, r, err)) { err = String(t.file) + ": " + err; return false; }
  if (r.length >= 0 && r.length != (int64_t)t.size) {
    err = String(t.file) + " is " + (long)r.length + " bytes, its pin says " + (unsigned long)t.size;
    closeGet(r);
    return false;
  }
  uint8_t* buf = (uint8_t*)bigAlloc(t.size);
  if (!buf) { err = "out of memory for the radio image"; closeGet(r); return false; }
  crypto::Sha256 h;
  h.begin();
  uint32_t off = 0;
  {
    Guard gd;
    ghs().phase = Phase::Downloading;
    ghs().received = 0;
    ghs().total = t.size;
  }
  while (off < t.size) {
    int k = esp_http_client_read(r.c, (char*)buf + off, (int)(t.size - off));
    if (k <= 0) break;
    h.update(buf + off, (size_t)k);
    off += (uint32_t)k;
    Guard gd;
    ghs().received = off;
  }
  char extra;
  bool longer = off == t.size && esp_http_client_read(r.c, &extra, 1) > 0;
  closeGet(r);
  uint8_t dig[32];
  h.finish(dig);
  const char* bad = longer ? "the image is longer than its pin says: refused"
                           : efr::checkThirdParty(t, radiofw::TARGET, GW_BOARD_KEY, buf, off, dig);
  if (bad) { err = bad; bigFree(buf); return false; }
  LOGI("github", "%s %s (%s) fetched and checked (%lu bytes): switching the radio", t.product, t.version, t.source, (unsigned long)off);
  if (!efr32::switchMode(mode, buf, off, "github", err)) return false;   // takes buf over
  // (1.3.2) the image now written, as it is: its pin (the variant, the file, the SHA-256 checked), kept for the page and
  // GET /radio-mode - recorded only here, once the switch has begun (never when the download or a check failed)
  {
    Guard gd;
    efr32radioRecordSent(mode, t.product, t.version, t.file, t.variant, t.label, t.sha256);
  }
  return true;
}

void modeJob(const char* base, int mode, const char* variant) {
  String err;
  bool ok = fetchThirdParty(base, err);
  if (ok && mode >= 0 && mode < efr::MODE_COUNT) ok = downloadThirdParty(base, mode, variant, err);
  Guard gd;
  if (ok) {
    ghs().tpError[0] = 0;
  } else {
    copyStr(ghs().tpError, sizeof ghs().tpError, err.c_str());
    ghs().tpErrorAt = clockSet() ? nowUnix() : 0;
    LOGW("github", "radio mode image: %s", err.c_str());
  }
}

#endif  // GW_WITH_GECKO

#if GW_WITH_TI
// (1.8.0) firmware.json (signed), its radio_ti images for this board
bool fetchTi(const char* base, String& err) {
  uint8_t *man = nullptr, *sig = nullptr;
  size_t manLen = 0, sigLen = 0;
  if (!fetchSigned(base, &man, &manLen, &sig, &sigLen, err)) return false;
  bool good = sigLen == gh::SIG_LEN && ed25519::verify(sig, gh::RELEASE_KEY, man, manLen);
  efr::ThirdParty* tp = (efr::ThirdParty*)bigAlloc(sizeof(efr::ThirdParty) * efr::MAX_THIRD_PARTY);
  char why[160] = {0};
  int n = good && tp ? gh::parseRadioTi((const char*)man, manLen, TI_TARGET, GW_BOARD_KEY, tp, efr::MAX_THIRD_PARTY, why, sizeof why) : -1;
  bigFree(man);
  bigFree(sig);
  if (!good) { bigFree(tp); err = "firmware.json is not signed by the ZIGMon release key: refused"; return false; }
  if (!tp) { err = "out of memory for the pinned images"; return false; }
  if (n < 0) { bigFree(tp); err = why; return false; }
  Guard gd;
  memcpy(ghs().ti, tp, sizeof(efr::ThirdParty) * n);
  bigFree(tp);
  ghs().tiCount = (uint8_t)n;
  ghs().tiKnown = true;
  ghs().tiAt = clockSet() ? nowUnix() : 0;
  return true;
}

// (1.8.0) the pinned image of mode and variant: into PSRAM, its size and SHA-256 checked as it streams, then installed
bool downloadTi(const char* base, int mode, const char* variant, String& err) {
  efr::ThirdParty t;
  bool have = false;
  {
    Guard gd;
    for (uint8_t i = 0; i < ghs().tiCount; i++)
      if (ti::modeFromId(ghs().ti[i].mode) == mode && !strcmp(ghs().ti[i].variant, variant)) { t = ghs().ti[i]; have = true; }
  }
  if (!have) {
    err = String("the signed firmware.json pins no ") + ti::modeLabel(mode) + (*variant ? String(" (variant ") + variant + ")" : String("")) +
          " image for this board: upload its .bin or .hex";
    return false;
  }
  char url[gh::URL_MAX + 84];
  if (t.url[0]) copyStr(url, sizeof url, t.url);
  else if (!gh::joinUrl(base, t.file, url, sizeof url)) { err = "the source URL is not valid"; return false; }
  Get r;
  if (!openGetFollow(url, r, err)) { err = String(t.file) + ": " + err; return false; }
  if (r.length >= 0 && r.length != (int64_t)t.size) {
    err = String(t.file) + " is " + (long)r.length + " bytes, its pin says " + (unsigned long)t.size;
    closeGet(r);
    return false;
  }
  uint8_t* buf = (uint8_t*)bigAlloc(t.size);
  if (!buf) { err = "out of memory for the radio image"; closeGet(r); return false; }
  crypto::Sha256 h;
  h.begin();
  uint32_t off = 0;
  {
    Guard gd;
    ghs().phase = Phase::Downloading;
    ghs().received = 0;
    ghs().total = t.size;
  }
  while (off < t.size) {
    int k = esp_http_client_read(r.c, (char*)buf + off, (int)(t.size - off));
    if (k <= 0) break;
    h.update(buf + off, (size_t)k);
    off += (uint32_t)k;
    Guard gd;
    ghs().received = off;
  }
  char extra;
  bool longer = off == t.size && esp_http_client_read(r.c, &extra, 1) > 0;
  closeGet(r);
  uint8_t dig[32];
  h.finish(dig);
  char hex[65];
  for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", dig[i]);
  const char* bad = longer ? "the image is longer than its pin says: refused"
                    : off != t.size ? "the image is shorter than its pin says: refused"
                    : strcmp(hex, t.sha256) ? "the image's SHA-256 is not the one its pin names: refused" : nullptr;
  if (bad) { err = bad; bigFree(buf); return false; }
  char full[160], label[48];
  snprintf(full, sizeof full, "%s %s%s%s%s", t.product, t.version, t.variant[0] ? " (" : "", t.variant[0] ? t.label : "",
           t.variant[0] ? ")" : "");
  copyStr(label, sizeof label, full);
  LOGI("github", "%s fetched and checked (%lu bytes): installing it on the radio", label, (unsigned long)off);
  if (!tiradio::install(buf, off, mode, "github", label, err)) return false;   // takes buf over
  {
    Guard gd;
    tiradioRecordSent(mode, t.product, t.version, t.file, t.variant, t.label, t.sha256);
  }
  return true;
}

void tiJob(const char* base, int mode, const char* variant) {
  String err;
  bool ok = fetchTi(base, err);
  if (ok && mode >= 0 && mode < ti::MODE_COUNT) ok = downloadTi(base, mode, variant, err);
  Guard gd;
  if (ok) {
    ghs().tiError[0] = 0;
  } else {
    copyStr(ghs().tiError, sizeof ghs().tiError, err.c_str());
    ghs().tiErrorAt = clockSet() ? nowUnix() : 0;
    LOGW("github", "radio image: %s", err.c_str());
  }
}
#endif

#if GW_WITH_GECKO
void radioJob(const char* base, bool install, bool downgrade) {
  String err;
  gh::RadioManifest m;
  bool ok = fetchRadioManifest(base, &m, err);
  {
    Guard gd;
    if (ok || m.version[0]) {
      ghs().radioLatest = m;
      ghs().radioKnown = true;
      ghs().radioAt = clockSet() ? nowUnix() : 0;
      ghs().radioMono = monoS();
    }
    if (ok) ghs().radioError[0] = 0;
  }
  if (ok && install) {
    char run[12];
    efr32::runningVersion(run, sizeof run);
    bool need = false;
    const char* why = gh::radioInstallProblem(m, radiofw::TARGET, GW_BOARD_KEY, run, downgrade, &need);
    if (why) {
      ok = false;
      err = why;
    } else {
      {
        Guard gd;
        ghs().phase = Phase::Downloading;
        ghs().received = 0;
        ghs().total = m.build.size;
      }
      LOGI("github", "installing ZIGMon radio %s from GitHub (%lu bytes)%s", m.build.version, (unsigned long)m.build.size,
           downgrade ? ", a downgrade" : "");
      ok = downloadRadio(base, m, err);
    }
  }
  if (!ok) {
    char buf[200];
    snprintf(buf, sizeof buf, "%s%s", install ? "install: " : "", err.c_str());
    Guard gd;
    copyStr(ghs().radioError, sizeof ghs().radioError, buf);
    ghs().radioErrorAt = clockSet() ? nowUnix() : 0;
    LOGW("github", "radio firmware: %s", buf);
  }
}
#endif  // GW_WITH_GECKO
#endif  // GW_WITH_RADIO_BRIDGE

// firmware.json and its signature, verified, parsed for this chip.
bool fetchManifest(const char* base, gh::Manifest* m, String& err) {
  uint8_t *man = nullptr, *sig = nullptr;
  size_t manLen = 0, sigLen = 0;
  if (!fetchSigned(base, &man, &manLen, &sig, &sigLen, err)) return false;
  bool ok = false;
  uint32_t t0 = millis();
  if (sigLen != gh::SIG_LEN) {
    err = String("firmware.json.sig is not a signature (") + (unsigned)sigLen + " bytes, not 64)";
  } else if (!ed25519::verify(sig, gh::RELEASE_KEY, man, manLen)) {
    err = "firmware.json is not signed by the ZIGMon release key: refused";
  } else {
    char why[96] = {0};
    if (!gh::parseManifest((const char*)man, manLen, GW_CHIP_NAME, GW_BOARD_KEY, m, why, sizeof why)) err = why;
    else ok = true;
#if GW_IS_LINUX
    // (Pi, helper 3) kept beside the slots: the root helper checks it before it takes this image's system files
    if (ok && m->hasBuild) gwLinuxStashSigned(man, manLen, sig, sigLen, m->build.sha256);
#endif
  }
  LOGD("github", "signature checked in %lu ms", (unsigned long)(millis() - t0));
  bigFree(man);
  bigFree(sig);
  return ok;
}

// The image into the other partition through core_ota's writer. True: finished (it reboots).
bool download(const char* base, const gh::Manifest& m, bool downgrade, String& err) {
  ota::BeginArgs a;
  a.size = m.build.size;
  a.sha256 = m.build.sha256;
  a.version = m.version;
  a.downgrade = downgrade;
  a.chip = GW_CHIP_NAME;
  bool needDown = false;
  char u[gh::URL_MAX + 96];
  if (ota::beginUpdate(ota::By::GitHub, a, err, &needDown)) return false;
  Get r;
  uint8_t* buf = nullptr;
  bool ok = false;
  uint32_t off = 0;
  if (!gh::joinUrl(base, m.build.file, u, sizeof u)) {
    err = "the file name in firmware.json is not valid";
  } else if (!openGet(u, r, err)) {
    err = String(m.build.file) + ": " + err;
  } else if (r.length >= 0 && r.length != (int64_t)m.build.size) {
    err = String(m.build.file) + " is " + (long)r.length + " bytes, firmware.json says " + (unsigned long)m.build.size;
  } else if (!(buf = (uint8_t*)bigAlloc(GW_GH_PIECE))) {
    err = "out of memory";
  } else {
    for (;;) {
      size_t fill = 0;
      while (fill < GW_GH_PIECE && off + fill < m.build.size) {
        size_t want = GW_GH_PIECE - fill;
        if (want > m.build.size - off - fill) want = m.build.size - off - fill;
        int k = esp_http_client_read(r.c, (char*)buf + fill, (int)want);
        if (k <= 0) break;
        fill += (size_t)k;
      }
      if (fill == 0) break;
      uint32_t received = 0, expect = 0, retry = 0;
      if (ota::chunk(ota::By::GitHub, off, buf, fill, err, &received, &expect, &retry)) break;
      off += (uint32_t)fill;
      {
        Guard gd;
        ghs().received = off;
      }
      if (off >= m.build.size) break;
    }
    if (!err.length() && off != m.build.size)
      err = String("the download stopped at ") + (unsigned long)off + " of " + (unsigned long)m.build.size + " bytes";
    if (!err.length()) {
      // one more byte would be more than firmware.json says: refused
      char extra;
      if (esp_http_client_read(r.c, &extra, 1) > 0) err = String(m.build.file) + " is longer than firmware.json says";
    }
    closeGet(r);
    if (!err.length() && ota::finish(ota::By::GitHub, err) == 0) ok = true;
  }
  closeGet(r);
  bigFree(buf);
  if (!ok) ota::abort("GitHub");    // nothing is booted: the running firmware stays
  return ok;
}

void task(void*) {
  char base[gh::URL_MAX + 1];
  bool install, downgrade, radio;
  {
    Guard gd;
    install = ghs().install;
    downgrade = ghs().downgrade;
    radio = ghs().radio;
    // (1.3.1) a radio job (ZIGMon radio, a mode's pinned image) from the radio images' source; the gateway's from its own
    bool radioJob = radio;
#if GW_WITH_GECKO
    radioJob = radioJob || ghs().modeJob >= 0;
#endif
#if GW_WITH_TI
    radioJob = radioJob || ghs().tiJob >= 0;
#endif
    copyStr(base, sizeof base, radioJob ? gh::radioSource(ghs().url, ghs().rurl) : ghs().url);
  }
#if GW_WITH_TI
  int8_t tj;
  char tv[sizeof ghs().tiVariant];
  {
    Guard gd;
    tj = ghs().tiJob;
    copyStr(tv, sizeof tv, ghs().tiVariant);
  }
  if (tj >= 0) {   // (1.8.0) the TI radio's image
    tiJob(base, tj, tv);
    {
      Guard gd;
      ghs().phase = Phase::Idle;
      ghs().tiJob = -1;
    }
    vTaskDelete(nullptr);
    return;
  }
#endif
#if GW_WITH_GECKO
  int8_t mj;
  char mv[sizeof ghs().modeVariant];
  {
    Guard gd;
    mj = ghs().modeJob;
    copyStr(mv, sizeof mv, ghs().modeVariant);
  }
  if (mj >= 0) {   // (radio modes)
    modeJob(base, mj, mv);
    {
      Guard gd;   // given back before the task ends: a deleted task never gives its lock back (the gateway froze)
      ghs().phase = Phase::Idle;
      ghs().modeJob = -1;
    }
    vTaskDelete(nullptr);
    return;
  }
  if (radio) {
    radioJob(base, install, downgrade);
    // (1.3.1) one check on the radio page: ZIGMon radio's build and every mode's pinned image of the same signed release
    if (!install) modeJob(base, efr::MODE_COUNT, "");
    {
      Guard gd;   // given back before the task ends (as above)
      ghs().phase = Phase::Idle;
      ghs().install = false;
      ghs().radio = false;
    }
    vTaskDelete(nullptr);
    return;
  }
#else
  (void)radio;
#endif
  String err;
  gh::Manifest m;
  bool ok = fetchManifest(base, &m, err);
  if (ok) {
    Guard gd;
    ghs().latest = m;
    ghs().known = true;
    ghs().checkedAt = clockSet() ? nowUnix() : 0;
    ghs().checkedMono = monoS();
    ghs().error[0] = 0;
  }
  if (ok && !m.hasBuild) {
    ok = false;
#if GW_IS_LINUX
    err = String("GitHub has ") + m.version + ": this release has no Raspberry Pi package yet";
#else
    err = String("GitHub has ") + m.version + ", but no build of it for " + GW_CHIP_NAME;
#endif
  }
  if (ok) LOGI("github", "GitHub has %s (%s, running %s)", m.version, gh::offerName(gh::offerOf(m.version, GW_FW_VERSION)),
               GW_FW_VERSION);
  if (ok && install) {
    bool needDown = false;
    const char* why = gh::installProblem(m, GW_CHIP_NAME, GW_BOARD_KEY, GW_FW_VERSION, downgrade, partitionMax(), &needDown);
    if (why) {
      ok = false;
      err = why;
    } else {
      {
        Guard gd;
        ghs().phase = Phase::Downloading;
        ghs().received = 0;
        ghs().total = m.build.size;
      }
      LOGI("github", "installing %s from GitHub (%lu bytes)%s", m.version, (unsigned long)m.build.size,
           downgrade ? ", a downgrade" : "");
      ok = download(base, m, downgrade, err);
    }
  }
  if (!ok) setError("%s%s", install ? "install: " : "", err.c_str());
  {
    Guard gd;
    ghs().phase = Phase::Idle;
    ghs().install = false;
  }
  vTaskDelete(nullptr);
}

int start(bool install, bool downgrade, const char* who, String& err, bool radio = false, int mode = -1, const char* variant = "",
          int tiMode = -1) {
  Guard gd;
  if (!ghs().on) {
    err = "updates from GitHub are off: switch them on first (Firmware, Updates from GitHub)";
    return 409;
  }
  if (ghs().phase != Phase::Idle) {
    err = "a GitHub check or install is already running";
    return 409;
  }
  if (!net::connected()) {
    err = "not on the network (no Wi-Fi or Ethernet address)";
    return 409;
  }
  if (!clockSet()) {
    err = "the clock is not set yet (NTP): the certificate of GitHub cannot be checked";
    return 409;
  }
  if (install && !radio && ota::busy()) {
    err = "an update is already in progress";
    return 409;
  }
#if GW_WITH_GECKO
  if (radio) {
    if (!efr32::available()) { err = "this board has no EFR32"; return 409; }
    if (install && !efr32::running()) { err = "the EFR32 radio module is off: switch it on first"; return 409; }
    if (install && efr32::status().state == efr32::S_FLASHING) { err = "the EFR32 is installing already"; return 409; }
  }
  if (mode >= 0) {   // (radio modes)
    if (!efr32::available()) { err = "this board has no EFR32"; return 409; }
    if (mode < efr::MODE_COUNT && !efr32::running()) { err = "the EFR32 radio module is off: switch it on first"; return 409; }
    if (mode < efr::MODE_COUNT && efr32::status().state == efr32::S_FLASHING) { err = "the EFR32 is installing already"; return 409; }
  }
  ghs().modeJob = (int8_t)mode;
  copyStr(ghs().modeVariant, sizeof ghs().modeVariant, variant ? variant : "");
#endif
#if GW_WITH_TI
  if (tiMode >= 0) {   // (1.8.0)
    if (tiMode < ti::MODE_COUNT && !tiradio::running()) { err = "the radio module is off: switch it on first"; return 409; }
    if (tiMode < ti::MODE_COUNT && tiradio::state() == tiradio::S_FLASHING) { err = "the radio is installing already"; return 409; }
  }
  ghs().tiJob = (int8_t)tiMode;
  copyStr(ghs().tiVariant, sizeof ghs().tiVariant, variant ? variant : "");
#endif
  if (install && !radio && !partitionMax()) {
    err = "this partition scheme has no second app (OTA) partition";
    return 409;
  }
  ghs().phase = Phase::Checking;
  ghs().install = install;
  ghs().downgrade = downgrade;
  ghs().radio = radio;
  ghs().received = ghs().total = 0;
  ghs().error[0] = 0;
  copyStr(ghs().who, sizeof ghs().who, who ? who : "");
  TaskHandle_t h = nullptr;
  if (xTaskCreate(task, "gw_github", GW_GH_STACK, nullptr, 2, &h) != pdPASS) {
    ghs().phase = Phase::Idle;
    err = "no memory for the update task";
    return 503;
  }
  (void)h;   // short-lived: not in `mem`'s task list (it would outlive the task)
  return 0;
}
#else
int start(bool, bool, const char*, String& err, bool = false, int = -1, const char* = "", int = -1) {
  err = "this core has no certificate bundle (esp_crt_bundle.h): updates from GitHub are not built in";
  return 409;
}
#endif

void load() {
  Preferences p;
  ghs().on = false;
  copyStr(ghs().url, sizeof ghs().url, gh::DEFAULT_URL);
  if (!p.begin(NS, true)) return;
  ghs().on = p.getBool("on", false);
  char u[gh::URL_MAX + 1] = {0};
  if (p.isKey("url") && p.getString("url", u, sizeof u) > 0 && !gh::urlProblem(u)) copyStr(ghs().url, sizeof ghs().url, u);
  ghs().rurl[0] = 0;
  char ru[gh::URL_MAX + 1] = {0};
  if (p.isKey("rurl") && p.getString("rurl", ru, sizeof ru) > 0 && !gh::urlProblem(ru)) copyStr(ghs().rurl, sizeof ghs().rurl, ru);
  p.end();
}

bool save() {
  Preferences p;
  if (!p.begin(NS, false)) return false;
  p.putBool("on", ghs().on);
  if (strcmp(ghs().url, gh::DEFAULT_URL) == 0) p.remove("url");
  else p.putString("url", ghs().url);
  if (!ghs().rurl[0]) p.remove("rurl");   // (1.3.1)
  else p.putString("rurl", ghs().rurl);
  p.end();
  return true;
}

void ok(https::Response& r) {
  JsonDocument d(jsonAlloc());
  status(d.to<JsonObject>());
  d["ok"] = true;
  serializeJson(d, r.body);
}

}  // namespace

void begin() {
  Guard gd;
  load();
  LOGI("github", "updates from GitHub %s%s%s", ghs().on ? "on (" : "off", ghs().on ? ghs().url : "", ghs().on ? ")" : "");
}

bool enabled() {
  Guard gd;
  return ghs().on;
}

// (Pi, helper 3) where updates come from (the setting, else the default), for the System page's one-time helper step
void sourceUrl(char* out, size_t cap) {
  Guard gd;
  copyStr(out, cap, ghs().url[0] ? ghs().url : gh::DEFAULT_URL);
}

void settingsGet(JsonObject o) {
  Guard gd;
  o["github"] = ghs().on;
  o["github_url"] = ghs().url;
}

int settingsSet(JsonObjectConst vals, const char* who, String& err) {
  JsonVariantConst on = vals["github"], url = vals["github_url"], rurl = vals["github_radio_url"];
  if (!on.isNull() && !on.is<bool>()) {
    err = "github: true or false";
    return 400;
  }
  // (1.3.1) the radio images' own source (the web UI's EFR32 page): "" or "default" follows the gateway's source
  char rnext[gh::URL_MAX + 1] = {0};
  bool rurlGiven = !rurl.isNull();
  if (rurlGiven) {
    if (!rurl.is<const char*>()) {
      err = "github_radio_url: a URL";
      return 400;
    }
    const char* why = gh::radioUrlAsked(rurl.as<const char*>(), rnext, sizeof rnext);
    if (why) {
      err = String("github_radio_url: ") + why;
      return 400;
    }
  }
  char next[gh::URL_MAX + 1];
  bool urlGiven = !url.isNull();
  if (urlGiven) {
    if (!url.is<const char*>()) {
      err = "github_url: a URL";
      return 400;
    }
    const char* u = url.as<const char*>();
    if (!*u || strcmp(u, "default") == 0) u = gh::DEFAULT_URL;
    const char* why = gh::urlProblem(u);
    if (why) {
      err = String("github_url: ") + why;
      return 400;
    }
    copyStr(next, sizeof next, u);
  }
  Guard gd;
  bool was = ghs().on;
  if (!on.isNull()) ghs().on = on.as<bool>();
  if (urlGiven && strcmp(next, ghs().url) != 0) {
    copyStr(ghs().url, sizeof ghs().url, next);
    ghs().known = false;     // what was seen came from the other source
    if (!ghs().rurl[0]) {    // the radio's follows it
      ghs().radioKnown = false;
#if GW_WITH_GECKO
      ghs().tpKnown = false;
#endif
    }
  }
  if (rurlGiven && strcmp(rnext, ghs().rurl) != 0) {
    copyStr(ghs().rurl, sizeof ghs().rurl, rnext);
    ghs().radioKnown = false;   // the radio images seen came from the other source
#if GW_WITH_GECKO
    ghs().tpKnown = false;
#endif
    LOGI("github", "the radio images' source: %s (%s)", ghs().rurl[0] ? ghs().rurl : "the gateway's", who ? who : "?");
  }
  if (!save()) {
    err = "could not save the setting";
    return 500;
  }
  if (was != ghs().on) LOGI("github", "updates from GitHub %s by %s", ghs().on ? "on" : "off", who ? who : "?");
  return 0;
}

int startCheck(const char* who, String& err) { return start(false, false, who, err); }

int startRadio(bool install, bool downgrade, const char* who, String& err) {
#if GW_WITH_GECKO
  return start(install, downgrade, who, err, true);
#else
  (void)install; (void)downgrade; (void)who;
  err = "this board has no second radio";
  return 409;
#endif
}

int startRadioMode(int mode, const char* variant, const char* who, String& err) {
#if GW_WITH_GECKO
  if (mode > efr::MODE_COUNT || mode == efr::MODE_ZIGMON) { err = "a third-party radio mode, or none to just look"; return 400; }
  if (!variant) variant = "";
  if (!gh::variantOk(variant)) { err = "variant: a pinned variant's name (64children), or none for the standard build"; return 400; }
  return start(mode < efr::MODE_COUNT, false, who, err, false, mode < 0 ? (int)efr::MODE_COUNT : mode, variant);
#else
  (void)mode; (void)variant; (void)who;
  err = "this board has no second radio";
  return 409;
#endif
}

int startRadioTi(int mode, const char* variant, const char* who, String& err) {
#if GW_WITH_TI
  if (!variant) variant = "";
  if (!gh::variantOk(variant)) { err = "variant: a pinned variant's name (64children), or none for the standard build"; return 400; }
  if (mode < -1 || mode == ti::MODE_OFF || mode > ti::MODE_COUNT) { err = "mode: coordinator, router or thread_rcp (or none to just look)"; return 400; }
  return start(false, false, who, err, false, -1, variant, mode < 0 ? (int)ti::MODE_COUNT : mode);
#else
  (void)mode; (void)variant; (void)who;
  err = "this board has no TI radio";
  return 409;
#endif
}

void radioTiStatus(JsonObject o) {
  Guard gd;
  o["enabled"] = ghs().on;
  o["url"] = gh::radioSource(ghs().url, ghs().rurl);
  o["radio_url"] = ghs().rurl;   // (1.9.0) as radioModeStatus: the page's "Source" of the radio images
  o["gateway_url"] = ghs().url;
  o["default_url"] = gh::DEFAULT_URL;
  o["available"] = GW_HAVE_GH_UPDATE != 0;
#if GW_WITH_TI
  o["state"] = ghs().tiJob >= 0 ? phaseName(ghs().phase) : "idle";
  if (ghs().tiJob >= 0 && ghs().tiJob < ti::MODE_COUNT) {
    o["mode"] = ti::modeId(ghs().tiJob);
    o["variant"] = ghs().tiVariant;
  }
  if (ghs().tiJob >= 0 && ghs().phase == Phase::Downloading) {
    JsonObject p = o["progress"].to<JsonObject>();
    p["received"] = ghs().received;
    p["size"] = ghs().total;
  }
  o["known"] = ghs().tiKnown;
  o["checked_at"] = ghs().tiAt;
  JsonArray a = o["images"].to<JsonArray>();
  for (uint8_t i = 0; i < ghs().tiCount && ghs().tiKnown; i++) {
    const efr::ThirdParty& t = ghs().ti[i];
    JsonObject e = a.add<JsonObject>();
    e["mode"] = t.mode;
    e["product"] = t.product;
    e["version"] = t.version;
    e["file"] = t.file;
    e["kind"] = t.kind;
    e["size"] = t.size;
    e["sha256"] = t.sha256;
    e["source"] = t.source;
    e["license"] = t.license;
    e["variant"] = t.variant;
    if (t.variant[0]) e["variant_label"] = t.label;
    // (1.10.0) fetched from its maker (SMLIGHT's RCP: its licence allows no redistribution - ZIGMon never holds it)
    if (t.url[0]) {
      const char* h = strstr(t.url, "://");
      char host[64];
      copyStr(host, sizeof host, h ? h + 3 : t.url);
      if (char* sl = strchr(host, '/')) *sl = 0;
      e["maker"] = host;
    }
  }
  if (ghs().tiError[0]) {
    o["error"] = ghs().tiError;
    o["error_at"] = ghs().tiErrorAt;
  }
#endif
}

void radioModeStatus(JsonObject o) {
  Guard gd;
  o["enabled"] = ghs().on;
  o["url"] = gh::radioSource(ghs().url, ghs().rurl);   // the source: the shipped images are fetched from it, beside firmware.json
  o["radio_url"] = ghs().rurl;                        // (1.3.1) "" the gateway's source
  o["gateway_url"] = ghs().url;
  o["default_url"] = gh::DEFAULT_URL;
  o["available"] = GW_HAVE_GH_UPDATE != 0;
#if GW_WITH_GECKO
  o["state"] = ghs().modeJob >= 0 ? phaseName(ghs().phase) : "idle";
  if (ghs().modeJob >= 0 && ghs().modeJob < efr::MODE_COUNT) {
    o["mode"] = efr::modeInfo(ghs().modeJob).id;
    o["variant"] = ghs().modeVariant;   // (variants) "" the standard build
  }
  if (ghs().modeJob >= 0 && ghs().phase == Phase::Downloading) {
    JsonObject p = o["progress"].to<JsonObject>();
    p["received"] = ghs().received;
    p["size"] = ghs().total;
  }
  o["known"] = ghs().tpKnown;
  o["checked_at"] = ghs().tpAt;
  JsonArray a = o["images"].to<JsonArray>();
  for (uint8_t i = 0; i < ghs().tpCount && ghs().tpKnown; i++) {
    const efr::ThirdParty& t = ghs().tp[i];
    JsonObject e = a.add<JsonObject>();
    e["mode"] = t.mode;
    e["product"] = t.product;
    e["version"] = t.version;
    e["file"] = t.file;
    e["kind"] = t.kind;
    if (t.url[0]) e["url"] = t.url;   // else beside firmware.json, from the source "url" of this object
    e["size"] = t.size;
    e["sha256"] = t.sha256;
    e["source"] = t.source;
    e["license"] = t.license;
    e["variant"] = t.variant;   // (variants) "" the standard build of the mode
    if (t.variant[0]) e["variant_label"] = t.label;
  }
  if (ghs().tpError[0]) {
    o["error"] = ghs().tpError;
    o["error_at"] = ghs().tpErrorAt;
  }
#endif
}

#if GW_WITH_GECKO
int radioModePins(efr::ThirdParty* out, int max) {
  Guard gd;
  int n = 0;
  for (uint8_t i = 0; i < ghs().tpCount && ghs().tpKnown && n < max; i++) out[n++] = ghs().tp[i];
  return n;
}
#endif

void radioStatus(JsonObject o) {
  Guard gd;
  o["enabled"] = ghs().on;
  o["url"] = gh::radioSource(ghs().url, ghs().rurl);   // (1.3.1) the radio images' source
  o["radio_url"] = ghs().rurl;
  o["available"] = GW_HAVE_GH_UPDATE != 0;
#if GW_WITH_GECKO
  o["state"] = ghs().radio && ghs().modeJob < 0 ? phaseName(ghs().phase) : "idle";
#else
  o["state"] = ghs().radio ? phaseName(ghs().phase) : "idle";
#endif
  o["busy"] = ghs().phase != Phase::Idle;   // a job of either kind: one at a time
#if GW_WITH_GECKO
  o["target"] = radiofw::TARGET;
  o["board"] = GW_BOARD_KEY;
  if (ghs().radio && ghs().phase == Phase::Downloading) {
    JsonObject p = o["progress"].to<JsonObject>();
    p["received"] = ghs().received;
    p["size"] = ghs().total;
  }
  if (ghs().radioKnown) {
    JsonObject l = o["latest"].to<JsonObject>();
    l["release"] = ghs().radioLatest.version;
    l["for_this_board"] = ghs().radioLatest.hasBuild;
    if (ghs().radioLatest.hasBuild) {
      l["version"] = ghs().radioLatest.build.version;
      l["size"] = ghs().radioLatest.build.size;
      l["sha256"] = ghs().radioLatest.build.sha256;
      l["file"] = ghs().radioLatest.build.file;
    }
    l["checked_at"] = ghs().radioAt;
    l["checked_ago"] = monoS() - ghs().radioMono;
  } else {
    o["latest"] = nullptr;
  }
  if (ghs().radioError[0]) {
    o["error"] = ghs().radioError;
    o["error_at"] = ghs().radioErrorAt;
  }
#endif
}
int startInstall(bool downgrade, const char* who, String& err) { return start(true, downgrade, who, err); }

bool busy() {
  Guard gd;
  return ghs().phase != Phase::Idle;
}

void status(JsonObject o) {
  Guard gd;
  o["enabled"] = ghs().on;
  o["url"] = ghs().url;
  o["default_url"] = gh::DEFAULT_URL;
  o["available"] = GW_HAVE_GH_UPDATE != 0;
  o["state"] = phaseName(ghs().phase);
  o["running"] = GW_FW_VERSION;
  o["chip"] = GW_CHIP_NAME;
  o["board"] = GW_BOARD_KEY;   // (Ethernet) the build is picked for this chip and board
  if (ghs().phase == Phase::Downloading) {
    JsonObject p = o["progress"].to<JsonObject>();
    p["received"] = ghs().received;
    p["size"] = ghs().total;
  }
  if (ghs().known) {
    JsonObject l = o["latest"].to<JsonObject>();
    l["version"] = ghs().latest.version;
    l["offer"] = gh::offerName(gh::offerOf(ghs().latest.version, GW_FW_VERSION));
    l["for_this_chip"] = ghs().latest.hasBuild;
    if (ghs().latest.hasBuild) {
      l["size"] = ghs().latest.build.size;
      l["build"] = ghs().latest.build.build;
      l["sha256"] = ghs().latest.build.sha256;
      l["file"] = ghs().latest.build.file;
    }
    l["checked_at"] = ghs().checkedAt;
    l["checked_ago"] = monoS() - ghs().checkedMono;
  } else {
    o["latest"] = nullptr;
  }
  if (ghs().error[0]) {
    o["error"] = ghs().error;
    o["error_at"] = ghs().errorAt;
  }
}

void printStatus(Print& p) {
  Guard gd;
  p.printf("github    updates from GitHub %s, from %s\n", ghs().on ? "ON" : "off", ghs().url);
  if (ghs().rurl[0]) p.printf("          radio images from %s\n", ghs().rurl);   // (1.3.1)
  if (ghs().phase != Phase::Idle)
    p.printf("          %s%s", phaseName(ghs().phase), ghs().phase == Phase::Downloading ? "" : "\n");
  if (ghs().phase == Phase::Downloading)
    p.printf(" %lu of %lu bytes\n", (unsigned long)ghs().received, (unsigned long)ghs().total);
  if (ghs().known)
    p.printf("          GitHub has %s (%s than the running %s)%s\n", ghs().latest.version,
             gh::offerOf(ghs().latest.version, GW_FW_VERSION) == gh::Offer::Newer   ? "newer"
             : gh::offerOf(ghs().latest.version, GW_FW_VERSION) == gh::Offer::Same  ? "the same"
                                                                                 : "older",
             GW_FW_VERSION, ghs().latest.hasBuild ? "" : ", no build for this chip");
  if (ghs().error[0]) p.printf("          last error: %s\n", ghs().error);
}

bool webRoute(const char* sub, bool post, JsonObjectConst in, https::Response& r) {
  String err;
  int st = 0;
  if (!*sub) {
    if (post) return false;
    ok(r);
    return true;
  }
  if (!post) return false;
  if (strcmp(sub, "/check") == 0) {
    st = startCheck("the web UI", err);
  } else if (strcmp(sub, "/install") == 0) {
    JsonVariantConst dg = in["downgrade"];
    if (!dg.isNull() && !dg.is<bool>()) {
      https::error(r, 400, "downgrade: true or false");
      return true;
    }
    st = startInstall(dg | false, "the web UI", err);
  } else if (strcmp(sub, "/settings") == 0) {
    st = settingsSet(in, "the web UI", err);
  } else {
    return false;
  }
  if (st) https::error(r, st, err.c_str());
  else ok(r);
  return true;
}

void cliCommand(int argc, char** argv) {
  String err;
  const char* a = argc >= 3 ? argv[2] : "";
  if (argc == 2) {
    printStatus(Serial);
    return;
  }
  if (strcmp(a, "on") == 0 || strcmp(a, "off") == 0) {
    JsonDocument d(jsonAlloc());
    d["github"] = strcmp(a, "on") == 0;
    if (settingsSet(d.as<JsonObjectConst>(), "the CLI", err)) cli::out().println(err);
    else printStatus(Serial);
  } else if (strcmp(a, "url") == 0 && argc == 4) {
    JsonDocument d(jsonAlloc());
    d["github_url"] = argv[3];
    if (settingsSet(d.as<JsonObjectConst>(), "the CLI", err)) cli::out().println(err);
    else printStatus(Serial);
  } else if (strcmp(a, "radio-url") == 0 && argc == 4) {   // (1.3.1) the radio images' own source
    JsonDocument d(jsonAlloc());
    d["github_radio_url"] = argv[3];
    if (settingsSet(d.as<JsonObjectConst>(), "the CLI", err)) cli::out().println(err);
    else printStatus(Serial);
  } else if (strcmp(a, "check") == 0 && argc == 3) {
    if (startCheck("the CLI", err)) cli::out().println(err);
    else cli::out().println("checking GitHub: `fw github` shows the result in a few seconds");
  } else if (strcmp(a, "install") == 0 && (argc == 3 || (argc == 4 && strcmp(argv[3], "downgrade") == 0))) {
    if (startInstall(argc == 4, "the CLI", err)) cli::out().println(err);
    else cli::out().println("installing from GitHub: `fw` and `fw github` show the progress; it restarts when done");
  } else {
    cli::out().println("usage: fw github | fw github on|off | fw github url <https://.../>|default | fw github radio-url <https://.../>|default | fw github check | "
                   "fw github install [downgrade]");
  }
}

}  // namespace ghupdate
}  // namespace gw
