// ZIGMon ESP32 Gateway - the signed ZIGMon API (contract section 5).
#include "api.h"

#include <WiFi.h>

#include "core_announce.h"
#include "core_auth.h"
#include "core_board.h"
#include "core_board_hw.h"

#include "core_config.h"
#include "core_datafs.h"
#include "core_events.h"
#include "core_fallback.h"
#include "core_health.h"
#include "core_json.h"
#include "core_known.h"
#include "core_zbnames.h"
#include "mod_wifisniff.h"
#include "mod_screen.h"
#include "mod_deck.h"
#include "core_sdcard.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_https.h"
#include "core_net.h"
#include "core_pairing.h"
#include "core_radiofw.h"
#include "core_efr32.h"
#include "core_ghupdate.h"
#include "mod_efr32radio.h"
#include "core_ti.h"
#include "mod_tiradio.h"
#include "core_proto.h"
#include "core_sdfm.h"
#include "core_registry.h"
#include "core_signal.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace api {

static proto::ReplayRing& replayRing() {   // (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM)
  static proto::ReplayRing* p = bigNew<proto::ReplayRing>();
  return *p;
}

void routeOf(const char* uri, char* buf, size_t cap) {
  size_t n = 0;
  while (uri[n] && uri[n] != '?' && n + 1 < cap) {
    buf[n] = uri[n];
    n++;
  }
  buf[n] = 0;
}

void command(JsonObjectConst body, https::Response& r) {
  bool ok1, ok2;
  const char* entity = jstr(body, "entity", 47, &ok1);
  const char* action = jstr(body, "action", 15, &ok2);
  if (!ok1 || !ok2 || !*entity || !*action) {
    https::error(r, 400, "entity and action are required");
    return;
  }
  JsonObjectConst args = body["args"].as<JsonObjectConst>();
  if (!body["args"].isNull() && args.isNull()) {
    https::error(r, 400, "args must be an object");
    return;
  }
  Module* m = registry::ownerOf(entity);
  if (!m) {
    https::error(r, 404, "unknown entity");
    return;
  }
  CommandResult cr = m->command(entity, action, args);
  if (cr.status == 202) {
    JsonDocument d(jsonAlloc());
    d["ok"] = true;
    d["job"] = cr.job;
    r.status = 202;
    serializeJson(d, r.body);
  } else {
    https::error(r, cr.status, cr.error.length() ? cr.error.c_str() : "failed");
  }
}

// (1.12.0, PROTOCOL.md 24) POST|GET /zigmon/v1/m/<module>/<call>: a module's own signed calls (the audio module's
// status, play, stop, volume, capture, bt/...). With the lock held.
static void moduleCall(const char* rest, bool post, JsonObjectConst in, https::Response& r) {
  char id[16], name[24];
  size_t k = 0;
  while (rest[k] && rest[k] != '/' && k < sizeof id - 1) { id[k] = rest[k]; k++; }
  id[k] = 0;
  const char* nm = rest[k] == '/' ? rest + k + 1 : "";
  bool okName = *nm && strlen(nm) < sizeof name;
  for (const char* p = nm; okName && *p; p++)
    okName = (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-' || *p == '/';
  if (!isSlug(id, 13) || !okName) {
    https::error(r, 404, "not found");
    return;
  }
  copyStr(name, sizeof name, nm);
  Module* m = registry::find(id);
  if (!m) {
    https::error(r, 404, "no such module");
    return;
  }
  if (!m->enabled()) {
    https::error(r, 409, "the module is switched off");
    return;
  }
  JsonDocument d(jsonAlloc());
  String err;
  int st = m->zigmonCall(name, post, in, d.to<JsonObject>(), err);
  if (st >= 400) {
    https::error(r, st, err.length() ? err.c_str() : "failed");
    return;
  }
  r.status = st;
  serializeJson(d, r.body);
}

static void hello(https::Response& r) {
  JsonDocument d(jsonAlloc());
  d["v"] = GW_PROTOCOL_VERSION;
  d["id"] = gatewayId();
  d["name"] = config::net().name;
  d["fw"] = GW_FW_VERSION;
  d["model"] = chipModel();
  d["mac_tail"] = macTail();
  d["time_set"] = clockSet();
  d["uptime"] = (uint32_t)(millis() / 1000);
  d["rssi"] = net::rssi();
  d["boot"] = bootId();  // additive
  JsonArray mods = d["modules"].to<JsonArray>();  // additive: ids only
  for (size_t i = 0; i < registry::count(); i++) mods.add(registry::at(i)->id());
  if (signal::identifyAvailable()) d["identify"] = true;  // additive: POST /identify works
  if (uint32_t il = signal::identifyLeftS()) d["identify_left"] = il;   // (1.7.3) additive: it blinks, this long yet
  d["fw_update"] = true;            // (1.0.3) PROTOCOL.md 10.2: GET /firmware and the rest
  d["config"] = true;               // (1.0.3) 10.3: /config, /system, /password, /log, /nettest
  d["fw_build"] = ota::buildUnix();
  d["nettest"] = true;
  d["request_answers"] = true;      // (1.3.3) PROTOCOL.md 10.2: the offers' "request_answer" (ZIGMon answers a request)
#if GW_RADIO_FW
  // (1.3.0) PROTOCOL.md 14.7: the second radio's firmware, /zigmon/v1/radio-firmware*; (1.10.0) the SLZB-06U's CC2652P too
  // (radio_target "cc2652p": its modes' images, /radio-mode and /radio-router as the EFR32's)
  if (radiofw::available()) {
    d["radio_fw"] = true;
    d["radio_target"] = radiofw::TARGET;
    d["radio_modes"] = true;        // (radio modes) PROTOCOL.md 14.8: /zigmon/v1/radio-mode*
    d["radio_mode_images"] = true;  // (radio modes) a mode's image sent by ZIGMon: /radio-firmware/begin {"mode"}
    d["radio_mode_variants"] = true;  // (variants) several pins per mode: /radio-mode and /radio-firmware/begin {"variant"}
    d["radio_router"] = true;       // (1.3.8) PROTOCOL.md 14.9: GET /zigmon/v1/radio-router - the Zigbee router's network
  }
#endif              // (1.0.3) 10.4.17: POST/GET /nettest
#if GW_WITH_TI
  d["ti_radio"] = tiradio::available();   // (1.8.0) the SLZB-06U's CC2652P: /zigmon/v1/ti-radio*
#endif
  d["board"] = board::key();        // (Ethernet) additive: "generic" | "slzb-06mg26u"
  {   // (Pico) additive: the modules this board cannot run, and why (ZIGMon shows them as not available)
    size_t n = 0;
    board::unavailable(board::current(), &n);
    if (n) board::unavailableJson(d["unavailable"].to<JsonArray>());
  }
  d["net"] = net::activeName();     // (Ethernet) additive: "eth" | "wifi"
  d["backup"] = 1;                  // (1.3) PROTOCOL.md 17: /backup/*, format 1
  d["wifinets"] = true;             // (1.3) the config section "wifinets"
  d["recovery"] = true;             // (1.3) the config section "recovery"
  if (health::safeMode()) d["safe_mode"] = true;
  d["hostname"] = config::net().hostname;   // (PROTOCOL.md 15) additive: <hostname>.local, to find it again
  if (announce::enabled()) d["announce"] = true;   // (15) it tells ZIGMon when its address changes
  d["known_max"] = known::capacity();   // (PROTOCOL.md 11.11) POST /known: what ZIGMon already has, at most this many
  d["ota_gentle"] = true;               // (1.15.8) /firmware/begin {"gentle": true}: a gentle first start
  d["wifi_own"] = 1;                    // (PROTOCOL.md 18.5) POST /wifi-own: your network from ZIGMon (UniFi), format 1
  d["zigbee_names"] = 1;                // (PROTOCOL.md 21, 1.3.5) POST /zigbee-names: the house's Zigbee devices by IEEE
  d["sessions"] = https::sessions();   // (1.16.2) additive: ZIGMon keeps its connection longer at 5
  d["sso"] = 1;                         // (PROTOCOL.md 27, 1.15.5) POST /zigmon/v1/sso: a one-time sign-in to the web page
  d["module_calls"] = 1;                // (PROTOCOL.md 24, 1.12.0) /zigmon/v1/m/<module>/<call>: a module's own signed calls
#if GW_WITH_PSCREENS
  {   // (PROTOCOL.md 26.3) it draws ZIGMon's screens: the display's size, the module that takes them, touch
    JsonObject ps = d["pscreens"].to<JsonObject>();
    ps["w"] = GW_IS_LINUX ? 240 : 320;
    ps["h"] = 240;
    ps["module"] = GW_IS_LINUX ? "pirateaudio" : "screen";
    ps["touch"] = !GW_IS_LINUX;
  }
#endif
#if GW_WITH_SDCARD
  {   // (PROTOCOL.md 25.5) additive: the deck's layout / the screens shown came from the microSD card after the start
      // (their revisions): ZIGMon sends again only what is not the same
    uint32_t dr = deck::cardRev(), sr = screen::cardRev();
    if (dr || sr) {
      JsonObject c = d["cache"].to<JsonObject>();
      if (dr) c["deck"] = dr;
      if (sr) c["screens"] = sr;
    }
  }
#endif
  fallback::hello(d.as<JsonObject>());  // (PROTOCOL.md 20) POST /fallback-rules: format 1, the set's hash, what they did
  if (datafs::mounted()) {          // (1.3.0, PROTOCOL.md 5.2) store-and-forward: events waiting
    d["store_forward"] = true;
    d["stored"] = (uint32_t)datafs::queued();
  }
  serializeJson(d, r.body);
}

// (1.3.0, PROTOCOL.md 5.2) GET /zigmon/v1/stored?after=<rid>&max=<1-20>: the events kept while ZIGMon was
// away, oldest first; everything up to `after` is acknowledged (dropped) first. An answer with
// "more": false and no events means the queue is empty.
static bool queryU32(httpd_req_t* req, const char* key, uint32_t* out);

struct StoredCtx {
  JsonArray arr;
  uint32_t last;
};
static void storedOne(uint32_t rid, const char* json, void* ctx) {
  StoredCtx* c = (StoredCtx*)ctx;
  JsonDocument one(jsonAlloc());
  if (deserializeJson(one, json)) return;
  one["rid"] = rid;
  c->arr.add(one.as<JsonObjectConst>());
  c->last = rid;
}

static void stored(httpd_req_t* req, https::Response& r) {
  uint32_t after = 0, max = 20;
  queryU32(req, "after", &after);
  queryU32(req, "max", &max);
  if (max > 20) max = 20;
  events::touchPoll();              // ZIGMon is back: nothing more goes into the queue
  JsonDocument d(jsonAlloc());
  d["v"] = 1;
  JsonArray arr = d["events"].to<JsonArray>();
  saf::Queue* q = datafs::queue();
  if (!q) {
    d["enabled"] = false;
    d["more"] = false;
    d["count"] = 0;
    serializeJson(d, r.body);
    return;
  }
  datafs::lock();
  if (after) q->ack(after);
  StoredCtx c{arr, 0};
  bool more = false;
  if (max) q->read(after, max, storedOne, &c, &more);
  d["enabled"] = true;
  d["more"] = more;
  d["count"] = (uint32_t)q->count();
  d["last"] = q->lastRid();
  d["dropped"] = q->dropped();
  datafs::unlock();
  serializeJson(d, r.body);
}

// POST /zigmon/v1/identify {"seconds": 1-240} (default 10): blink the LED (PROTOCOL.md 9); (1.7.3) 0 stops it.
static void identify(JsonObjectConst body, https::Response& r) {
  uint32_t s = 10;
  JsonVariantConst v = body.isNull() ? JsonVariantConst() : body["seconds"];
  if (!v.isNull()) {
    if (!v.is<int>() || v.as<int>() < 0 || v.as<int>() > (int)signal::IDENTIFY_MAX_S) {
      https::error(r, 400, "seconds: 0 (stop) to 240");
      return;
    }
    s = (uint32_t)v.as<int>();
  }
  String err;
  if (!signal::identify(s, "ZIGMon", err)) {
    https::error(r, 409, err.c_str());
    return;
  }
  JsonDocument d(jsonAlloc());
  d["ok"] = true;
  d["seconds"] = s;
  serializeJson(d, r.body);
}

static void describe(https::Response& r) {
  JsonDocument d(jsonAlloc());
  registry::describe(d.to<JsonObject>());
  d["board"] = board::key();        // (Ethernet) additive
  serializeJson(d, r.body);
}

static void state(https::Response& r) {
  JsonDocument d(jsonAlloc());
  d["v"] = 1;
  d["seq"] = events::seq();
  registry::stateAll(d["entities"].to<JsonObject>());
  serializeJson(d, r.body);
}

static bool queryU32(httpd_req_t* req, const char* key, uint32_t* out) {
  char q[96], v[16];
  if (httpd_req_get_url_query_str(req, q, sizeof q) != ESP_OK) return false;
  if (httpd_query_key_value(q, key, v, sizeof v) != ESP_OK) return false;
  return parseU32(v, out);
}

// The routes this API knows (a known route with another method is 405, an unknown one 404).
static const struct {
  const char* path;
  bool post;
} kRoutes[] = {
    {"/zigmon/v1/hello", false},           {"/zigmon/v1/describe", false},       {"/zigmon/v1/state", false},
    {"/zigmon/v1/events", false},          {"/zigmon/v1/command", true},         {"/zigmon/v1/unpair", true},
    {"/zigmon/v1/identify", true},         {"/zigmon/v1/firmware", false},       {"/zigmon/v1/firmware/begin", true},
    {"/zigmon/v1/firmware/chunk", true},   {"/zigmon/v1/firmware/finish", true}, {"/zigmon/v1/firmware/abort", true},
    {"/zigmon/v1/firmware/rollback", true}, {"/zigmon/v1/firmware/offer", true}, {"/zigmon/v1/config", false},
    {"/zigmon/v1/config", true},           {"/zigmon/v1/system", true},          {"/zigmon/v1/password", true},
    {"/zigmon/v1/log", false},             {"/zigmon/v1/nettest", false},        {"/zigmon/v1/nettest", true},
    // (1.3) PROTOCOL.md 17
    {"/zigmon/v1/backup/info", false},     {"/zigmon/v1/backup/export", true},   {"/zigmon/v1/backup/chunk", true},
    {"/zigmon/v1/backup/preview", true},   {"/zigmon/v1/backup/apply", true},    {"/zigmon/v1/backup/clear", true},
    {"/zigmon/v1/stored", false},
    {"/zigmon/v1/known", false},           {"/zigmon/v1/known", true},   // PROTOCOL.md 11.11
    {"/zigmon/v1/wifi-own", false},        {"/zigmon/v1/wifi-own", true},   // PROTOCOL.md 18.5
    {"/zigmon/v1/zigbee-names", true},     // PROTOCOL.md 21
    {"/zigmon/v1/fallback-rules", false},  {"/zigmon/v1/fallback-rules", true},   // PROTOCOL.md 20
    // (1.3.0) the second radio's firmware (PROTOCOL.md 14.7)
    {"/zigmon/v1/radio-firmware", false},  {"/zigmon/v1/radio-firmware/begin", true},
    {"/zigmon/v1/radio-firmware/chunk", true}, {"/zigmon/v1/radio-firmware/finish", true},
    {"/zigmon/v1/radio-firmware/abort", true}, {"/zigmon/v1/radio-firmware/offer", true},
    // (radio modes) the EFR32's radio mode and its TCP bridge (PROTOCOL.md 14.8)
    {"/zigmon/v1/radio-mode", false},      {"/zigmon/v1/radio-mode", true},
    {"/zigmon/v1/radio-mode/reset", true}, {"/zigmon/v1/radio-mode/check", true},
    {"/zigmon/v1/ti-radio", false},        {"/zigmon/v1/ti-radio", true},       // (1.8.0)
    {"/zigmon/v1/ti-radio/reset", true},   {"/zigmon/v1/ti-radio/check", true},
    // (1.3.8) the Zigbee router image's network, as its page reads it (PROTOCOL.md 14.9)
    {"/zigmon/v1/radio-router", false},
    {"/zigmon/v1/sso", true},              // (1.15.5) PROTOCOL.md 27
};

// (1.3.8, PROTOCOL.md 14.9) GET /zigmon/v1/radio-router: what the router image's console said at its last refresh -
// its EUI64, network, parent, children, neighbours and counters (the page's GET router) - and a refresh asked for, so the
// next read is fresh (at most every 15 s: more often is a no-op). Read only: nothing is sent to the radio but the reads.
void radioRouter(https::Response& r) {
#if GW_WITH_GECKO || GW_RADIO_TI
  if (GW_RADIO_TI || efr32::available()) {   // (1.10.0) the CC2652P's router answers through the same client
    String err;
    efr32::routerRequest(efr32::RT_REFRESH, "", err);   // refused while it is busy or not a router: the last read stands
    JsonDocument d(jsonAlloc());
    efr32::routerJson(d.to<JsonObject>());
    d["ok"] = true;
    r.status = 200;
    serializeJson(d, r.body);
    return;
  }
#endif
  https::error(r, 404, "this board has no second radio");
}

// (1.8.0) GET/POST /zigmon/v1/ti-radio, POST .../reset, POST .../check: the SLZB-06U's CC2652P. With the lock held.
void tiRadio(const char* sub, bool post, JsonObjectConst in, https::Response& r) {
#if GW_WITH_TI
  JsonDocument d(jsonAlloc());
  String err;
  int st = 0;
  if (!*sub && !post) {
    tiradioModeJson(d.to<JsonObject>());
    st = 200;
  } else if (!*sub && post) {
    st = tiradioModeSet(in, d.to<JsonObject>(), err, "ZIGMon");
  } else if (!strcmp(sub, "/reset") && post) {
    st = tiradioReset(err);
  } else if (!strcmp(sub, "/check") && post) {
    st = ghupdate::startRadioTi(-1, "", "ZIGMon", err);
    if (!st) st = 202;
  } else {
    https::error(r, 404, "not found");
    return;
  }
  if (st >= 300) {
    https::error(r, st, err.c_str());
    return;
  }
  if (d.isNull() || !d.size()) tiradioModeJson(d.to<JsonObject>());
  d["ok"] = true;
  r.status = st;
  serializeJson(d, r.body);
#else
  (void)sub; (void)post; (void)in;
  https::error(r, 404, "this board has no TI radio");
#endif
}

// (radio modes, PROTOCOL.md 14.8) GET/POST /zigmon/v1/radio-mode, POST .../reset, POST .../check. With the lock held.
void radioMode(const char* sub, bool post, JsonObjectConst in, https::Response& r) {
#if GW_RADIO_TI
  {   // (1.10.0) the SLZB-06U's CC2652P in the EFR32's shape (its ids zigbee_ncp, zigbee_router, ...): the tiradio part's
    JsonDocument d(jsonAlloc());
    String err;
    const char* nm = !*sub ? (post ? "mode_set" : "mode") : !strcmp(sub, "/reset") ? "reset" : !strcmp(sub, "/check") ? "mode_check" : nullptr;
    if (!nm || (*sub && !post)) { https::error(r, 404, "not found"); return; }
    int st = tiradioEfrCall(nm, post, in, d.to<JsonObject>(), err);
    if (st >= 300 || st < 0) { https::error(r, st < 0 ? 404 : st, err.c_str()); return; }
    if (d.isNull() || !d.size()) tiradioEfrCall("mode", false, in, d.to<JsonObject>(), err);
    d["ok"] = true;
    r.status = st;
    serializeJson(d, r.body);
    return;
  }
#endif
#if GW_WITH_GECKO
  if (efr32::available()) {
    JsonDocument d(jsonAlloc());
    String err;
    int st = 0;
    if (!*sub && !post) {
      efr32radioModeJson(d.to<JsonObject>());
      st = 200;
    } else if (!*sub && post) {
      st = efr32radioModeSet(in, d.to<JsonObject>(), err, "ZIGMon");
    } else if (!strcmp(sub, "/reset") && post) {
      st = efr32radioReset(err);
    } else if (!strcmp(sub, "/check") && post) {
      st = ghupdate::startRadioMode(-1, "", "ZIGMon", err);
      if (!st) st = 202;
    } else {
      https::error(r, 404, "not found");
      return;
    }
    if (st >= 300) {
      if (d["warning"].is<const char*>()) {   // the typed confirm: the warning goes with the refusal
        JsonDocument e(jsonAlloc());
        e["error"] = err.c_str();
        e["warning"] = d["warning"];
        r.status = st;
        serializeJson(e, r.body);
        return;
      }
      https::error(r, st, err.c_str());
      return;
    }
    if (d.isNull() || !d.size()) efr32radioModeJson(d.to<JsonObject>());
    d["ok"] = true;
    r.status = st;
    serializeJson(d, r.body);
    return;
  }
#endif
  (void)sub;
  (void)post;
  (void)in;
  https::error(r, 404, "this board has no second radio");
}

// Frees the raw body of a firmware chunk on every return path.
struct RawBody {
  uint8_t* p = nullptr;
  size_t n = 0;
  ~RawBody() { bigFree(p); }
};

esp_err_t zigmon(httpd_req_t* req) {
  https::Response r;
  r.cacheControl = "no-store";
  char route[64];
  routeOf(req->uri, route, sizeof route);
  const bool post = req->method == HTTP_POST;
  const char* method = post ? "POST" : "GET";

  const bool isPair = strcmp(route, "/zigmon/v1/pair") == 0;
  char ts[16], nonce[40], sig[72];
  bool hTs = https::header(req, "X-Zigmon-Ts", ts, sizeof ts);
  bool hNonce = https::header(req, "X-Zigmon-Nonce", nonce, sizeof nonce);
  bool hSig = https::header(req, "X-Zigmon-Sig", sig, sizeof sig);
  // PROTOCOL.md 8.3: every answer we can sign is signed (4xx too) - whenever a device key
  // exists and the request brought a well-formed nonce. /pair is never signed (8.2).
  if (!isPair && hNonce && isHex(nonce, 32)) {
    Guard g;
    if (config::paired()) {
      r.sign = true;
      copyStr(r.nonce, sizeof r.nonce, nonce);
    }
  }

  // (1.0.3) A firmware chunk is raw bytes, up to 16 KB, signed like any body (its SHA-256 is
  // over exactly these bytes); an offer may be 16 KB of JSON. Every other body: 8 KB.
  const bool isBackupChunk = post && strcmp(route, "/zigmon/v1/backup/chunk") == 0;   // (1.3) a backup's bytes
  const bool isRadioChunk = post && strcmp(route, "/zigmon/v1/radio-firmware/chunk") == 0;   // (1.3.0)
  const bool isFwChunk = (post && strcmp(route, "/zigmon/v1/firmware/chunk") == 0) || isBackupChunk || isRadioChunk;
  // (11.11) what ZIGMon already has: up to 64 KB of JSON, read raw (PSRAM) and parsed outside the lock
  const bool isKnown = post && strcmp(route, "/zigmon/v1/known") == 0;
  // (18.5) your network from ZIGMon: up to 16 KB of JSON, read raw (PSRAM) and parsed outside the lock
  const bool isWifiOwn = post && strcmp(route, "/zigmon/v1/wifi-own") == 0;
  // (21) the house's Zigbee names: up to GW_KNOWN_BODY of JSON, read raw (PSRAM) and parsed outside the lock
  const bool isZbNames = post && strcmp(route, "/zigmon/v1/zigbee-names") == 0;
  // (20) the fallback rules from ZIGMon: up to 16 KB of JSON, read raw (PSRAM), parsed and stored outside the lock
  const bool isFallback = post && strcmp(route, "/zigmon/v1/fallback-rules") == 0;
  // (26) ZIGMon's screens for the Core2's display and their values: up to 64 KB of JSON, read raw (PSRAM) and parsed
  // outside the lock (the 8 KB body and nesting of the other calls do not hold a screen's widgets and their items)
#if GW_WITH_SCREEN && GW_WITH_PSCREENS
  const bool isPscr = post && (strcmp(route, "/zigmon/v1/m/screen/screens") == 0 || strcmp(route, "/zigmon/v1/m/screen/values") == 0);
#else
  const bool isPscr = false;
#endif
  // (sdcard 1.1.0, PROTOCOL.md 29) a piece of a file for the microSD card: raw bytes, up to 16 KB, signed as any body
  const bool isSdChunk = post && strcmp(route, "/zigmon/v1/sdcard/upload") == 0;
  const bool isChunk = isFwChunk || isKnown || isWifiOwn || isFallback || isZbNames || isPscr || isSdChunk;
  const size_t cap = (isKnown || isZbNames || isPscr) ? GW_KNOWN_BODY : (isFwChunk || isSdChunk) ? GW_OTA_CHUNK
                     : (isWifiOwn || isFallback || (post && (strcmp(route, "/zigmon/v1/firmware/offer") == 0 || strcmp(route, "/zigmon/v1/radio-firmware/offer") == 0)))
                         ? GW_MAX_BODY_BIG
                         : GW_MAX_BODY;
  String body;
  RawBody raw;
  int st = isChunk ? https::readBodyRaw(req, cap, &raw.p, &raw.n) : https::readBody(req, body, cap);
  if (st) {
    String m = String("body too large (max ") + (unsigned)(cap / 1024) + " KB)";
    https::error(r, st, st == 413 ? m.c_str() : st == 503 ? "no memory for the body" : "could not read the body");
    return https::send(req, r);
  }
  const void* bodyPtr = isChunk ? (const void*)raw.p : (const void*)body.c_str();
  const size_t bodyLen = isChunk ? raw.n : body.length();

  // ---- pairing: the only unsigned endpoint -------------------------------------------------
  if (isPair) {
    if (!post) {
      https::error(r, 405, "POST expected");
    } else {
      Guard g;
      pairing::handlePair(body, r);
    }
    return https::send(req, r);
  }

  bool waitForEvents = false;
  bool firmware = false;    // (1.0.3) answered below, outside the lock
  bool backupLater = false;  // (1.3) likewise
  bool radioFw = false;     // (1.3.0) the same for the second radio's firmware
  bool knownPush = false;   // (11.11) parsed below, outside the lock
  bool ownPush = false;     // (18.5) likewise
  bool zbPush = false;      // (21) likewise
  bool fbPush = false;      // (20) likewise
  bool pscrPush = false;    // (26) likewise
  bool sdLater = false;     // (29) the microSD card's file manager, outside the lock
  JsonDocument in(jsonAlloc());
  uint32_t after = 0, wait = 0;
  {
    Guard g;
    if (!config::paired()) {
      https::error(r, 401, "not paired");
      return https::send(req, r);
    }
    uint32_t reqTs = 0;
    proto::Verdict v = proto::verifyRequest(
        config::deviceKey(), replayRing(), nowUnix(), method, req->uri, hTs ? ts : nullptr,
        hNonce ? nonce : nullptr, hSig ? sig : nullptr, bodyPtr, bodyLen, &reqTs);
    if (v != proto::Verdict::Ok) {
      LOGW("api", "%s %s refused: %s", method, route, proto::verdictText(v));
      https::error(r, 401, proto::verdictText(v));
      return https::send(req, r);
    }
    if (!clockSet()) setClock(reqTs, "ZIGMon");  // no NTP in this home: trust the signed ts
    signal::zigmonContact();                     // the status LED: ZIGMon talks to us
    ota::zigmonContact();                        // (1.0.3) confirms a firmware on trial
    announce::noteZigmon(req);                   // (PROTOCOL.md 15) where ZIGMon is: suggested for its address

    // A JSON body for the POSTs that take one (an empty body is {}).
    String perr;
    bool jsonOk = true;
    if (post && !isChunk && body.length()) jsonOk = parseJsonObject(in, body.c_str(), body.length(), perr);

    if (strncmp(route, "/zigmon/v1/backup/", 18) == 0) {
      bool known = false;
      for (const auto& k : kRoutes) known = known || (strcmp(route, k.path) == 0 && k.post == post);
      if (!known) https::error(r, 404, "not found");
      else if (!jsonOk) https::error(r, 400, perr.c_str());
      else backupLater = true;
    } else if (strncmp(route, "/zigmon/v1/firmware", 19) == 0 && (route[19] == 0 || route[19] == '/')) {
      if (!jsonOk) https::error(r, 400, perr.c_str());
      else firmware = true;
    } else if (strncmp(route, "/zigmon/v1/radio-firmware", 25) == 0 && (route[25] == 0 || route[25] == '/')) {
      if (!jsonOk) https::error(r, 400, perr.c_str());
      else radioFw = true;
    } else if (strncmp(route, "/zigmon/v1/radio-mode", 21) == 0 && (route[21] == 0 || route[21] == '/')) {
      if (post && !jsonOk) https::error(r, 400, perr.c_str());
      else radioMode(route + 21, post, in.as<JsonObjectConst>(), r);   // (radio modes)
    } else if (strncmp(route, "/zigmon/v1/ti-radio", 19) == 0 && (route[19] == 0 || route[19] == '/')) {   // (1.8.0)
      if (post && !jsonOk) https::error(r, 400, perr.c_str());
      else tiRadio(route + 19, post, in.as<JsonObjectConst>(), r);
    } else if (strcmp(route, "/zigmon/v1/radio-router") == 0 && !post) {   // (1.3.8)
      radioRouter(r);
    } else if (strcmp(route, "/zigmon/v1/hello") == 0 && !post) {
      hello(r);
    } else if (strcmp(route, "/zigmon/v1/stored") == 0 && !post) {   // (1.3.0)
      stored(req, r);
    } else if (strcmp(route, "/zigmon/v1/known") == 0) {            // (11.11)
      if (post) knownPush = true;
      else known::seenGet(r);
    } else if (strcmp(route, "/zigmon/v1/wifi-own") == 0) {         // (18.5)
      if (post) ownPush = true;
      else wifisniffOwnGet(r);
    } else if (strcmp(route, "/zigmon/v1/zigbee-names") == 0 && post) {   // (21)
      zbPush = true;
    } else if (strcmp(route, "/zigmon/v1/fallback-rules") == 0) {   // (20)
      if (post) {
        fbPush = true;
      } else {
        uint32_t fbAfter = 0;
        queryU32(req, "after", &fbAfter);
        fallback::get(fbAfter, r);
      }
    } else if (strcmp(route, "/zigmon/v1/describe") == 0 && !post) {
      describe(r);
    } else if (strcmp(route, "/zigmon/v1/state") == 0 && !post) {
      state(r);
    } else if (strcmp(route, "/zigmon/v1/events") == 0 && !post) {
      queryU32(req, "after", &after);
      queryU32(req, "wait", &wait);
      if (wait > GW_LONGPOLL_MAX_WAIT_S) wait = GW_LONGPOLL_MAX_WAIT_S;
      // Answer now if there is something, or `after` is not ours (another boot).
      if (wait == 0 || events::hasAfter(after) || after > events::seq()) {
        JsonDocument d(jsonAlloc());
        events::fill(after, d.to<JsonObject>());
        serializeJson(d, r.body);
      } else {
        waitForEvents = true;
      }
    } else if (isPscr) {                                            // (26) the Core2's screens
      pscrPush = true;
    } else if (strncmp(route, "/zigmon/v1/sdcard", 17) == 0 && (route[17] == 0 || route[17] == '/')) {   // (29)
      if (post && !jsonOk) https::error(r, 400, perr.c_str());
      else sdLater = true;
    } else if (post && !jsonOk) {
      https::error(r, 400, perr.c_str());
    } else if (strncmp(route, "/zigmon/v1/m/", 13) == 0) {          // (1.12.0) PROTOCOL.md 24
      moduleCall(route + 13, post, post && body.length() ? in.as<JsonObjectConst>() : JsonObjectConst(), r);
    } else if (strcmp(route, "/zigmon/v1/command") == 0 && post) {
      if (!body.length()) https::error(r, 400, "empty body");
      else command(in.as<JsonObjectConst>(), r);
    } else if (strcmp(route, "/zigmon/v1/sso") == 0 && post) {      // (1.15.5) PROTOCOL.md 27
      char tok[44];
      if (!auth::ssoIssue(tok)) {
        https::error(r, 409, "no admin password is set on the gateway");
      } else {
        JsonDocument d(jsonAlloc());
        d["ok"] = true;
        d["token"] = (const char*)tok;
        d["ttl"] = GW_SSO_TTL_S;
        serializeJson(d, r.body);
        secureZero(tok, sizeof tok);
      }
    } else if (strcmp(route, "/zigmon/v1/identify") == 0 && post) {
      identify(body.length() ? in.as<JsonObjectConst>() : JsonObjectConst(), r);
    } else if (strcmp(route, "/zigmon/v1/unpair") == 0 && post) {
      memcpy(r.key, config::deviceKey(), 32);  // sign the answer with the key being dropped
      r.keySet = true;
      pairing::unpair("ZIGMon asked");
      r.body = "{\"ok\":true}";
    } else if (strcmp(route, "/zigmon/v1/config") == 0) {           // (1.0.3) PROTOCOL.md 10.3
      if (post) configSet(in.as<JsonObjectConst>(), r);
      else configGet(r);
    } else if (strcmp(route, "/zigmon/v1/system") == 0 && post) {
      systemAction(in.as<JsonObjectConst>(), r);
    } else if (strcmp(route, "/zigmon/v1/password") == 0 && post) {
      passwordSet(in.as<JsonObjectConst>(), r);
      // the body held a password: wipe it
      for (unsigned i = 0; i < body.length(); i++) body.setCharAt(i, 0);
    } else if (strcmp(route, "/zigmon/v1/log") == 0 && !post) {
      logGet(req, r);
    } else if (strcmp(route, "/zigmon/v1/nettest") == 0) {          // (1.0.3) PROTOCOL.md 10.4.17
      nettestRun(post, in.as<JsonObjectConst>(), r);
    } else if (strcmp(route, "/zigmon/v1/console") == 0) {          // (PROTOCOL.md 11.12) the web UI's admin only
      https::error(r, 403, "the console is the web UI's (its admin): not over ZIGMon's API");
    } else {
      bool known = false;
      for (const auto& k : kRoutes) known = known || strcmp(route, k.path) == 0;
      https::error(r, known ? 405 : 404, known ? "method not allowed" : "not found");
    }
  }

  if (backupLater) {
    // (1.3) Outside the lock: the KDF and the NVS work take a while.
    if (isBackupChunk) backupChunk(req, raw.p, raw.n, r);
    else backupRoute(route + 17, post, in.as<JsonObjectConst>(), "ZIGMon", r);
    if (raw.p) secureZero(raw.p, raw.n);
    for (unsigned i = 0; i < body.length(); i++) body.setCharAt(i, 0);   // a key, maybe
  }
  if (radioFw) {
    bool done = false;
#if GW_RADIO_FW
    if (isRadioChunk) {
      uint32_t off = 0;
      if (!queryU32(req, "offset", &off)) https::error(r, 400, "offset: the chunk's byte offset (?offset=N)");
      else radiofw::zigmonChunk(off, raw.p, raw.n, r);
      done = true;
    } else {
      done = radiofw::zigmonRoute(route + 25, post, in.as<JsonObjectConst>(), r);
    }
#endif
    if (!done) {
      bool known = false;
      for (const auto& k : kRoutes) known = known || strcmp(route, k.path) == 0;
#if GW_RADIO_FW
      https::error(r, known ? 405 : 404, known ? "method not allowed" : "not found");
#else
      https::error(r, 404, "this board has no second radio");
#endif
    }
  }
  if (sdLater) {   // (29) the microSD card: slow, outside the lock
    if (isSdChunk) sdfm::upload(req, raw.p, raw.n, "ZIGMon", r);
    else if (!sdfm::route(route + 17, post, in.as<JsonObjectConst>(), "ZIGMon", r)) https::error(r, 404, "not found");
  }
  if (knownPush) known::push(raw.p, raw.n, r);
  if (ownPush) wifisniffOwnPush(raw.p, raw.n, r);
  if (zbPush) zbnames::push(raw.p, raw.n, r);
  if (fbPush) fallback::push(raw.p, raw.n, r);
#if GW_WITH_SCREEN && GW_WITH_PSCREENS
  if (pscrPush) screen::zigmonBig(route + 20, raw.p, raw.n, r);   // "screens" | "values"
#else
  (void)pscrPush;
#endif
  if (firmware) {
    // Outside the lock: writing and verifying the flash takes a while.
    if (isFwChunk) fwChunk(req, ota::By::Zigmon, raw.p, raw.n, r);
    else if (!fwRoute(route + 19, post, in.as<JsonObjectConst>(), ota::By::Zigmon, "ZIGMon", r)) {
      bool known = false;
      for (const auto& k : kRoutes) known = known || strcmp(route, k.path) == 0;
      https::error(r, known ? 405 : 404, known ? "method not allowed" : "not found");
    }
  }

  if (waitForEvents) {
    // Parked outside the lock; the waiter task answers (signed) when an event comes.
    if (events::park(req, after, wait, r.nonce)) return ESP_OK;
    JsonDocument d(jsonAlloc());
    {
      Guard g;
      events::fill(after, d.to<JsonObject>());
    }
    serializeJson(d, r.body);
  }
  esp_err_t e = https::send(req, r);
  secureZero(r.key, sizeof r.key);
  return e;
}

}  // namespace api
}  // namespace gw
