// ZIGMon ESP32 Gateway - Tuya locks: "Import from my Tuya cloud project" (see tuyalock_cloud.h).
//
// Tuya's documented OpenAPI (as tinytuya, MIT, uses it; re-implemented):
//   GET /v1.0/token?grant_type=1                                   -> result.access_token
//   GET /v1.0/iot-01/associated-users/devices?[last_row_key=..&]size=20
//                                                                  -> result.devices[] {id, name, local_key, uuid,
//                                                                     category}, has_more, last_row_key
//   GET /v1.0/devices/factory-infos?device_ids=a,b                 -> result[] {id, uuid}   (only for missing uuids)
#include "tuyalock_cloud.h"

#if GW_TUYALOCK_CLOUD

#include <ArduinoJson.h>
#include <sys/time.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"

#include "core_https.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_netcfg.h"
#include "core_util.h"
#include "tuyalock_proto.h"

namespace gw {
namespace tuyalock {

static const size_t MAX_ANSWER = 65536;
static const int MAX_PAGES = 4;

static String g_why;
static bool g_oom = false;

static String transportWhy(const char* host, esp_err_t openErr, esp_err_t tlsErr, int tlsCode, int tlsFlags) {
  String n = String(esp_err_to_name(tlsErr != ESP_OK ? tlsErr : openErr));
  String what;
  if (n.indexOf("RESOLVE") >= 0 || n.indexOf("DNS") >= 0) what = String("the name ") + host + " does not resolve (DNS)";
  else if (tlsFlags != 0 || n.indexOf("VERIFY") >= 0 || n.indexOf("CERT") >= 0)
    what = "its certificate is not trusted by the gateway's certificate bundle";
  else if (n.indexOf("CONNECT") >= 0 || n.indexOf("TIMEOUT") >= 0 || n.indexOf("SOCKET") >= 0)
    what = String("no connection to ") + host + " (a firewall, or no internet on this Wi-Fi?)";
  else if (n.indexOf("HANDSHAKE") >= 0) what = "the TLS handshake failed";
  else what = "a transport error";
  char tail[96];
  snprintf(tail, sizeof tail, " [%s, mbedTLS -0x%04X, flags 0x%X]", n.c_str(), (unsigned)(tlsCode < 0 ? -tlsCode : tlsCode),
           (unsigned)tlsFlags);
  return what + tail;
}

// One signed GET. The answer goes into a PSRAM buffer the caller wipes and frees. Returns the HTTP
// status, or -1 on a transport/TLS error (g_why says which).
static int getOnce(const char* host, const char* path, const char* id, const char* secret, const char* token,
                   char** answer, size_t* answerLen) {
  *answer = nullptr;
  *answerLen = 0;
  String url = String("https://") + host + path;
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  char t[24];
  snprintf(t, sizeof t, "%lld", (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000);
  char sign[65];
  cloudSign(id, secret, token, t, "GET", "", path, sign);

  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.method = HTTP_METHOD_GET;
  cfg.timeout_ms = 15000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;   // verified TLS, hostname checked
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 1536;
  cfg.disable_auto_redirect = true;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) { secureZero(sign, sizeof sign); return -1; }
  esp_http_client_set_header(c, "Accept", "application/json");
  esp_http_client_set_header(c, "User-Agent", "ZIGMon-Gateway");
  esp_http_client_set_header(c, "client_id", id);
  esp_http_client_set_header(c, "sign", sign);
  esp_http_client_set_header(c, "t", t);
  esp_http_client_set_header(c, "sign_method", "HMAC-SHA256");
  if (token && *token) esp_http_client_set_header(c, "access_token", token);
  int status = -1;
  g_why = "";
  g_oom = false;
  mem::log("tuyalock", "before TLS to the Tuya cloud");
  const esp_err_t openErr = esp_http_client_open(c, 0);
  if (openErr != ESP_OK) {
    int code = 0, flags = 0;
    const esp_err_t tlsErr = esp_http_client_get_and_clear_last_tls_error(c, &code, &flags);
    g_why = transportWhy(host, openErr, tlsErr, code, flags);
    g_oom = netcfg::tlsOutOfMemory(code, esp_err_to_name(tlsErr != ESP_OK ? tlsErr : openErr));
    if (g_oom) g_why = String("the gateway ran out of memory for the TLS session (mbedTLS -0x7F00): see `mem`") +
                       g_why.substring(g_why.indexOf(" ["));
    LOGW("tuyalock", "cloud: %s", g_why.c_str());
  } else if (esp_http_client_fetch_headers(c) >= 0) {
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
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  secureZero(sign, sizeof sign);
  return status;
}

static int get(const char* host, const char* path, const char* id, const char* secret, const char* token, char** answer,
               size_t* answerLen) {
  int st = getOnce(host, path, id, secret, token, answer, answerLen);
  if (st < 0 && g_oom) {
    https::dropSessions();
    delay(400);
    st = getOnce(host, path, id, secret, token, answer, answerLen);
  }
  return st;
}

static void dropAnswer(char* a, size_t n) {
  if (!a) return;
  secureZero(a, n);
  bigFree(a);
}

// What the cloud said when it said no, with a hint for the usual causes.
static String cloudSaid(JsonDocument& d) {
  long code = d["code"] | 0L;
  const char* msg = d["msg"] | "";
  String s;
  for (const char* q = msg; *q && s.length() < 120; q++) s += (*q >= 32 && *q < 127) ? *q : '?';
  String hint;
  if (code == 1004) hint = "the Access Secret is wrong";
  else if (code == 1005 || code == 2009) hint = "the Access ID is wrong, or the project is in another data centre";
  else if (code == 1013) hint = "the gateway's clock is off (NTP?)";
  else if (code == 1106 || code == 28841105 || code == 1100) hint = "the project may not use this API: in the cloud project, "
                                                                       "Service API, add \"IoT Core\" (and \"Authorization\")";
  else if (code == 1010 || code == 1011) hint = "the token was refused: try again";
  String out = String("the Tuya cloud said: ") + (s.length() ? "\"" + s + "\"" : String("no")) + " (code " + code + ")";
  if (hint.length()) out += String(" - ") + hint;
  return out;
}

static bool plainId(const char* s) {
  if (!s || !*s) return false;
  for (; *s; s++)
    if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z'))) return false;
  return true;
}

int cloudFetch(const char* region, const char* id, const char* secret, CloudDevice* out, size_t max, String& err) {
  const char* host = cloudHost(region);
  if (!host) { err = "data centre: eu, we, us, ue, in, cn or sg"; return -1; }
  if (!validAccessId(id)) { err = "Access ID: the letters and digits from the cloud project's Overview"; return -1; }
  if (!validAccessSecret(secret)) { err = "Access Secret: the letters and digits from the cloud project's Overview"; return -1; }
  if ((long)time(nullptr) < 1700000000L) {
    err = "the gateway's clock is not set yet (no NTP?): wait a minute, or pair it with ZIGMon, which sets it";
    return -1;
  }
  char token[160] = {0};
  char* ans = nullptr;
  size_t al = 0;
  int count = -1;
  do {
    int st = get(host, "/v1.0/token?grant_type=1", id, secret, nullptr, &ans, &al);
    if (st < 0) {
      dropAnswer(ans, al);
      err = String("could not reach ") + host + ": " + (g_why.length() ? g_why : String("a transport error"));
      break;
    }
    {
      JsonDocument f(jsonAlloc());
      f["success"] = true; f["code"] = true; f["msg"] = true; f["result"]["access_token"] = true;
      JsonDocument d(jsonAlloc());
      DeserializationError e = ans ? deserializeJson(d, ans, al, DeserializationOption::Filter(f))
                                   : DeserializationError(DeserializationError::EmptyInput);
      dropAnswer(ans, al);
      ans = nullptr;
      const char* t = e ? nullptr : d["result"]["access_token"].as<const char*>();
      if (e || !(d["success"] | false) || !t || !*t || strlen(t) >= sizeof token) {
        err = e ? String("unexpected answer from the Tuya cloud (HTTP ") + st + ")" : cloudSaid(d);
        d.clear();
        break;
      }
      copyStr(token, sizeof token, t);
      d.clear();
    }

    count = 0;
    char row[72] = {0};
    char path[160];
    bool more = true;
    for (int page = 0; more && page < MAX_PAGES && (size_t)count < max; page++) {
      if (!devicesPath(row, path, sizeof path)) break;
      st = get(host, path, id, secret, token, &ans, &al);
      if (st < 0 || !ans) {
        dropAnswer(ans, al);
        ans = nullptr;
        err = String("the device list could not be read: ") + (g_why.length() ? g_why : String("HTTP ") + st);
        count = -1;
        break;
      }
      JsonDocument f(jsonAlloc());
      f["success"] = true; f["code"] = true; f["msg"] = true;
      JsonObject fr = f["result"].to<JsonObject>();
      fr["has_more"] = true; fr["last_row_key"] = true;
      for (const char* k : {"devices", "list"}) {
        JsonObject one = fr[k][0].to<JsonObject>();
        one["id"] = true; one["name"] = true; one["local_key"] = true; one["uuid"] = true; one["category"] = true;
        one["mac"] = true;
        one["sec_key"] = true;   // (1.5.9) not in Tuya's documented answer: taken if a project ever gives it
        one["secKey"] = true;
        one["status"][0]["code"] = true;   // (1.5.8) a lock's ble_unlock_check is one of its status items
        one["status"][0]["value"] = true;
      }
      JsonDocument d(jsonAlloc());
      DeserializationError e = deserializeJson(d, ans, al, DeserializationOption::Filter(f),
                                               DeserializationOption::NestingLimit(6));
      dropAnswer(ans, al);
      ans = nullptr;
      if (e || !(d["success"] | false)) {
        err = e ? String("unexpected device list from the Tuya cloud (HTTP ") + st + ")" : cloudSaid(d);
        d.clear();
        count = -1;
        break;
      }
      JsonArrayConst arr = d["result"]["devices"].is<JsonArrayConst>() ? d["result"]["devices"].as<JsonArrayConst>()
                                                                        : d["result"]["list"].as<JsonArrayConst>();
      for (JsonObjectConst o : arr) {
        if ((size_t)count >= max) break;
        if (cloudDevice(o["name"] | "", o["id"] | "", o["local_key"] | "", o["uuid"] | "", o["category"] | "",
                        &out[count], o["mac"] | "")) {
          const char* sk = o["sec_key"] | (o["secKey"] | "");
          if (validSecKey(sk)) copyStr(out[count].sec, sizeof out[count].sec, sk);
          for (JsonObjectConst st : o["status"].as<JsonArrayConst>())
            if (strcmp(st["code"] | "", "ble_unlock_check") == 0 && st["value"].is<const char*>())
              cloudCheck(&out[count], st["value"].as<const char*>());
          count++;
        }
      }
      more = d["result"]["has_more"] | false;
      const char* rk = d["result"]["last_row_key"] | "";
      if (!copyStr(row, sizeof row, rk)) more = false;
      d.clear();
    }
    if (count < 0) break;

    // (1.5.7) The uuid and the Bluetooth address of every lock (one request for up to 20): the address finds a
    // lock whose advertisement does not give its uuid away. Tuya's "factory-infos" lists both; the iot-03 path first
    // (what the Home Assistant Tuya BLE integration reads), the older one when a project does not have it.
    String ids;
    int asked = 0;
    for (int i = 0; i < count && asked < 20; i++) {
      if ((out[i].uuid[0] && out[i].mac[0]) || !out[i].lock || !plainId(out[i].id)) continue;
      if (ids.length()) ids += ",";
      ids += out[i].id;
      asked++;
    }
    for (int tryN = 0; asked && tryN < 2; tryN++) {
      String p = String(tryN == 0 ? "/v1.0/iot-03/devices/factory-infos?device_ids=" : "/v1.0/devices/factory-infos?device_ids=") + ids;
      st = get(host, p.c_str(), id, secret, token, &ans, &al);
      bool good = false;
      if (st == 200 && ans) {
        JsonDocument f(jsonAlloc());
        f["success"] = true;
        f["result"][0]["id"] = true;
        f["result"][0]["uuid"] = true;
        f["result"][0]["mac"] = true;
        JsonDocument d(jsonAlloc());
        if (!deserializeJson(d, ans, al, DeserializationOption::Filter(f), DeserializationOption::NestingLimit(4)) &&
            (d["success"] | false)) {
          good = true;
          for (JsonObjectConst o : d["result"].as<JsonArrayConst>()) {
            const char* did = o["id"] | "";
            const char* u = o["uuid"] | "";
            const char* m = o["mac"] | "";
            for (int i = 0; i < count; i++) {
              if (strcmp(out[i].id, did) != 0) continue;
              if (!out[i].uuid[0] && validUuid(u)) copyStr(out[i].uuid, sizeof out[i].uuid, u);
              if (!out[i].mac[0]) normMac(m, out[i].mac);
            }
          }
        }
        d.clear();
      }
      dropAnswer(ans, al);
      ans = nullptr;   // not fatal: Scan finds a lock's uuid too
      if (good) break;
    }
    int macs = 0;
    for (int i = 0; i < count; i++) macs += out[i].lock && out[i].mac[0];
    if (asked) LOGI("tuyalock", "cloud import: the Bluetooth address of %d lock(s) known", macs);

    // (1.5.8) A lock whose list entry had no ble_unlock_check: its status asked for on its own (the check opens many
    // furniture locks by DP 71, as ha_tuya_ble reads it). Not fatal: without it DP 71 goes empty.
    int checks = 0, lockN = 0;
    for (int i = 0; i < count; i++) {
      if (!out[i].lock) continue;
      lockN++;
      if (out[i].check[0] || !plainId(out[i].id) || lockN > 10) { checks += out[i].check[0] != 0; continue; }
      String sp = String("/v1.0/devices/") + out[i].id + "/status";
      st = get(host, sp.c_str(), id, secret, token, &ans, &al);
      if (st == 200 && ans) {
        JsonDocument f(jsonAlloc());
        f["success"] = true;
        f["result"][0]["code"] = true;
        f["result"][0]["value"] = true;
        JsonDocument d(jsonAlloc());
        if (!deserializeJson(d, ans, al, DeserializationOption::Filter(f), DeserializationOption::NestingLimit(4)) &&
            (d["success"] | false)) {
          for (JsonObjectConst o : d["result"].as<JsonArrayConst>())
            if (strcmp(o["code"] | "", "ble_unlock_check") == 0 && o["value"].is<const char*>())
              cloudCheck(&out[i], o["value"].as<const char*>());
        }
        d.clear();
      }
      dropAnswer(ans, al);
      ans = nullptr;
      checks += out[i].check[0] != 0;
    }
    if (lockN) LOGI("tuyalock", "cloud import: the unlock check of %d of %d lock(s) known", checks, lockN);
  } while (false);
  dropAnswer(ans, al);
  secureZero(token, sizeof token);
  if (count >= 0) LOGI("tuyalock", "cloud import: %d device(s) in the linked accounts", count);
  else LOGW("tuyalock", "cloud import failed: %s", err.c_str());
  return count;
}

}  // namespace tuyalock
}  // namespace gw

#else  // !GW_TUYALOCK_CLOUD

namespace gw {
namespace tuyalock {
int cloudFetch(const char*, const char*, const char*, CloudDevice*, size_t, String& err) {
  err = "this firmware was built without the cloud import (GW_TUYALOCK_CLOUD 0)";
  return -1;
}
}  // namespace tuyalock
}  // namespace gw

#endif
