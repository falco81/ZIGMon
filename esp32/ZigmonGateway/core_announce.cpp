// ZIGMon ESP32 Gateway - "Tell ZIGMon when my address changes" (PROTOCOL.md 15): the setting, the watch on
// the address, and the notice sent by the network worker. Opt-in, off by default.
#include "core_announce.h"

#include <Preferences.h>
#include <new>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>

#include "gw_config.h"
#if GW_IS_PICO
#  include "zgw_sockets.h"   // (Pico) arduino-pico builds lwIP without its socket layer: esp32/pico has one
#else
#  include "lwip/sockets.h"
#endif

#include "core_announce_logic.h"
#include "core_config.h"
#include "core_crypto.h"
#include "core_log.h"
#include "core_net.h"
#include "core_sys.h"
#include "core_util.h"
#include "core_worker.h"
#include "gw_config.h"

namespace gw {
namespace announce {

namespace {

const char* const NS = "zgw_ann";

struct State {
  bool on = false;
  char url[URL_MAX + 1] = {0};
  uint32_t peer = 0;          // the address of the last correctly signed ZIGMon request (RAM only)
  IpWatch watch;
  // the last notice
  uint32_t lastAt = 0;        // Unix s (0: clock not set) - lastMono when not
  uint32_t lastMono = 0;
  bool lastOk = false;
  char lastMsg[96] = {0};
  char lastResult[16] = {0};
  uint32_t lastIp = 0;
  uint32_t sent = 0;
};
State g;

struct Job {
  Url u;
  char body[320];
  size_t len;
  char id[16];
  char ts[12];
  char nonce[36];
  char sig[68];
  uint8_t key[32];
  uint32_t ip;
};

void load() {
  Preferences p;
  g.on = false;
  g.url[0] = 0;
  if (!p.begin(NS, true)) return;
  g.on = p.getBool("on", false);
  char u[URL_MAX + 1] = {0};
  if (p.isKey("url") && p.getString("url", u, sizeof u) > 0) copyStr(g.url, sizeof g.url, u);
  p.end();
  Url x;
  const char* err = "";
  if (g.url[0] && !parseUrl(g.url, &x, &err)) g.url[0] = 0;
  if (!g.url[0]) g.on = false;
}

bool save() {
  Preferences p;
  if (!p.begin(NS, false)) return false;
  p.putBool("on", g.on);
  if (g.url[0]) p.putString("url", g.url);
  else p.remove("url");
  p.end();
  return true;
}

// The result of a notice, under the lock.
void finish(const Job& j, bool ok, const char* msg, const char* result) {
  Guard lock;
  g.watch.done(ok, monoS());
  g.lastOk = ok;
  g.lastAt = clockSet() ? nowUnix() : 0;
  g.lastMono = monoS();
  g.lastIp = j.ip;
  copyStr(g.lastMsg, sizeof g.lastMsg, msg);
  copyStr(g.lastResult, sizeof g.lastResult, result ? result : "");
  if (ok) g.sent++;
}

// On the network worker: one HTTP/1.0 POST, the answer read whole (it is small) and its signature checked.
void run(void* arg) {
  Job* j = (Job*)arg;
  char ipt[16];
  ipText(j->ip, ipt);
  WiFiClientSecure tls;
  WiFiClient plainc;
  WiFiClient* c = &plainc;
  if (j->u.tls) {
    // ZIGMon's certificate is not checked (it is often self-signed): the notice is signed with the device key and
    // carries nothing secret, ZIGMon's answer is signed back, and ZIGMon checks the gateway itself before it
    // takes the address.
    tls.setInsecure();
    tls.setHandshakeTimeout(10);
    c = &tls;
  }
  bool ok = false;
  char msg[96];
  char result[16] = {0};
  if (!c->connect(j->u.host, j->u.port, 8000)) {
    snprintf(msg, sizeof msg, "could not connect to %s:%u", j->u.host, (unsigned)j->u.port);
  } else {
    char head[640];
    int n = snprintf(head, sizeof head,
                     "POST %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: ZIGMon-Gateway/" GW_FW_VERSION "\r\n"
                     "Content-Type: application/json\r\nContent-Length: %u\r\nX-Gw-Id: %s\r\nX-Gw-Ts: %s\r\n"
                     "X-Gw-Nonce: %s\r\nX-Gw-Sig: %s\r\nConnection: close\r\n\r\n",
                     j->u.path, j->u.host, (unsigned)j->len, j->id, j->ts, j->nonce, j->sig);
    if (n <= 0 || (size_t)n >= sizeof head) {
      snprintf(msg, sizeof msg, "%s", "the request does not fit");
    } else {
      c->write((const uint8_t*)head, (size_t)n);
      c->write((const uint8_t*)j->body, j->len);
      char buf[1024];
      size_t got = 0;
      uint32_t t0 = millis();
      while (millis() - t0 < 10000 && got + 1 < sizeof buf) {
        int a = c->available();
        if (a > 0) {
          int r = c->read((uint8_t*)buf + got, sizeof buf - 1 - got);
          if (r > 0) got += (size_t)r;
        } else if (!c->connected()) {
          break;
        } else {
          delay(20);
        }
      }
      buf[got] = 0;
      int st = 0;
      size_t at = 0;
      if (!parseHttp(buf, got, &st, &at)) {
        snprintf(msg, sizeof msg, "%s", "no HTTP answer from ZIGMon");
      } else if (st == 404) {
        snprintf(msg, sizeof msg, "%s", "ZIGMon does not take notices (HTTP 404): is the gateway paired there, ZIGMon 5.62+?");
      } else if (st >= 300) {
        snprintf(msg, sizeof msg, "ZIGMon refused it (HTTP %d)", st);
      } else if (!answerOk(j->key, j->nonce, buf + at, got - at, result)) {
        snprintf(msg, sizeof msg, "%s", "the answer is not signed with the device key: not ZIGMon, or another ZIGMon");
      } else {
        ok = true;
        snprintf(msg, sizeof msg, "ZIGMon got %s (%s)", ipt, strcmp(result, "same") == 0 ? "it knew it" : "it checks it now");
      }
    }
  }
  c->stop();
  secureZero(j->key, sizeof j->key);
  if (ok) LOGI("announce", "%s", msg);
  else LOGW("announce", "%s", msg);
  finish(*j, ok, msg, result);
  delete j;
}

}  // namespace

void begin() {
  Guard lock;
  load();
  if (g.on) LOGI("announce", "tells ZIGMon at %s when its address changes", g.url);
}

bool enabled() { return g.on; }

void noteZigmon(httpd_req_t* req) {
  int fd = httpd_req_to_sockfd(req);
  if (fd < 0) return;
  struct sockaddr_storage ss;
  socklen_t n = sizeof ss;
  memset(&ss, 0, sizeof ss);
  if (getpeername(fd, (struct sockaddr*)&ss, &n) != 0) return;
  uint32_t ip = 0;
  if (ss.ss_family == AF_INET) {
    ip = ((struct sockaddr_in*)&ss)->sin_addr.s_addr;
  } else if (ss.ss_family == AF_INET6) {
    const uint8_t* b = (const uint8_t*)&((struct sockaddr_in6*)&ss)->sin6_addr;
    static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    if (memcmp(b, mapped, 12) == 0) memcpy(&ip, b + 12, 4);
  }
  if (ip) g.peer = ip;
}

bool set(bool on, const char* url, String& err) {
  char u[URL_MAX + 1];
  if (!copyStr(u, sizeof u, url ? url : "")) {
    err = "ZIGMon's address is too long";
    return false;
  }
  String t(u);
  t.trim();
  copyStr(u, sizeof u, t.c_str());
  if (u[0]) {
    Url x;
    const char* e = "";
    if (!parseUrl(u, &x, &e)) {
      err = e;
      return false;
    }
  } else if (on) {
    err = "ZIGMon's address is needed, like https://192.168.1.10";
    return false;
  }
  const bool was = g.on;
  const bool urlChanged = strcmp(u, g.url) != 0;
  g.on = on;
  copyStr(g.url, sizeof g.url, u);
  if (!save()) {
    err = "could not save the setting";
    return false;
  }
  if (on && (!was || urlChanged)) g.watch.kick(monoS());   // tell it now where it is
  LOGI("announce", "telling ZIGMon when the address changes: %s%s%s", on ? "on, " : "off", on ? "at " : "", on ? g.url : "");
  return true;
}

void kick() { g.watch.kick(monoS()); }

void loop() {
  static uint32_t lastLook = 0;
  const uint32_t now = monoS();
  if (now == lastLook) return;     // once a second is plenty
  lastLook = now;
  Guard lock;
  uint32_t ip = 0;
  String s = net::ip();
  if (!s.length() || !parseIp(s.c_str(), &ip)) ip = 0;
  g.watch.feed(ip, now);
  if (!g.on || !config::paired() || !g.url[0] || !g.watch.due(now)) return;
  Job* j = new (std::nothrow) Job();
  if (!j) return;
  const char* err = "";
  if (!parseUrl(g.url, &j->u, &err)) {
    delete j;
    return;
  }
  j->ip = ip;
  copyStr(j->id, sizeof j->id, gatewayId());
  const char* why = g.watch.told() == 0 && g.sent == 0 ? "boot" : "changed";
  const char* nn = net::activeName();
  j->len = buildBody(j->body, sizeof j->body, j->id, ip, GW_HTTPS_PORT, config::net().hostname, nn && *nn ? nn : "wifi",
                     GW_FW_VERSION, bootId(), why);
  if (!j->len) {
    delete j;
    return;
  }
  snprintf(j->ts, sizeof j->ts, "%lu", (unsigned long)(clockSet() ? nowUnix() : 0));
  crypto::randomHex(j->nonce, 16);
  memcpy(j->key, config::deviceKey(), sizeof j->key);
  sign(j->key, j->id, j->ts, j->nonce, j->body, j->len, j->sig);
  g.watch.started(now);
  if (!worker::submit(run, j)) {
    secureZero(j->key, sizeof j->key);
    delete j;
    g.watch.done(false, now);
    copyStr(g.lastMsg, sizeof g.lastMsg, "the network worker is busy: tried again later");
  }
}

void json(JsonObject o) {
  o["on"] = g.on;
  o["url"] = g.url;
  char a[16];
  if (g.peer) {
    ipText(g.peer, a);
    o["suggest"] = String("https://") + a;     // where the last signed ZIGMon request came from
  } else {
    o["suggest"] = "";
  }
  JsonObject st = o["state"].to<JsonObject>();
  const uint32_t now = monoS();
  if (g.watch.ip()) { ipText(g.watch.ip(), a); st["ip"] = a; }
  if (g.watch.told()) { ipText(g.watch.told(), a); st["told"] = a; }
  st["sending"] = g.watch.inFlight();
  st["next_in"] = g.on ? g.watch.nextIn(now) : 0;
  st["gave_up"] = g.watch.gaveUp();
  st["tries"] = g.watch.tries();
  if (g.lastMono) {
    st["last_ok"] = g.lastOk;
    st["last_msg"] = g.lastMsg;
    st["last_ago"] = now - g.lastMono;
    if (g.lastAt) st["last_at"] = g.lastAt;
  }
}

}  // namespace announce
}  // namespace gw
