// ZIGMon ESP32 Gateway - firmware updates over HTTP (1.0.3, PROTOCOL.md 10.2): the signed
// /zigmon/v1/firmware/* and the web UI's /api/fw/* share these handlers and core_ota's writer.
// Called WITHOUT the gateway lock: the flash work (writing, verifying) must not hold it.
#include "api.h"

#include "core_ghupdate.h"
#include "core_json.h"
#include "core_log.h"
#include "core_ota.h"
#include "core_storage.h"
#include "core_util.h"
#include "gw_config.h"
#if GW_IS_LINUX
#include <vector>
#include "backup_logic.h"
#include "core_ed25519.h"
#include "core_board.h"
#include "core_ghlogic.h"
#include "core_marker.h"
#include "linux_platform.h"
#endif

namespace gw {
namespace api {

namespace {

void okRebooting(https::Response& r) { r.body = "{\"ok\":true,\"rebooting\":true}"; }

void fail(https::Response& r, int st, const String& err) { https::error(r, st, err.length() ? err.c_str() : "failed"); }

// (1.1.1) withStorage: GET /zigmon/v1/firmware also carries the partitions (PROTOCOL.md 10.5).
void statusOut(https::Response& r, bool withStorage = false) {
  JsonDocument d(jsonAlloc());
  ota::status(d.to<JsonObject>());
  if (withStorage) storage::toJson(d["storage"].to<JsonObject>());
  serializeJson(d, r.body);
}

#if GW_IS_LINUX
// (Pi, helper 3) ZIGMon 5.93.2+ sends with the image the firmware.json that names it and its signature (base64:
// "manifest", "manifest_sig"): kept beside the slots when signed by the release key and naming this chip, board and
// SHA-256, so the root helper can take the image's system files (it checks all of it again itself).
void stashManifest(JsonObjectConst in, const char* sha) {
  const char* m64 = in["manifest"] | "";
  const char* s64 = in["manifest_sig"] | "";
  if (!*m64 || !*s64 || !sha || strlen(sha) != 64) return;
  size_t mcap = strlen(m64) * 3 / 4 + 4, ml = 0, sl = 0;
  if (mcap > 262144) return;
  std::vector<uint8_t> man(mcap), sig(80);
  if (!backup::b64Decode(m64, strlen(m64), man.data(), man.size(), &ml) ||
      !backup::b64Decode(s64, strlen(s64), sig.data(), sig.size(), &sl) || sl != gh::SIG_LEN ||
      !ed25519::verify(sig.data(), gh::RELEASE_KEY, man.data(), ml)) {
    LOGW("fw", "the firmware.json sent with the image is not signed by the release key: not kept");
    return;
  }
  gh::Manifest mf;
  char why[96] = {0};
  if (!gh::parseManifest((const char*)man.data(), ml, GW_CHIP_NAME, GW_BOARD_KEY, &mf, why, sizeof why) || !mf.hasBuild ||
      strcasecmp(mf.build.sha256, sha) != 0) {
    LOGW("fw", "the firmware.json sent with the image does not name it: not kept");
    return;
  }
  gwLinuxStashSigned(man.data(), ml, sig.data(), sl, mf.build.sha256);
}
#endif

void beginFw(JsonObjectConst in, ota::By by, https::Response& r) {
  JsonVariantConst sz = in["size"], dg = in["downgrade"];
  if (!sz.is<uint32_t>()) { https::error(r, 400, "size: the image's size in bytes"); return; }
  if (!dg.isNull() && !dg.is<bool>()) { https::error(r, 400, "downgrade: true or false"); return; }
  ota::BeginArgs a;
  a.size = sz.as<uint32_t>();
  a.sha256 = jstr(in, "sha256", 64);
  a.version = jstr(in, "version", 17);
  a.downgrade = dg | false;
  a.chip = jstr(in, "chip", 11);
  JsonVariantConst gs = in["gentle"];
  if (!gs.isNull() && !gs.is<bool>()) { https::error(r, 400, "gentle: true or false"); return; }
  a.gentle = gs | false;                         // (1.15.8) the new image's first start at a low Wi-Fi power
  String err;
  bool needDown = false;
  int st = ota::beginUpdate(by, a, err, &needDown);
#if GW_IS_LINUX
  if (!st) stashManifest(in, a.sha256);   // (Pi, helper 3) ZIGMon's signed firmware.json for this image, when it sends it
#endif
  if (st) {
    if (needDown) {
      JsonDocument d(jsonAlloc());
      d["ok"] = false;
      d["error"] = err;
      d["downgrade_required"] = true;
      r.status = st;
      serializeJson(d, r.body);
    } else {
      fail(r, st, err);
    }
    return;
  }
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  d["chunk"] = GW_OTA_CHUNK;
  serializeJson(d, r.body);
}

}  // namespace

bool fwRoute(const char* sub, bool post, JsonObjectConst in, ota::By by, const char* who, https::Response& r) {
  String err;
  // (1.1.0) updates straight from GitHub: the web UI's (core_ghupdate.h)
  if (by == ota::By::Web && strncmp(sub, "/github", 7) == 0 && (sub[7] == 0 || sub[7] == '/'))
    return ghupdate::webRoute(sub + 7, post, in, r);
  if (!*sub) {
    if (post) return false;
    statusOut(r, by == ota::By::Zigmon);
    return true;
  }
  if (!post) return false;
  if (strcmp(sub, "/begin") == 0) {
    beginFw(in, by, r);
  } else if (strcmp(sub, "/finish") == 0) {
    int st = ota::finish(by, err);
    if (st) fail(r, st, err);
    else okRebooting(r);
  } else if (strcmp(sub, "/abort") == 0) {
    ota::abort(who);
    r.body = "{\"ok\":true}";
  } else if (strcmp(sub, "/rollback") == 0) {
    int st = ota::rollback(who, err);
    if (st) fail(r, st, err);
    else okRebooting(r);
  } else if (strcmp(sub, "/offer") == 0 && by == ota::By::Zigmon) {
    size_t kept = 0;
    int st = ota::setOffer(in["versions"].as<JsonArrayConst>(), err, &kept, in["request_answer"].as<JsonObjectConst>());
    if (st) { fail(r, st, err); return true; }
    JsonDocument d(jsonAlloc());
    d["ok"] = true;
    d["kept"] = kept;
    serializeJson(d, r.body);
  } else if (strcmp(sub, "/boot-other") == 0 && by == ota::By::Web) {   // (1.3.0) another firmware (SLZB OS)
    if (!(in["confirm"].is<bool>() && in["confirm"].as<bool>())) { fail(r, 400, String("confirm: true")); return true; }
    int st = ota::bootOther(who, err);
    if (st) fail(r, st, err);
    else okRebooting(r);
  } else if (strcmp(sub, "/mark-valid") == 0 && by == ota::By::Web) {
    int st = ota::markValid(who, err);
    if (st) fail(r, st, err);
    else statusOut(r);
  } else if (strcmp(sub, "/request") == 0 && by == ota::By::Web) {
    int st = ota::requestInstall(jstr(in, "version", 17), err);
    if (st) fail(r, st, err);
    else statusOut(r);
  } else if (strcmp(sub, "/request/again") == 0 && by == ota::By::Web) {   // (1.3.3)
    int st = ota::requestAgain(err);
    if (st) fail(r, st, err);
    else statusOut(r);
  } else if (strcmp(sub, "/request/cancel") == 0 && by == ota::By::Web) {
    ota::cancelRequest();
    statusOut(r);
  } else {
    return false;
  }
  return true;
}

void fwChunk(httpd_req_t* req, ota::By by, const uint8_t* data, size_t len, https::Response& r) {
  char q[64], v[16];
  uint32_t offset = 0;
  if (httpd_req_get_url_query_str(req, q, sizeof q) != ESP_OK || httpd_query_key_value(q, "offset", v, sizeof v) != ESP_OK ||
      !parseU32(v, &offset)) {
    https::error(r, 400, "offset: the chunk's byte offset (?offset=N)");
    return;
  }
  String err;
  uint32_t received = 0, expect = 0, retry = 0;
  int st = ota::chunk(by, offset, data, len, err, &received, &expect, &retry);
  JsonDocument d(jsonAlloc());
  if (st) {
    d["ok"] = false;
    d["error"] = err;
    if (st == 409 && expect != UINT32_MAX) d["expect"] = expect;
    if (st == 429) d["retry_in"] = retry;
    r.status = st;
  } else {
    d["ok"] = true;
    d["received"] = received;
  }
  serializeJson(d, r.body);
}

}  // namespace api
}  // namespace gw
