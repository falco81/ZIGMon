// ZIGMon ESP32 Gateway - (1.3) the routes of the fallback Wi-Fi networks, restarts and recovery (safe mode), and the
// configuration backup, for both APIs (PROTOCOL.md 16.6, 16.7, 17):
//   web UI (session + CSRF)  GET/POST /api/wifi/nets, GET/POST /api/recovery, POST /api/recovery/leave-safe,
//                            /api/backup/{info,export,chunk,preview,apply,clear}
//   ZIGMon (signed)          /zigmon/v1/backup/{info,export,chunk,preview,apply,clear}
#include "api.h"

#include "core_auth.h"
#include "core_backup.h"
#include "core_health.h"
#include "core_json.h"
#include "core_log.h"
#include "core_sys.h"
#include "core_util.h"
#include "core_wifimulti.h"

namespace gw {
namespace api {

namespace {
void okDoc(https::Response& r, JsonDocument& d) {
  if (d["ok"].isNull()) d["ok"] = true;
  serializeJson(d, r.body);
}
}  // namespace

bool extraWeb(const char* route, bool post, JsonObjectConst in, https::Response& r, bool* backupLater) {
  *backupLater = false;
  if (!strcmp(route, "/wifi/nets")) {
    if (post) {
      String err;
      int st = wifimulti::set(in, "web UI", err);
      if (st) { https::error(r, st, err.c_str()); return true; }
    }
    JsonDocument d(jsonAlloc());
    wifimulti::status(d.to<JsonObject>());
    okDoc(r, d);
    return true;
  }
  if (!strcmp(route, "/recovery")) {
    if (post) {
      String err;
      int st = health::set(in, "web UI", err);
      if (st) { https::error(r, st, err.c_str()); return true; }
    }
    JsonDocument d(jsonAlloc());
    health::status(d.to<JsonObject>());
    okDoc(r, d);
    return true;
  }
  if (!strcmp(route, "/recovery/leave-safe") && post) {
    if (!health::safeMode()) { https::error(r, 409, "not in safe mode"); return true; }
    health::leaveSafeMode("the web UI");
    r.body = "{\"ok\":true,\"rebooting\":true}";
    return true;
  }
  if (!strncmp(route, "/backup/", 8)) {
    *backupLater = true;
    return true;
  }
  return false;
}

// Without the gateway lock: the KDF and the NVS work take a while.
void backupRoute(const char* sub, bool post, JsonObjectConst in, const char* who, https::Response& r) {
  String err;
  if (!strcmp(sub, "/info") && !post) {
    JsonDocument d(jsonAlloc());
    char h[65];
    backup::configHash(h);
    d["config_hash"] = h;
    size_t mod = 0;
    d["entries"] = backup::entryCount(&mod);
    d["module_entries"] = mod;
    d["upload_cap"] = backup::uploadCap();
    d["format"] = 1;
    {
      Guard g;
      d["safe_mode"] = health::safeMode();
    }
    okDoc(r, d);
    return;
  }
  if (!post) { https::error(r, 405, "POST expected"); return; }
  if (!strcmp(sub, "/export")) {
    bool secrets = in["secrets"] | false;
    // (1.6.1) every secret unencrypted: on the web page only with the admin password typed again and "plaintext"; from
    // ZIGMon with its key for this gateway (it shows it to its administrators only, behind its PIN)
    bool plain = in["plain"] | false;
    if (plain) {
      bool fromZigmon = !strcmp(who, "ZIGMon");
      if (fromZigmon) {
        if (!isHex(in["key"] | "", 64)) { https::error(r, 400, "key: 64 hex characters"); return; }
      } else {
        if (strcmp(in["confirm"] | "", "plaintext") != 0) { https::error(r, 400, "type plaintext to confirm"); return; }
        Recheck rc;
        {
          Guard g;
          rc = auth::recheck(in["password"] | "");
        }
        if (rc == Recheck::Locked) { https::error(r, 429, "too many wrong passwords: wait a while"); return; }
        if (rc != Recheck::Ok) { https::error(r, 403, "the admin password is wrong"); return; }
      }
      String out;
      int st = backup::exportJson(true, "", out, err, true);
      if (st) { https::error(r, st, err.c_str()); return; }
      LOGW("backup", "a PLAIN export (secrets unencrypted) was taken by %s", who);
      r.body = out;
      return;
    }
    // a passphrase typed by a person, or the 64 hex characters of the key ZIGMon keeps for this gateway
    const char* pass = in["key"].is<const char*>() ? (in["key"] | "") : (in["passphrase"] | "");
    if (in["key"].is<const char*>() && !isHex(pass, 64)) { https::error(r, 400, "key: 64 hex characters"); return; }
    String out;
    int st = backup::exportJson(secrets, pass, out, err);
    if (st) { https::error(r, st, err.c_str()); return; }
    LOGI("backup", "a backup was taken by %s%s", who, secrets ? " (secrets sealed)" : "");
    r.body = out;
    return;
  }
  const char* pass = in["key"].is<const char*>() ? (in["key"] | "") : (in["passphrase"] | "");
  if (!strcmp(sub, "/preview")) {
    JsonDocument d(jsonAlloc());
    int st = backup::preview(pass, d.to<JsonObject>(), err);
    if (st) { https::error(r, st, err.c_str()); return; }
    okDoc(r, d);
    return;
  }
  if (!strcmp(sub, "/apply")) {
    // (a restore works in safe mode too: a bad setting may be what crashed it)
    JsonDocument d(jsonAlloc());
    int st = backup::apply(in["sections"].as<JsonArrayConst>(), pass, in["confirm"] | "", d.to<JsonObject>(), err);
    if (st) { https::error(r, st, err.c_str()); return; }
    LOGW("backup", "restore asked by %s", who);
    okDoc(r, d);
    return;
  }
  if (!strcmp(sub, "/clear")) {
    backup::uploadClear();
    r.body = "{\"ok\":true}";
    return;
  }
  https::error(r, 404, "not found");
}

void backupChunk(httpd_req_t* req, const uint8_t* data, size_t n, https::Response& r) {
  char q[48], v[16];
  uint32_t off = 0;
  if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "offset", v, sizeof v) == ESP_OK)
    parseU32(v, &off);
  uint32_t total = 0;
  String err;
  int st = backup::uploadChunk(off, data, n, &total, err);
  JsonDocument d(jsonAlloc());
  if (st) {
    d["ok"] = false;
    d["error"] = err;
    if (st == 409) d["expect"] = total;
    r.status = st;
    serializeJson(d, r.body);
    return;
  }
  d["ok"] = true;
  d["received"] = total;
  serializeJson(d, r.body);
}

}  // namespace api
}  // namespace gw
