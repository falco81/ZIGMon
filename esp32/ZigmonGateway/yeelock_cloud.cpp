// ZIGMon ESP32 Gateway - Yeelock cloud import (see yeelock_cloud.h).
//
// Endpoints and fields as used by aso824/yeehack (fetch.py, Apache-2.0), re-implemented:
//   POST https://api.yeeloc.com/oauth/access_token  (OAuth2 password grant, form-encoded)
//   GET  https://api.yeeloc.com/lock                 (Bearer) -> [{lock_name, lock_sn, ble_sign_key}]
#include "yeelock_cloud.h"

#if GW_YEELOCK_CLOUD

#include <ArduinoJson.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include <time.h>

#include "core_https.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_netcfg.h"
#include "core_util.h"
#include "yeelock_codes.h"

namespace gw {
namespace yeelock {

static const size_t MAX_ANSWER = 16384;

// (1.0.1) Why the last exchange failed, in words: the DNS, the connection, the certificate.
static String g_why;

static String transportWhy(esp_err_t openErr, esp_err_t tlsErr, int tlsCode, int tlsFlags) {
  String n = String(esp_err_to_name(tlsErr != ESP_OK ? tlsErr : openErr));
  String what;
  if (n.indexOf("RESOLVE") >= 0 || n.indexOf("DNS") >= 0) what = "the name api.yeeloc.com does not resolve (DNS)";
  else if (tlsFlags != 0 || n.indexOf("VERIFY") >= 0 || n.indexOf("CERT") >= 0)
    what = "its certificate is not trusted by the gateway's certificate bundle";
  else if (n.indexOf("CONNECT") >= 0 || n.indexOf("TIMEOUT") >= 0 || n.indexOf("SOCKET") >= 0)
    what = "no connection to api.yeeloc.com (a firewall, or no internet on this Wi-Fi?)";
  else if (n.indexOf("HANDSHAKE") >= 0) what = "the TLS handshake failed";
  else what = "a transport error";
  char tail[96];
  snprintf(tail, sizeof tail, " [%s, mbedTLS -0x%04X, flags 0x%X]", n.c_str(), (unsigned)(tlsCode < 0 ? -tlsCode : tlsCode),
           (unsigned)tlsFlags);
  return what + tail;
}

static bool g_oom = false;   // (1.0.2) the last open failed for lack of memory

// One HTTPS exchange. The answer goes into a PSRAM buffer the caller frees (and wipes).
// Returns the HTTP status, or -1 on a transport/TLS error (g_why says which).
static int exchangeOnce(const char* url, bool post, const char* body, size_t bodyLen, const char* bearer,
                    char** answer, size_t* answerLen) {
  *answer = nullptr;
  *answerLen = 0;
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET;
  cfg.timeout_ms = 15000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;  // verified TLS, hostname checked
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 1536;
  cfg.disable_auto_redirect = true;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return -1;
  esp_http_client_set_header(c, "Accept", "application/json");
  esp_http_client_set_header(c, "User-Agent", "ZIGMon-Gateway");
  if (post) esp_http_client_set_header(c, "Content-Type", "application/x-www-form-urlencoded; charset=UTF-8");
  String auth;
  if (bearer) {
    auth = String("Bearer ") + bearer;
    esp_http_client_set_header(c, "Authorization", auth.c_str());
  }
  int status = -1;
  g_why = "";
  g_oom = false;
  mem::log("yeelock", "before TLS to api.yeeloc.com");
  const esp_err_t openErr = esp_http_client_open(c, post ? (int)bodyLen : 0);
  if (openErr != ESP_OK) {
    int code = 0, flags = 0;
    const esp_err_t tlsErr = esp_http_client_get_and_clear_last_tls_error(c, &code, &flags);
    g_why = transportWhy(openErr, tlsErr, code, flags);
    g_oom = netcfg::tlsOutOfMemory(code, esp_err_to_name(tlsErr != ESP_OK ? tlsErr : openErr));
    if (g_oom) g_why = String("the gateway ran out of memory for the TLS session (mbedTLS -0x7F00): see `mem`") +
                       g_why.substring(g_why.indexOf(" ["));
    LOGW("yeelock", "cloud: %s", g_why.c_str());
  }
  if (openErr == ESP_OK) {
    bool sent = !post || esp_http_client_write(c, body, (int)bodyLen) == (int)bodyLen;
    if (sent && esp_http_client_fetch_headers(c) >= 0) {
      status = esp_http_client_get_status_code(c);
      char* buf = (char*)bigAlloc(MAX_ANSWER + 1);
      size_t n = 0;
      if (buf) {
        for (;;) {
          int r = esp_http_client_read(c, buf + n, (int)(MAX_ANSWER - n));
          if (r <= 0) break;
          n += (size_t)r;
          if (n >= MAX_ANSWER) break;
        }
        buf[n] = 0;
        *answer = buf;
        *answerLen = n;
      }
    }
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  for (unsigned i = 0; i < auth.length(); i++) auth.setCharAt(i, 0);
  return status;
}

// (1.0.2) On -0x7F00 (no memory for the TLS session) the web server's sessions are closed once
// (browsers reconnect by themselves) and the request is tried again.
static int exchange(const char* url, bool post, const char* body, size_t bodyLen, const char* bearer,
                    char** answer, size_t* answerLen) {
  int st = exchangeOnce(url, post, body, bodyLen, bearer, answer, answerLen);
  if (st < 0 && g_oom) {
    https::dropSessions();
    delay(400);
    mem::log("yeelock", "retrying after closing the web sessions");
    st = exchangeOnce(url, post, body, bodyLen, bearer, answer, answerLen);
  }
  return st;
}

static void dropAnswer(char* a, size_t n) {
  if (!a) return;
  secureZero(a, n);
  bigFree(a);
}

int cloudFetch(const char* zone, const char* username, const char* password, CloudLock* out,
               size_t max, String& err) {
  if (!validZone(zone)) { err = "zone: the country calling code, digits only (e.g. 420)"; return -1; }
  if (!validUsername(username)) { err = "username: the phone number without the country code"; return -1; }
  // a certificate can't be checked against a clock in 1970: say so instead of "not trusted"
  if ((long)time(nullptr) < 1700000000L) {
    err = "the gateway's clock is not set yet (no NTP?): wait a minute, or pair it with ZIGMon, which sets it";
    return -1;
  }
  const size_t CAP = 768;
  char* body = (char*)bigAlloc(CAP);
  char* url = (char*)bigAlloc(CAP + 64);
  char token[512] = {0};
  int count = -1;
  do {
    if (!body || !url) { err = "out of memory"; break; }
    size_t bl = buildTokenBody(zone, username, password, body, CAP);
    if (bl == (size_t)-1) { err = "username or password too long"; break; }

    char* ans = nullptr;
    size_t al = 0;
    // A form body (works with the real cloud, seen on a real gateway). yeehack sends the same
    // fields as URL parameters; a server that wants them there answers invalid_request, and
    // then (only then) we ask once more that way. The URL is never logged.
    int st = exchange(CLOUD_TOKEN_URL, true, body, bl, nullptr, &ans, &al);
    if (st == 400 && ans && strstr(ans, "invalid_request")) {
      dropAnswer(ans, al);
      snprintf(url, CAP + 64, "%s?%s", CLOUD_TOKEN_URL, body);
      st = exchange(url, true, "", 0, nullptr, &ans, &al);
      secureZero(url, CAP + 64);
    }
    secureZero(body, CAP);
    if (st < 0) {
      dropAnswer(ans, al);
      err = String("could not reach api.yeeloc.com: ") + (g_why.length() ? g_why : String("a transport error"));
      break;
    }
    {
      JsonDocument filter(jsonAlloc());   // (1.3.0, RAM) PSRAM
      filter["access_token"] = true;
      filter["error"] = true;
      filter["error_description"] = true;
      filter["message"] = true;
      filter["msg"] = true;
      JsonDocument d(jsonAlloc());
      DeserializationError e = ans ? deserializeJson(d, ans, al, DeserializationOption::Filter(filter))
                                   : DeserializationError(DeserializationError::EmptyInput);
      const char* t = e ? nullptr : d["access_token"].as<const char*>();
      if (st != 200 || !t || !*t || strlen(t) >= sizeof token) {
        if (st == 400 || st == 401) err = "the Yeelock account rejected the login (zone, phone number, password?)";
        else err = String("unexpected answer from the Yeelock cloud (HTTP ") + st + ")";
        // what the cloud itself said, so a wrong password and a wrong request look different -
        // printable characters only, at most 120, and never anything that holds the password
        const char* said = nullptr;
        for (const char* k : {"error_description", "message", "msg", "error"}) {
          if (!e && d[k].is<const char*>() && *d[k].as<const char*>()) { said = d[k].as<const char*>(); break; }
        }
        if (said && !(password && *password && strstr(said, password))) {
          String s;
          for (const char* q = said; *q && s.length() < 120; q++) s += (*q >= 32 && *q < 127) ? *q : '?';
          err += String(" - the cloud said: \"") + s + "\" (HTTP " + st + ")";
        }
        d.clear();
        dropAnswer(ans, al);
        break;
      }
      copyStr(token, sizeof token, t);
      d.clear();
      dropAnswer(ans, al);
    }

    st = exchange(CLOUD_LOCKS_URL, false, nullptr, 0, token, &ans, &al);
    secureZero(token, sizeof token);
    if (st != 200 || !ans) {
      dropAnswer(ans, al);
      err = String("the lock list could not be read (HTTP ") + st + ")";
      break;
    }
    JsonDocument filter(jsonAlloc());   // (1.3.0, RAM) PSRAM
    filter[0]["lock_name"] = true;
    filter[0]["lock_sn"] = true;
    filter[0]["ble_sign_key"] = true;
    JsonDocument d(jsonAlloc());
    DeserializationError e = deserializeJson(d, ans, al, DeserializationOption::Filter(filter),
                                             DeserializationOption::NestingLimit(4));
    dropAnswer(ans, al);
    if (e || !d.is<JsonArray>()) { err = "unexpected lock list from the Yeelock cloud"; break; }
    count = 0;
    for (JsonObjectConst o : d.as<JsonArrayConst>()) {
      if ((size_t)count >= max) break;
      const char* sn = o["lock_sn"] | "";
      const char* nm = o["lock_name"] | "";
      const char* key = o["ble_sign_key"] | "";
      CloudLock& cl = out[count];
      memset(&cl, 0, sizeof cl);
      if (!isValidSn(sn)) continue;
      copyStr(cl.sn, sizeof cl.sn, sn);
      if (!copyStr(cl.name, sizeof cl.name, nm) || !isCleanText(cl.name, 40) || !cl.name[0])
        snprintf(cl.name, sizeof cl.name, "Yeelock %s", cl.sn);
      cl.keyLen = (uint8_t)parseSignKey(key, cl.key);  // 0 if the account has no key for it
      count++;
    }
    d.clear();
  } while (false);
  secureZero(token, sizeof token);
  if (body) { secureZero(body, CAP); bigFree(body); }
  if (url) { secureZero(url, CAP + 64); bigFree(url); }
  if (count >= 0) LOGI("yeelock", "cloud import: %d lock(s) in the account", count);
  else LOGW("yeelock", "cloud import failed: %s", err.c_str());
  return count;
}

}  // namespace yeelock
}  // namespace gw

#else  // !GW_YEELOCK_CLOUD

namespace gw {
namespace yeelock {
int cloudFetch(const char*, const char*, const char*, CloudLock*, size_t, String& err) {
  err = "this firmware was built without the cloud import (GW_YEELOCK_CLOUD 0)";
  return -1;
}
}  // namespace yeelock
}  // namespace gw

#endif
