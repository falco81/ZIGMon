// ZIGMon Gateway updater (firmware 1.12.0, PROTOCOL.md 24.7) - the small app in the "updater" (factory) partition of a
// board with ONE app slot: the ESP32-WROOM-32 (4 MB flash, esp32/ZigmonGateway/partitions_esp32-wroom32.csv).
//
// The gateway's app cannot overwrite the slot it runs from. Asked to update, it checks the request, leaves a ticket in
// NVS (updater_ticket.h) and restarts into this updater, which:
//   - joins the Wi-Fi the gateway uses (its NVS: the same network, address and certificate - ZIGMon's pin still holds);
//   - takes the image: ZIGMon's signed chunks (the same /zigmon/v1/firmware API as the app, with the device key), the
//     browser's (/upd/chunk with the ticket's token), or the GitHub download the ticket names (its SHA-256 and size
//     from the release-signed firmware.json the app checked);
//   - checks it as the app's OTA does: the SHA-256 of the whole image, the ZGWFW1 marker (chip esp32, board
//     esp32-wroom32, the version announced, the downgrade rule), and ESP-IDF's own image check;
//   - writes the app slot, makes it the boot partition (on trial: the app returns here unless it is confirmed) and
//     restarts into it.
// It never erases itself: whatever fails, it stays running - a status page at https://<gateway>/, ZIGMon's API, a retry.
// With nothing to do (no ticket, or one that never brought data within 10 minutes) and an intact app, it boots the app.
//
// Arduino IDE: board "ESP32 Dev Module", Flash Size 4MB, Partition Scheme "Custom" - this folder's partitions.csv is the
// WROOM-32's table (the updater at 0x10000, where "Upload" writes it). tools/build-firmware.sh copies the shared files
// (core_proto, core_crypto, core_util, core_otalogic, gw_config.h, updater_ticket.h) from ../ZigmonGateway before it
// builds; the source package has them in this folder already.
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <sys/time.h>

#include "esp_https_server.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define GW_BOARD GW_BOARD_WROOM32
#include "core_crypto.h"
#include "core_otalogic.h"
#include "core_proto.h"
#include "core_util.h"
#include "gw_config.h"
#include "updater_ticket.h"

using namespace gw;

static const char* const BOARD_KEY = "esp32-wroom32";
static const char* const CHIP = "esp32";
static const uint32_t CHUNK = GW_OTA_CHUNK;

enum St : uint8_t { ST_WAITING = 0, ST_RECEIVING, ST_DOWNLOADING, ST_VERIFYING, ST_DONE, ST_FAILED };
static const char* const kSt[] = {"waiting", "receiving", "downloading", "verifying", "rebooting", "failed"};

struct Upd {
  St st = ST_WAITING;
  char err[128] = "";
  upd::Ticket t;
  bool ticket = false;
  bool paired = false;
  uint8_t key[32];
  const esp_partition_t* app = nullptr;
  bool appValid = false;      // an app image ESP-IDF verifies (and the write has not started)
  char appVersion[33] = "";
  esp_ota_handle_t h = 0;
  bool open = false;
  uint32_t received = 0;
  crypto::Sha256 sha;
  ota::MarkerScanner scan;
  uint32_t lastData = 0;      // millis of the last byte, or of the ticket's start
  uint32_t bootAt = 0;        // millis: restart then (0: no)
  uint8_t tries = 0;          // GitHub downloads tried
  bool pwSet = false;         // an admin password exists (then a manual upload needs a ticket's token)
  proto::ReplayRing ring;
} U;
SemaphoreHandle_t g_mx;
struct Lk {
  Lk() { xSemaphoreTake(g_mx, portMAX_DELAY); }
  ~Lk() { xSemaphoreGive(g_mx); }
};
httpd_handle_t g_srv = nullptr;
String g_cert, g_tlsKey;
char g_name[41] = "";

// ---- the app slot -----------------------------------------------------------------------------------------------
static void checkApp() {
  U.app = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
  U.appValid = false;
  U.appVersion[0] = 0;
  if (!U.app) return;
  esp_app_desc_t d;
  if (esp_ota_get_partition_description(U.app, &d) == ESP_OK) {
    copyStr(U.appVersion, sizeof U.appVersion, d.version);
    esp_ota_img_states_t s;
    // an image that was rolled back (invalid, aborted) is not booted again by itself
    U.appValid = !(esp_ota_get_state_partition(U.app, &s) == ESP_OK && (s == ESP_OTA_IMG_INVALID || s == ESP_OTA_IMG_ABORTED));
  }
}

static void fail(const char* why) {   // with the lock
  if (U.open) {
    esp_ota_abort(U.h);
    U.open = false;
  }
  U.st = ST_FAILED;
  copyStr(U.err, sizeof U.err, why);
  Serial.printf("[updater] failed: %s\n", why);
}

// A new image begins (the ticket says what it must be). With the lock.
static int beginWrite(char* why, size_t cap) {
  if (!U.app) { snprintf(why, cap, "no app slot (app0) in this partition table"); return 409; }
  if (U.open) { esp_ota_abort(U.h); U.open = false; }
  esp_err_t e = esp_ota_begin(U.app, OTA_WITH_SEQUENTIAL_WRITES, &U.h);
  if (e != ESP_OK) { snprintf(why, cap, "could not start writing: %s", esp_err_to_name(e)); return 500; }
  U.open = true;
  U.appValid = false;   // from now on the slot is being rewritten
  U.received = 0;
  U.sha.begin();
  U.scan.reset();
  U.lastData = millis();
  U.err[0] = 0;
  U.st = U.t.by == upd::BY_GITHUB ? ST_DOWNLOADING : ST_RECEIVING;
  return 0;
}

// The image's next bytes. 0, or the HTTP status with why (409: *expect set). With the lock.
static int writeChunk(uint32_t off, const uint8_t* p, size_t n, char* why, size_t cap, uint32_t* expect) {
  *expect = UINT32_MAX;
  if (!U.ticket) { snprintf(why, cap, "no update in progress: begin first"); return 409; }
  if (!U.open) {
    if (off != 0) { *expect = 0; snprintf(why, cap, "the image starts at offset 0"); return 409; }
    int st = beginWrite(why, cap);
    if (st) return st;
  }
  if (off != U.received) { *expect = U.received; snprintf(why, cap, "expected offset %lu", (unsigned long)U.received); return 409; }
  if (U.received + n > U.t.size) { snprintf(why, cap, "more than the %lu bytes announced", (unsigned long)U.t.size); return 400; }
  if (U.received == 0 && n >= ota::APP_DESC_AT + 16) {
    const char* p1 = ota::imageProblem(p, n, CHIP);
    if (p1) { snprintf(why, cap, "%s", p1); fail(why); return 400; }
  }
  esp_err_t e = esp_ota_write(U.h, p, n);
  if (e != ESP_OK) { snprintf(why, cap, "could not write: %s", esp_err_to_name(e)); fail(why); return 500; }
  U.sha.update(p, n);
  U.scan.feed(p, n);
  U.received += (uint32_t)n;
  U.lastData = millis();
  return 0;
}

// The NVS records the app reads at its first start (core_ota.cpp): on trial, from the updater.
static void markTrial(const ota::Marker& m) {
  Preferences p;
  if (!p.begin("zgw_ota", false)) return;
  p.putString("try", U.app->label);
  p.putString("prev", "updater");
  p.putUChar("boots", 0);
  char key[16], rec[64];
  snprintf(key, sizeof key, "i_%.13s", U.app->label);
  snprintf(rec, sizeof rec, "%s|%lu|%s|1", m.version, (unsigned long)m.build, m.chip);
  p.putString(key, rec);
  p.putBool("l_ok", true);
  char msg[96];
  snprintf(msg, sizeof msg, "firmware %s installed by the updater: restarting into it (on trial)", m.version);
  p.putString("l_msg", msg);
  p.putUInt("l_at", (uint32_t)time(nullptr) > 1700000000UL ? (uint32_t)time(nullptr) : 0);
  p.end();
}

// All of it is here: the checks, the slot, the boot partition. 0 or the status with why. With the lock.
static int finishWrite(char* why, size_t cap) {
  if (!U.open) { snprintf(why, cap, "no image is being written"); return 409; }
  if (U.received != U.t.size) {
    snprintf(why, cap, "incomplete: %lu of %lu bytes", (unsigned long)U.received, (unsigned long)U.t.size);
    return 400;
  }
  uint8_t got[32], want[32];
  U.sha.finish(got);
  fromHex(U.t.sha256, 64, want, 32);
  const ota::Marker& m = U.scan.marker();
  if (!ctEqual(got, want, 32)) snprintf(why, cap, "the SHA-256 of the image does not match the one announced");
  else if (!U.scan.found()) snprintf(why, cap, "not a ZIGMon Gateway firmware (no ZGWFW1 marker)");
  else if (strcmp(m.chip, CHIP) != 0) snprintf(why, cap, "the image is for %s, this gateway is %s", m.chip, CHIP);
  else if (strcmp(m.board, BOARD_KEY) != 0) snprintf(why, cap, "the image is for the board %s, this is %s", m.board[0] ? m.board : "generic", BOARD_KEY);
  else if (strcmp(m.version, U.t.version) != 0) snprintf(why, cap, "the image is version %s, not %s as announced", m.version, U.t.version);
  else if (U.t.from[0] && ota::isDowngrade(m.version, U.t.from) && !U.t.downgrade)
    snprintf(why, cap, "%s is older than %s: a downgrade must be asked for", m.version, U.t.from);
  else why[0] = 0;
  if (why[0]) { fail(why); return 400; }
  U.st = ST_VERIFYING;
  U.open = false;
  esp_err_t e = esp_ota_end(U.h);   // ESP-IDF's own check of the image
  if (e == ESP_OK) e = esp_ota_set_boot_partition(U.app);
  if (e != ESP_OK) {
    snprintf(why, cap, "%s", e == ESP_ERR_OTA_VALIDATE_FAILED ? "the image does not verify (damaged, or not an app for this chip)" : esp_err_to_name(e));
    U.st = ST_FAILED;
    copyStr(U.err, sizeof U.err, why);
    return 400;
  }
  markTrial(m);
  Preferences p;
  if (p.begin(upd::NS, false)) { p.remove(upd::KEY); p.end(); }
  U.ticket = false;
  U.st = ST_DONE;
  U.bootAt = millis() + 1200;
  Serial.printf("[updater] %s written and checked: restarting into it\n", m.version);
  return 0;
}

// Boots the app again without an update (nothing was written, or the user asked and it is intact).
static bool bootApp(const char* why) {
  checkApp();
  if (!U.appValid || U.open) return false;
  if (esp_ota_set_boot_partition(U.app) != ESP_OK) return false;
  Preferences p;
  if (p.begin(upd::NS, false)) { p.remove(upd::KEY); p.end(); }
  U.ticket = false;
  U.st = ST_DONE;
  U.bootAt = millis() + 800;
  Serial.printf("[updater] back to the app (%s): %s\n", U.appVersion, why);
  return true;
}

// ---- GitHub: the download the ticket names ------------------------------------------------------------------------
// Plain HTTP/1.0 over TLS without a CA check: the image's SHA-256 (and size) come from the release-signed firmware.json
// the app checked, so a changed byte is refused at the end. Redirects followed (3 at most).
static void downloadTask(void*) {
  char url[sizeof U.t.url];
  uint32_t size;
  {
    Lk l;
    copyStr(url, sizeof url, U.t.url);
    size = U.t.size;
    U.tries++;
    char why[96];
    if (beginWrite(why, sizeof why)) { fail(why); vTaskDelete(nullptr); return; }
  }
  char why[128] = "";
  bool ok = false;
  static uint8_t buf[4096];
  for (int hop = 0; hop < 4 && !ok && !why[0]; hop++) {
    bool tls = !strncmp(url, "https://", 8);
    const char* h = url + (tls ? 8 : 7);
    const char* slash = strchr(h, '/');
    char host[96];
    size_t hl = slash ? (size_t)(slash - h) : strlen(h);
    if (hl >= sizeof host) { snprintf(why, sizeof why, "the image's host name is too long"); break; }
    memcpy(host, h, hl);
    host[hl] = 0;
    uint16_t port = tls ? 443 : 80;
    char* colon = strchr(host, ':');
    if (colon) { *colon = 0; port = (uint16_t)atoi(colon + 1); }
    WiFiClientSecure sc;
    WiFiClient pc;
    WiFiClient* c = &pc;
    if (tls) { sc.setInsecure(); sc.setHandshakeTimeout(15); c = &sc; }
    if (!c->connect(host, port, 10000)) { snprintf(why, sizeof why, "could not connect to %s", host); break; }
    c->printf("GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ZIGMon-Updater/" GW_FW_VERSION "\r\nConnection: close\r\n\r\n",
              slash ? slash : "/", host);
    // the head
    String head;
    uint32_t t0 = millis();
    while (millis() - t0 < 15000) {
      if (c->available()) {
        char ch = (char)c->read();
        head += ch;
        if (head.endsWith("\r\n\r\n") || head.length() > 4096) break;
      } else if (!c->connected()) {
        break;
      } else {
        delay(5);
      }
    }
    int st = head.length() > 12 ? head.substring(9, 12).toInt() : 0;
    if (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) {
      String lower = head;
      lower.toLowerCase();
      int at = lower.indexOf("\r\nlocation:");
      if (at < 0) { snprintf(why, sizeof why, "a redirect without a Location"); break; }
      int end = head.indexOf("\r\n", at + 2);
      String loc = head.substring(at + 11, end);
      loc.trim();
      if (!loc.startsWith("http") || loc.length() >= sizeof url) { snprintf(why, sizeof why, "a redirect to an unusable address"); break; }
      copyStr(url, sizeof url, loc.c_str());
      c->stop();
      continue;
    }
    if (st != 200) { snprintf(why, sizeof why, "the download answered HTTP %d", st); break; }
    uint32_t off = 0;
    t0 = millis();
    while (off < size && millis() - t0 < 30000) {
      int a = c->available();
      if (a <= 0) {
        if (!c->connected()) break;
        delay(5);
        continue;
      }
      int r = c->read(buf, sizeof buf < (size_t)(size - off) ? sizeof buf : (size_t)(size - off));
      if (r <= 0) continue;
      uint32_t expect;
      Lk l;
      if (U.st != ST_DOWNLOADING) { snprintf(why, sizeof why, "stopped"); break; }
      if (writeChunk(off, buf, (size_t)r, why, sizeof why, &expect)) break;
      off += (uint32_t)r;
      t0 = millis();
    }
    c->stop();
    if (!why[0] && off != size) snprintf(why, sizeof why, "the download stopped at %lu of %lu bytes", (unsigned long)off, (unsigned long)size);
    if (!why[0]) ok = true;
  }
  {
    Lk l;
    if (ok) {
      char w2[128];
      if (finishWrite(w2, sizeof w2)) Serial.printf("[updater] %s\n", w2);
    } else if (U.st == ST_DOWNLOADING) {
      fail(why[0] ? why : "the download failed");
    }
  }
  vTaskDelete(nullptr);
}

static void startDownload() {
  if (xTaskCreate(downloadTask, "upd_dl", 10240, nullptr, 3, nullptr) != pdPASS) {
    Lk l;
    fail("no memory for the download");
  }
}

// ---- HTTP -----------------------------------------------------------------------------------------------------------
static void sendJson(httpd_req_t* req, int status, const String& body, const char* nonce) {
  char st[8];
  snprintf(st, sizeof st, "%d", status);
  httpd_resp_set_status(req, status == 200 ? "200 OK" : status == 400 ? "400 Bad Request" : status == 401 ? "401 Unauthorized"
                             : status == 404 ? "404 Not Found" : status == 409 ? "409 Conflict" : status == 503 ? "503 Service Unavailable"
                             : "500 Internal Server Error");
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  char sig[65];
  if (nonce && nonce[0] && U.paired) {
    proto::responseSig(U.key, nonce, status, body.c_str(), body.length(), sig);
    httpd_resp_set_hdr(req, "X-Gw-Sig", sig);
  }
  httpd_resp_send(req, body.c_str(), body.length());
}

static String jsonErr(const char* e) {
  String s = "{\"ok\":false,\"error\":\"";
  for (const char* p = e; *p; p++)
    if (*p != '"' && *p != '\\' && (unsigned char)*p >= 0x20) s += *p;
  return s + "\",\"updater\":true}";
}

// The value of a flat JSON key (a string or a number/bool literal) into out. False when absent.
static bool jget(const char* j, const char* key, char* out, size_t cap) {
  char pat[24];
  snprintf(pat, sizeof pat, "\"%s\"", key);
  const char* p = strstr(j, pat);
  if (!p) return false;
  p += strlen(pat);
  while (*p == ' ' || *p == ':') p++;
  size_t n = 0;
  if (*p == '"') {
    for (p++; *p && *p != '"' && n + 1 < cap; p++) out[n++] = *p;
  } else {
    for (; *p && *p != ',' && *p != '}' && *p != ' ' && n + 1 < cap; p++) out[n++] = *p;
  }
  out[n] = 0;
  return true;
}

static String statusJson() {
  Lk l;
  char b[640];
  snprintf(b, sizeof b,
           "{\"updater\":true,\"version\":\"%s\",\"board\":\"%s\",\"state\":\"%s\",\"error\":\"%s\",\"by\":\"%s\","
           "\"target\":\"%s\",\"from\":\"%s\",\"size\":%lu,\"received\":%lu,\"progress\":%u,\"app\":{\"valid\":%s,\"version\":\"%s\"},"
           "\"tries\":%u,\"rssi\":%d,\"upload_open\":%s}",
           GW_FW_VERSION, BOARD_KEY, kSt[U.st], U.err, !U.ticket ? "" : U.t.by == upd::BY_GITHUB ? "github" : U.t.by == upd::BY_WEB ? "web" : "zigmon",
           U.ticket ? U.t.version : "", U.ticket ? U.t.from : "", (unsigned long)(U.ticket ? U.t.size : 0), (unsigned long)U.received,
           (unsigned)(U.ticket && U.t.size ? (uint64_t)U.received * 100 / U.t.size : 0), U.appValid ? "true" : "false", U.appVersion,
           (unsigned)U.tries, (int)WiFi.RSSI(), (!U.pwSet && !U.appValid) ? "true" : "false");
  return String(b);
}

static int readBody(httpd_req_t* req, uint8_t* buf, size_t cap, size_t* got) {
  size_t n = req->content_len;
  *got = 0;
  if (n > cap) return 413;
  while (*got < n) {
    int r = httpd_req_recv(req, (char*)buf + *got, n - *got);
    if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (r <= 0) return 400;
    *got += (size_t)r;
  }
  return 0;
}

static bool queryU32(httpd_req_t* req, const char* k, uint32_t* out) {
  char q[64], v[16];
  return httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK && httpd_query_key_value(q, k, v, sizeof v) == ESP_OK &&
         parseU32(v, out);
}

static uint8_t* g_body = nullptr;   // CHUNK + 1, one request at a time (the server has one task)

// The status page: what happens, a retry, the app back; a file for a first install
static const char kPage[] =
    "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>ZIGMon Gateway updater</title><style>body{font:15px system-ui,sans-serif;background:#0d1117;color:#e6e9ef;margin:0;"
    "padding:24px}main{max-width:640px;margin:auto}.c{background:#161b22;border:1px solid #262c37;border-radius:14px;padding:20px;"
    "margin-bottom:16px}h1{font-size:20px}b{color:#58a6ff}.e{color:#f85149}.bar{height:10px;background:#0d1117;border-radius:6px;"
    "border:1px solid #262c37;overflow:hidden;margin:12px 0}.bar i{display:block;height:100%;background:#3fb950;width:0}"
    "button{background:#1b212b;color:#e6e9ef;border:1px solid #33405a;border-radius:10px;padding:10px 16px;margin:6px 6px 0 0;"
    "font:inherit}small{color:#8b94a3}</style></head><body><main><h1>ZIGMon Gateway &middot; updater</h1><div class=c>"
    "<div id=s>...</div><div class=bar><i id=p></i></div><div id=e class=e></div><button id=r hidden>Try the download again"
    "</button><button id=a hidden>Start the app</button></div><div class=c id=u hidden>No app is installed: choose the "
    "gateway's app image (ZigmonGateway-x.y.z-esp32-esp32-wroom32.bin) <input type=file id=f accept=.bin><div id=m></div></div>"
    "<small>This board has one app slot: the updater writes it, checks it (SHA-256, marker, ESP-IDF's image check) and starts "
    "it. It never erases itself, so nothing here can leave the gateway without it.</small></main><script>"
    "const $=i=>document.getElementById(i);async function t(){try{const s=await(await fetch('/upd/status',{cache:'no-store'})).json();"
    "$('s').innerHTML='State: <b>'+s.state+'</b>'+(s.target?' &middot; installing '+s.target+(s.by?' (from '+s.by+')':''):'')+"
    "'<br><small>App: '+(s.app.valid?s.app.version:'none')+' &middot; updater '+s.version+'</small>';$('p').style.width=s.progress+'%';"
    "$('e').textContent=s.error||'';$('r').hidden=!(s.state=='failed'&&s.by=='github');$('a').hidden=!(s.app.valid&&s.state!='receiving'"
    "&&s.state!='downloading');$('u').hidden=!s.upload_open}catch(e){}setTimeout(t,1500)}t();"
    "$('r').onclick=()=>fetch('/upd/retry',{method:'POST'});$('a').onclick=()=>fetch('/upd/boot',{method:'POST'});"
    "$('f').onchange=async()=>{const f=$('f').files[0];if(!f)return;const b=new Uint8Array(await f.arrayBuffer());"
    "const h=Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',b)),x=>x.toString(16).padStart(2,'0')).join('');"
    "const v=(new TextDecoder().decode(b).match(/ZGWFW1\\|([0-9.]+)\\|/)||[])[1]||'';let r=await fetch('/upd/begin',{method:'POST',"
    "body:JSON.stringify({size:b.length,sha256:h,version:v})});if(!r.ok){$('m').textContent=(await r.json()).error;return}"
    "for(let o=0;o<b.length;o+=16384){r=await fetch('/upd/chunk?offset='+o,{method:'POST',body:b.subarray(o,o+16384)});"
    "if(!r.ok){$('m').textContent=(await r.json()).error;return}$('m').textContent=Math.round(o*100/b.length)+' %'}"
    "r=await fetch('/upd/finish',{method:'POST'});$('m').textContent=r.ok?'Written: restarting into it':(await r.json()).error}"
    "</script></body></html>";

static esp_err_t handler(httpd_req_t* req) {
  const bool post = req->method == HTTP_POST;
  char path[64];
  size_t k = 0;
  while (req->uri[k] && req->uri[k] != '?' && k + 1 < sizeof path) { path[k] = req->uri[k]; k++; }
  path[k] = 0;
  char why[128] = "";
  if (!strcmp(path, "/") && !post) {
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_send(req, kPage, sizeof kPage - 1);
    return ESP_OK;
  }
  size_t got = 0;
  int bst = post ? readBody(req, g_body, CHUNK, &got) : 0;
  if (bst) { sendJson(req, bst, jsonErr(bst == 413 ? "body too large" : "could not read the body"), nullptr); return ESP_OK; }
  g_body[got] = 0;

  // ---- the browser's API (/upd/...) ----
  if (!strncmp(path, "/upd/", 5)) {
    const char* op = path + 5;
    if (!strcmp(op, "status") && !post) { sendJson(req, 200, statusJson(), nullptr); return ESP_OK; }
    if (!post) { sendJson(req, 404, jsonErr("not found"), nullptr); return ESP_OK; }
    char tok[40] = "";
    httpd_req_get_hdr_value_str(req, "X-Upd-Token", tok, sizeof tok);
    Lk l;
    // a web upload: the ticket's token; a first install (no app, no admin password): open
    const bool open = !U.pwSet && !U.appValid && !U.open;
    const bool allowed = (U.ticket && U.t.by == upd::BY_WEB && upd::tokenOk(U.t, tok)) || open ||
                         (U.ticket && U.t.by == upd::BY_WEB && U.st == ST_RECEIVING && !U.t.token[0]);
    if (!strcmp(op, "retry")) {
      if (U.ticket && U.t.by == upd::BY_GITHUB && U.st == ST_FAILED) { U.st = ST_DOWNLOADING; startDownload(); sendJson(req, 200, "{\"ok\":true}", nullptr); }
      else sendJson(req, 409, jsonErr("nothing to try again"), nullptr);
      return ESP_OK;
    }
    if (!strcmp(op, "boot")) {
      if (bootApp("asked on the updater's page")) sendJson(req, 200, "{\"ok\":true,\"rebooting\":true}", nullptr);
      else sendJson(req, 409, jsonErr("no intact app to start (or an image is being written)"), nullptr);
      return ESP_OK;
    }
    if (!allowed) { sendJson(req, 401, jsonErr("this upload needs the token the gateway's own page handed over"), nullptr); return ESP_OK; }
    if (!strcmp(op, "begin")) {   // the first-install page: a ticket of its own
      char v[24] = "", sz[16] = "", sh[70] = "";
      jget((const char*)g_body, "version", v, sizeof v);
      jget((const char*)g_body, "size", sz, sizeof sz);
      jget((const char*)g_body, "sha256", sh, sizeof sh);
      upd::Ticket t;
      memset(&t, 0, sizeof t);
      t.ver = 1;
      t.by = upd::BY_WEB;
      parseU32(sz, &t.size);
      copyStr(t.sha256, sizeof t.sha256, sh);
      copyStr(t.version, sizeof t.version, v);
      crypto::randomHex(t.token, 16);
      const char* p = upd::problem(t, U.app ? U.app->size : 0);
      if (p) { sendJson(req, 400, jsonErr(p), nullptr); return ESP_OK; }
      t.token[0] = 0;   // this page's upload goes on without a token (it is open: no app, no password)
      U.t = t;
      U.ticket = true;
      U.st = ST_RECEIVING;
      U.received = 0;
      sendJson(req, 200, "{\"ok\":true,\"chunk\":16384}", nullptr);
      return ESP_OK;
    }
    if (!strcmp(op, "chunk")) {
      uint32_t off = 0, expect;
      if (!queryU32(req, "offset", &off)) { sendJson(req, 400, jsonErr("offset: ?offset=N"), nullptr); return ESP_OK; }
      int st = writeChunk(off, g_body, got, why, sizeof why, &expect);
      if (st == 409 && expect != UINT32_MAX) sendJson(req, 409, String("{\"ok\":false,\"error\":\"wrong offset\",\"expect\":") + expect + "}", nullptr);
      else if (st) sendJson(req, st, jsonErr(why), nullptr);
      else sendJson(req, 200, String("{\"ok\":true,\"received\":") + U.received + "}", nullptr);
      return ESP_OK;
    }
    if (!strcmp(op, "finish")) {
      int st = finishWrite(why, sizeof why);
      sendJson(req, st ? st : 200, st ? jsonErr(why) : String("{\"ok\":true,\"rebooting\":true}"), nullptr);
      return ESP_OK;
    }
    if (!strcmp(op, "abort")) {
      fail("cancelled by the browser");
      sendJson(req, 200, "{\"ok\":true}", nullptr);
      return ESP_OK;
    }
    sendJson(req, 404, jsonErr("not found"), nullptr);
    return ESP_OK;
  }

  // ---- ZIGMon's signed API (/zigmon/v1/...) ----
  if (strncmp(path, "/zigmon/v1/", 11) != 0) { sendJson(req, 404, jsonErr("the gateway is in its updater"), nullptr); return ESP_OK; }
  char ts[16] = "", nonce[40] = "", sig[72] = "";
  bool hTs = httpd_req_get_hdr_value_str(req, "X-Zigmon-Ts", ts, sizeof ts) == ESP_OK;
  bool hN = httpd_req_get_hdr_value_str(req, "X-Zigmon-Nonce", nonce, sizeof nonce) == ESP_OK;
  bool hS = httpd_req_get_hdr_value_str(req, "X-Zigmon-Sig", sig, sizeof sig) == ESP_OK;
  const char* rn = hN && isHex(nonce, 32) ? nonce : nullptr;
  Lk l;
  if (!U.paired) { sendJson(req, 401, jsonErr("not paired"), nullptr); return ESP_OK; }
  uint32_t reqTs = 0;
  proto::Verdict v = proto::verifyRequest(U.key, U.ring, (uint32_t)time(nullptr), post ? "POST" : "GET", req->uri, hTs ? ts : nullptr,
                                          hN ? nonce : nullptr, hS ? sig : nullptr, g_body, got, &reqTs);
  if (v != proto::Verdict::Ok) { sendJson(req, 401, jsonErr(proto::verdictText(v)), rn); return ESP_OK; }
  if ((uint32_t)time(nullptr) < GW_CLOCK_VALID_FROM) {   // no NTP here: the signed ts sets the clock
    struct timeval tv = {(time_t)reqTs, 0};
    settimeofday(&tv, nullptr);
  }
  const char* r = path + 10;   // "/hello", "/firmware", "/firmware/begin", ...
  if (!strcmp(r, "/hello") && !post) {
    char b[480];
    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(b, sizeof b,
             "{\"v\":%d,\"id\":\"%02x%02x%02x%02x%02x%02x\",\"name\":\"%s\",\"fw\":\"%s\",\"model\":\"%s\",\"board\":\"%s\","
             "\"updater\":true,\"fw_update\":true,\"modules\":[],\"state\":\"%s\",\"uptime\":%lu,\"rssi\":%d}",
             GW_PROTOCOL_VERSION, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], g_name, GW_FW_VERSION, CHIP, BOARD_KEY, kSt[U.st],
             (unsigned long)(millis() / 1000), (int)WiFi.RSSI());
    sendJson(req, 200, b, rn);
    return ESP_OK;
  }
  if (!strcmp(r, "/firmware") && !post) {
    char b[600];
    const char* st = U.st == ST_RECEIVING || U.st == ST_DOWNLOADING ? "receiving" : U.st == ST_VERIFYING ? "verifying"
                     : U.st == ST_DONE ? "rebooting" : "updater";
    snprintf(b, sizeof b,
             "{\"running\":{\"version\":\"%s\",\"chip\":\"%s\",\"board\":\"%s\",\"partition\":\"updater\",\"updater\":true},"
             "\"other\":{\"version\":\"%s\",\"valid\":%s},\"state\":\"%s\",\"updater\":{\"state\":\"%s\",\"error\":\"%s\","
             "\"target\":\"%s\"},\"progress\":%u,\"received\":%lu,\"offer\":[],\"request\":null}",
             GW_FW_VERSION, CHIP, BOARD_KEY, U.appVersion, U.appValid ? "true" : "false", st, kSt[U.st], U.err,
             U.ticket ? U.t.version : "", (unsigned)(U.ticket && U.t.size ? (uint64_t)U.received * 100 / U.t.size : 0),
             (unsigned long)U.received);
    sendJson(req, 200, b, rn);
    return ESP_OK;
  }
  if (!strcmp(r, "/firmware/begin") && post) {
    // a begin here: the ticket's own (ZIGMon asks again after the restart) or a new one (ZIGMon retries a failed one)
    char v[24] = "", sz[16] = "", sh[70] = "", dg[8] = "";
    jget((const char*)g_body, "version", v, sizeof v);
    jget((const char*)g_body, "size", sz, sizeof sz);
    jget((const char*)g_body, "sha256", sh, sizeof sh);
    jget((const char*)g_body, "downgrade", dg, sizeof dg);
    upd::Ticket t;
    memset(&t, 0, sizeof t);
    t.ver = 1;
    t.by = upd::BY_ZIGMON;
    parseU32(sz, &t.size);
    for (int i = 0; sh[i] && i < 64; i++) t.sha256[i] = (char)tolower((unsigned char)sh[i]);
    copyStr(t.version, sizeof t.version, v);
    copyStr(t.from, sizeof t.from, U.ticket ? U.t.from : U.appValid ? U.appVersion : "");
    t.downgrade = !strcmp(dg, "true");
    const char* p = upd::problem(t, U.app ? U.app->size : 0);
    if (p) { sendJson(req, 400, jsonErr(p), rn); return ESP_OK; }
    if (U.st == ST_VERIFYING || U.st == ST_DONE || (U.st == ST_DOWNLOADING && U.open)) {
      sendJson(req, 409, jsonErr("busy: an image is being checked or downloaded"), rn);
      return ESP_OK;
    }
    bool same = U.ticket && !strcmp(U.t.sha256, t.sha256) && U.t.size == t.size;
    if (!same || U.received == 0) {
      if (U.open) { esp_ota_abort(U.h); U.open = false; }
      U.t = t;
      U.ticket = true;
      U.received = 0;
      U.st = ST_RECEIVING;
      U.err[0] = 0;
      U.lastData = millis();
    }
    sendJson(req, 200, String("{\"ok\":true,\"chunk\":") + CHUNK + ",\"updater\":true,\"received\":" + U.received + "}", rn);
    return ESP_OK;
  }
  if (!strcmp(r, "/firmware/chunk") && post) {
    uint32_t off = 0, expect;
    if (!queryU32(req, "offset", &off)) { sendJson(req, 400, jsonErr("offset: ?offset=N"), rn); return ESP_OK; }
    if (U.ticket && U.t.by != upd::BY_ZIGMON) { sendJson(req, 409, jsonErr("an update from another source is in progress"), rn); return ESP_OK; }
    int st = writeChunk(off, g_body, got, why, sizeof why, &expect);
    if (st == 409 && expect != UINT32_MAX) sendJson(req, 409, String("{\"ok\":false,\"error\":\"wrong offset\",\"expect\":") + expect + "}", rn);
    else if (st) sendJson(req, st, jsonErr(why), rn);
    else sendJson(req, 200, String("{\"ok\":true,\"received\":") + U.received + "}", rn);
    return ESP_OK;
  }
  if (!strcmp(r, "/firmware/finish") && post) {
    int st = finishWrite(why, sizeof why);
    sendJson(req, st ? st : 200, st ? jsonErr(why) : String("{\"ok\":true,\"rebooting\":true}"), rn);
    return ESP_OK;
  }
  if (!strcmp(r, "/firmware/abort") && post) {
    fail("abandoned by ZIGMon");
    sendJson(req, 200, "{\"ok\":true}", rn);
    return ESP_OK;
  }
  sendJson(req, 503, jsonErr("the gateway is in its updater: only /hello and /firmware answer"), rn);
  return ESP_OK;
}

// ---- start -----------------------------------------------------------------------------------------------------------
static void loadNvs(char* ssid, char* pass, bool* dhcp, uint8_t ip[16], char* host) {
  Preferences p;
  if (!p.begin(GW_NVS_NAMESPACE, true)) return;
  if (p.isKey("w_ssid")) p.getString("w_ssid", ssid, 33);
  if (p.isKey("w_pass")) p.getString("w_pass", pass, 65);
  *dhcp = p.getBool("w_dhcp", true);
  if (p.getBytesLength("w_ip") == 16) p.getBytes("w_ip", ip, 16);
  if (p.isKey("host")) p.getString("host", host, 33);
  if (p.isKey("name")) p.getString("name", g_name, sizeof g_name);
  for (char* c = g_name; *c; c++)
    if (*c == '"' || *c == '\\' || (unsigned char)*c < 0x20) *c = '?';
  U.paired = p.getBytesLength("z_key") == 32 && p.getBytes("z_key", U.key, 32) == 32;
  U.pwSet = p.getBytesLength("pw_dk") == 32;
  if (p.isKey("tls_cert")) g_cert = p.getString("tls_cert", "");
  if (p.isKey("tls_key")) g_tlsKey = p.getString("tls_key", "");
  p.end();
  Preferences q;
  if (q.begin(upd::NS, true)) {
    if (q.getBytesLength(upd::KEY) == sizeof U.t && q.getBytes(upd::KEY, &U.t, sizeof U.t) == sizeof U.t) U.ticket = true;
    q.end();
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  g_mx = xSemaphoreCreateMutex();
  g_body = (uint8_t*)malloc(CHUNK + 1);
  Serial.printf("\n[updater] ZIGMon Gateway updater %s\n", GW_FW_VERSION);
  checkApp();
  char ssid[33] = "", pass[65] = "", host[33] = "";
  bool dhcp = true;
  uint8_t ip[16] = {0};
  loadNvs(ssid, pass, &dhcp, ip, host);
  if (U.ticket) {
    const char* p = upd::problem(U.t, U.app ? U.app->size : 0);
    if (p) {
      Serial.printf("[updater] the ticket is not usable (%s): dropped\n", p);
      U.ticket = false;
    } else {
      Serial.printf("[updater] ticket: %s from %s, %lu bytes\n", U.t.version, U.t.by == upd::BY_GITHUB ? "GitHub" : U.t.by == upd::BY_WEB ? "the web UI" : "ZIGMon",
                    (unsigned long)U.t.size);
      U.st = U.t.by == upd::BY_GITHUB ? ST_DOWNLOADING : ST_RECEIVING;
    }
  }
  if (!U.ticket && U.appValid) {
    // nothing to do here (an old ticket, a rolled-back app's restart): the app again, unless it was rolled back
    esp_ota_img_states_t s;
    bool rolledBack = esp_ota_get_state_partition(U.app, &s) == ESP_OK && s != ESP_OTA_IMG_VALID && s != ESP_OTA_IMG_UNDEFINED;
    if (!rolledBack && bootApp("no update to do")) { delay(500); ESP.restart(); }
  }
  U.lastData = millis();
  WiFi.mode(WIFI_STA);
  if (host[0]) WiFi.setHostname(host);
  if (!dhcp && ip[0]) WiFi.config(IPAddress(ip[0], ip[1], ip[2], ip[3]), IPAddress(ip[8], ip[9], ip[10], ip[11]),
                                  IPAddress(ip[4], ip[5], ip[6], ip[7]), IPAddress(ip[12], ip[13], ip[14], ip[15]));
  if (ssid[0]) WiFi.begin(ssid, pass);
  memset(pass, 0, sizeof pass);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 30000) delay(200);
  Serial.printf("[updater] Wi-Fi %s %s\n", WiFi.status() == WL_CONNECTED ? "up," : "not up yet", WiFi.localIP().toString().c_str());
  if (g_cert.length() > 100 && g_tlsKey.length() > 100) {
    httpd_ssl_config_t c = HTTPD_SSL_CONFIG_DEFAULT();
    c.servercert = (const uint8_t*)g_cert.c_str();
    c.servercert_len = g_cert.length() + 1;
    c.prvtkey_pem = (const uint8_t*)g_tlsKey.c_str();
    c.prvtkey_len = g_tlsKey.length() + 1;
    c.httpd.uri_match_fn = httpd_uri_match_wildcard;
    c.httpd.stack_size = 10240;
    c.httpd.max_open_sockets = 3;
    c.httpd.lru_purge_enable = true;
    if (httpd_ssl_start(&g_srv, &c) == ESP_OK) {
      httpd_uri_t g = {"/*", HTTP_GET, handler, nullptr};
      httpd_uri_t p = {"/*", HTTP_POST, handler, nullptr};
      httpd_register_uri_handler(g_srv, &g);
      httpd_register_uri_handler(g_srv, &p);
      Serial.println("[updater] HTTPS up (the gateway's certificate)");
    } else {
      Serial.println("[updater] the HTTPS server did not start");
    }
  } else {
    Serial.println("[updater] no TLS certificate in NVS: no web page (flash the app over USB)");
  }
  if (U.ticket && U.t.by == upd::BY_GITHUB) startDownload();
}

void loop() {
  delay(200);
  uint32_t now = millis();
  bool restart = false, back = false;
  {
    Lk l;
    if (U.bootAt && (int32_t)(now - U.bootAt) >= 0) restart = true;
    // nothing came within 10 minutes: when the app is intact (nothing written), it starts again
    if (!U.bootAt && (U.st == ST_RECEIVING || U.st == ST_WAITING) && !U.open && U.received == 0 && now - U.lastData > upd::IDLE_S * 1000u) back = true;
    // a stalled transfer: given up (the app slot is not intact any more: the updater stays, waiting for a new one)
    if (U.open && U.st == ST_RECEIVING && now - U.lastData > upd::IDLE_S * 1000u) fail("no data for 10 minutes: send the update again");
    // GitHub: a failed download is tried again in a minute, five times
    if (U.st == ST_FAILED && U.ticket && U.t.by == upd::BY_GITHUB && U.tries < 5 && now - U.lastData > 60000) {
      U.st = ST_DOWNLOADING;
      U.lastData = now;
      startDownload();
    }
    if (back && !bootApp("no update came within 10 minutes")) back = false;
  }
  if (restart || back) {
    delay(300);
    ESP.restart();
  }
  if (WiFi.status() != WL_CONNECTED) {
    static uint32_t last = 0;
    if (now - last > 15000) {
      last = now;
      WiFi.reconnect();
    }
  }
}
