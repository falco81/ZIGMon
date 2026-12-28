// ZIGMon ESP32 Gateway - network tests (see core_nettest.h).
#include "core_nettest.h"

#include <WiFi.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <time.h>

#include "gw_config.h"
#if GW_IS_PICO
#  include "zgw_sockets.h"   // (Pico) arduino-pico builds lwIP without its socket layer: esp32/pico has one
#else
#  include "lwip/netdb.h"
#  include "lwip/sockets.h"
#endif
#include <unistd.h>
#if __has_include("esp_crt_bundle.h")
#  include "esp_crt_bundle.h"
#  include "esp_http_client.h"
#  define GW_HAVE_HTTPS_TEST 1
#else
#  define GW_HAVE_HTTPS_TEST 0
#endif
#if __has_include("ping/ping_sock.h")
#  include "lwip/ip_addr.h"
#  include "ping/ping_sock.h"
#  define GW_HAVE_PING 1
#else
#  define GW_HAVE_PING 0
#endif

#include "core_config.h"
#include "core_https.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_netcfg.h"
#include "core_sys.h"
#include "core_util.h"
#include "core_worker.h"
#include "gw_config.h"

namespace gw {
namespace nettest {

enum Kind : uint8_t { K_NONE, K_DNS, K_TCP, K_HTTPS, K_NTP, K_PING };
static const char* const kNames[] = {"", "dns", "tcp", "https", "ntp", "ping"};

static const size_t MAX_DETAILS = 10;

struct Result {
  uint8_t kind;
  bool ok;
  uint32_t ms;
  char target[208];
  char summary[160];
  uint8_t n;
  char k[MAX_DETAILS][20];
  char v[MAX_DETAILS][112];
  void detail(const char* key, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
};

void Result::detail(const char* key, const char* fmt, ...) {
  if (n >= MAX_DETAILS) return;
  copyStr(k[n], sizeof k[n], key);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(v[n], sizeof v[n], fmt, ap);
  va_end(ap);
  n++;
}

struct Req {
  uint8_t kind;
  char host[64];
  uint16_t port;
  char url[208];
};

// Shared with the web handlers and the CLI under the gateway lock.
static Result* g_last = nullptr;        // PSRAM when there is some
static volatile bool g_running = false;
static uint8_t g_runKind = K_NONE;
static char g_runTarget[208];
static uint32_t g_startedMs = 0, g_doneAt = 0, g_seq = 0;

static void fmtIp4(const struct sockaddr* sa, char* out, size_t cap) {
  const uint8_t* b = (const uint8_t*)&((const struct sockaddr_in*)sa)->sin_addr.s_addr;
  snprintf(out, cap, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static void addDnsServers(Result& r) {
  String d1 = net::dnsIP(0).toString(), d2 = (uint32_t)net::dnsIP(1) ? net::dnsIP(1).toString() : String("");
  r.detail("DNS servers", "%s%s%s%s", d1.c_str(), d2.length() ? ", " : "", d2.c_str(),
           (strcmp(net::activeName(), "eth") == 0 ? config::net().eth.dnsManual : config::net().dnsManual)
               ? " (manual)" : " (from DHCP / the router)");
}

// ---- DNS ------------------------------------------------------------------------------------

static void runDns(const Req& q, Result& r) {
  struct addrinfo hints;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  uint32_t t0 = millis();
  int rc = getaddrinfo(q.host, nullptr, &hints, &res);
  r.ms = millis() - t0;
  addDnsServers(r);
  if (rc != 0 || !res) {
    snprintf(r.summary, sizeof r.summary, "%s does not resolve (lwIP error %d)", q.host, rc);
    r.detail("Hint", "%s", "check the DNS servers above; try DNS 1.1.1.1 on the Network page");
    if (res) freeaddrinfo(res);
    return;
  }
  int n4 = 0, n6 = 0;
  for (struct addrinfo* a = res; a; a = a->ai_next) {
    if (a->ai_family == AF_INET && n4 < 4) {
      char ip[16];
      fmtIp4(a->ai_addr, ip, sizeof ip);
      r.detail(n4 ? "" : "IPv4", "%s", ip);
      n4++;
    } else if (a->ai_family != AF_INET) {
      n6++;
    }
  }
  if (n6) r.detail("IPv6", "%d address(es)", n6);
  freeaddrinfo(res);
  r.ok = r.ms <= GW_NETTEST_DNS_MS;
  if (r.ok) snprintf(r.summary, sizeof r.summary, "%s resolves (%lu ms)", q.host, (unsigned long)r.ms);
  else snprintf(r.summary, sizeof r.summary, "%s resolves, but only after %lu ms (timeout %u ms)", q.host,
                (unsigned long)r.ms, (unsigned)GW_NETTEST_DNS_MS);
}

// ---- TCP ------------------------------------------------------------------------------------

static void runTcp(const Req& q, Result& r) {
  struct addrinfo hints;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  char ps[8];
  snprintf(ps, sizeof ps, "%u", (unsigned)q.port);
  uint32_t t0 = millis();
  if (getaddrinfo(q.host, ps, &hints, &res) != 0 || !res) {
    r.ms = millis() - t0;
    snprintf(r.summary, sizeof r.summary, "%s does not resolve", q.host);
    addDnsServers(r);
    if (res) freeaddrinfo(res);
    return;
  }
  char ip[16];
  fmtIp4(res->ai_addr, ip, sizeof ip);
  r.detail("Address", "%s:%u", ip, (unsigned)q.port);
  uint32_t tc = millis();
  int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s < 0) {
    freeaddrinfo(res);
    snprintf(r.summary, sizeof r.summary, "no socket (errno %d): too many connections open?", errno);
    return;
  }
  int fl = fcntl(s, F_GETFL, 0);
  fcntl(s, F_SETFL, fl | O_NONBLOCK);
  int rc = connect(s, res->ai_addr, res->ai_addrlen);
  freeaddrinfo(res);
  int err = 0;
  if (rc < 0 && errno != EINPROGRESS) {
    err = errno;
  } else if (rc < 0) {
    fd_set w;
    FD_ZERO(&w);
    FD_SET(s, &w);
    struct timeval tv;
    tv.tv_sec = GW_NETTEST_TCP_MS / 1000;
    tv.tv_usec = (GW_NETTEST_TCP_MS % 1000) * 1000;
    int sr = select(s + 1, nullptr, &w, nullptr, &tv);
    if (sr == 0) err = ETIMEDOUT;
    else if (sr < 0) err = errno;
    else {
      socklen_t len = sizeof err;
      getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
    }
  }
  close(s);
  r.ms = millis() - t0;
  r.detail("Connect", "%lu ms", (unsigned long)(millis() - tc));
  if (err == 0) {
    r.ok = true;
    snprintf(r.summary, sizeof r.summary, "%s:%u accepts connections (%lu ms)", q.host, (unsigned)q.port,
             (unsigned long)r.ms);
  } else if (err == ETIMEDOUT) {
    snprintf(r.summary, sizeof r.summary, "%s:%u: no answer within %u ms (a firewall drops it?)", q.host,
             (unsigned)q.port, (unsigned)GW_NETTEST_TCP_MS);
  } else {
    snprintf(r.summary, sizeof r.summary, "%s:%u: %s (errno %d)", q.host, (unsigned)q.port,
             err == ECONNREFUSED ? "refused (nothing listens there)" : err == EHOSTUNREACH ? "host unreachable" : "failed",
             err);
  }
}

// ---- HTTPS ----------------------------------------------------------------------------------

#if GW_HAVE_HTTPS_TEST
static void runHttps(const Req& q, Result& r) {
  if (!clockSet()) r.detail("Clock", "%s", "NOT SET: certificates can't be checked against a date");
  uint32_t t0 = millis();
  for (int attempt = 0; attempt < 2; attempt++) {
    r.n = clockSet() ? 0 : 1;
    mem::log("nettest", "before TLS");
    mem::Stats ms0 = mem::stats();
    esp_http_client_config_t cfg = {};
    cfg.url = q.url;
    cfg.method = HTTP_METHOD_GET;
    cfg.timeout_ms = GW_NETTEST_HTTPS_MS;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;   // verified, hostname checked
    cfg.buffer_size = 1024;                          // the HTTP buffers; TLS records are mbedTLS's
    cfg.buffer_size_tx = 512;
    cfg.disable_auto_redirect = true;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) { snprintf(r.summary, sizeof r.summary, "%s", "out of memory for the HTTP client"); break; }
    esp_http_client_set_header(c, "User-Agent", "ZIGMon-Gateway");
    const esp_err_t oe = esp_http_client_open(c, 0);
    bool oom = false;
    if (oe != ESP_OK) {
      int code = 0, flags = 0;
      const esp_err_t te = esp_http_client_get_and_clear_last_tls_error(c, &code, &flags);
      const char* name = esp_err_to_name(te != ESP_OK ? te : oe);
      char fl[96];
      r.detail("esp_tls", "%s", name);
      r.detail("mbedTLS", "-0x%04X %s", (unsigned)(code < 0 ? -code : code), netcfg::mbedtlsErrName(code));
      r.detail("Verify flags", "0x%X %s", (unsigned)flags, netcfg::x509FlagsText((uint32_t)flags, fl, sizeof fl));
      r.detail("Internal RAM", "%lu KB free, largest %lu KB", (unsigned long)(ms0.intFree / 1024),
               (unsigned long)(ms0.intLargest / 1024));
      oom = netcfg::tlsOutOfMemory(code, name);
      if (oom) snprintf(r.summary, sizeof r.summary, "%s", "no memory for the TLS session (mbedTLS -0x7F00)");
      else if (flags) snprintf(r.summary, sizeof r.summary, "the certificate is not accepted: %s", fl);
      else snprintf(r.summary, sizeof r.summary, "the connection failed: %s", name);
    } else {
      int64_t len = esp_http_client_fetch_headers(c);
      int st = esp_http_client_get_status_code(c);
      char buf[256];
      int got = 0, rd;
      while (got < 4096 && (rd = esp_http_client_read(c, buf, sizeof buf)) > 0) got += rd;
      r.ok = st > 0;
      r.detail("HTTP status", "%d", st);
      r.detail("Body", "%lld B announced, %d B read", (long long)len, got);
      r.detail("Certificate", "%s", "verified against the ESP-IDF bundle");
      snprintf(r.summary, sizeof r.summary, "HTTPS works: HTTP %d, certificate verified", st);
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (!oom || attempt) break;
    // Out of memory: free the web server's sessions once and try again.
    https::dropSessions();
    delay(400);
    mem::log("nettest", "after closing the web sessions");
    r.detail("Retry", "%s", "after closing the web server's TLS sessions");
  }
  r.ms = millis() - t0;
}
#else
static void runHttps(const Req&, Result& r) {
  snprintf(r.summary, sizeof r.summary, "%s", "this core has no certificate bundle (esp_crt_bundle.h)");
}
#endif

// ---- NTP ------------------------------------------------------------------------------------

static void runNtp(const Req&, Result& r) {
  TimeConfig& t = config::timeCfg();
  r.detail("Servers", "%s%s%s%s%s", t.ntp[0], t.ntp[1][0] ? ", " : "", t.ntp[1], t.ntp[2][0] ? ", " : "", t.ntp[2]);
  if (!net::connected()) { snprintf(r.summary, sizeof r.summary, "%s", "not on the network (no Wi-Fi or Ethernet address)"); return; }
  uint32_t before = net::syncCount();
  uint32_t t0 = millis();
  time_t was = time(nullptr);
  net::applyTime();   // restarts SNTP: it asks at once
  while (net::syncCount() == before && millis() - t0 < GW_NETTEST_NTP_MS) delay(50);
  r.ms = millis() - t0;
  if (net::syncCount() == before) {
    snprintf(r.summary, sizeof r.summary, "no NTP answer within %u ms (UDP port 123 blocked?)", (unsigned)GW_NETTEST_NTP_MS);
    return;
  }
  long corr = (long)(time(nullptr) - was) - (long)(r.ms / 1000);
  r.ok = true;
  r.detail("Time now", "%s", net::formatLocal((uint32_t)time(nullptr)).c_str());
  r.detail("Correction", "%s%ld s", corr > 0 ? "+" : "", corr);
  r.detail("Zone", "%s", t.tz);
  snprintf(r.summary, sizeof r.summary, "the clock is synchronised (%lu ms)", (unsigned long)r.ms);
}

// ---- ping -----------------------------------------------------------------------------------

#if GW_HAVE_PING
struct PingState {
  volatile bool done;
  volatile uint32_t replies, timeouts, minMs, maxMs, sumMs;
  uint32_t sent;
};

static void pingOk(esp_ping_handle_t h, void* arg) {
  PingState* st = (PingState*)arg;
  uint32_t gap = 0;
  esp_ping_get_profile(h, ESP_PING_PROF_TIMEGAP, &gap, sizeof gap);
  st->replies = st->replies + 1;
  st->sumMs = st->sumMs + gap;
  if (gap < st->minMs) st->minMs = gap;
  if (gap > st->maxMs) st->maxMs = gap;
}
static void pingTimeout(esp_ping_handle_t, void* arg) {
  PingState* st = (PingState*)arg;
  st->timeouts = st->timeouts + 1;
}
static void pingEnd(esp_ping_handle_t h, void* arg) {
  PingState* st = (PingState*)arg;
  uint32_t req = 0;
  esp_ping_get_profile(h, ESP_PING_PROF_REQUEST, &req, sizeof req);
  st->sent = req;
  esp_ping_delete_session(h);   // the ping task frees itself after this callback
  st->done = true;
}

static void runPing(const Req& q, Result& r) {
  char target[16];
  if (q.host[0]) copyStr(target, sizeof target, q.host);
  else copyStr(target, sizeof target, net::gatewayIP().toString().c_str());
  copyStr(r.target, sizeof r.target, target);
  if (!net::connected()) { snprintf(r.summary, sizeof r.summary, "%s", "not on the network (no Wi-Fi or Ethernet address)"); return; }
  // Heap, not the stack: if the ping task outlives the wait, it still writes into valid memory.
  PingState* st = (PingState*)calloc(1, sizeof(PingState));
  if (!st) { snprintf(r.summary, sizeof r.summary, "%s", "out of memory"); return; }
  st->minMs = 0xFFFFFFFFu;
  esp_ping_config_t pc = ESP_PING_DEFAULT_CONFIG();
  pc.count = GW_NETTEST_PING_COUNT;
  pc.interval_ms = 500;
  pc.timeout_ms = 1000;
  ipaddr_aton(target, &pc.target_addr);
  esp_ping_callbacks_t cb = {};
  cb.cb_args = st;
  cb.on_ping_success = pingOk;
  cb.on_ping_timeout = pingTimeout;
  cb.on_ping_end = pingEnd;
  esp_ping_handle_t h = nullptr;
  uint32_t t0 = millis();
  esp_err_t pe = esp_ping_new_session(&pc, &cb, &h);
  if (pe != ESP_OK || esp_ping_start(h) != ESP_OK) {
    if (h) esp_ping_delete_session(h);
    free(st);
#if GW_IS_LINUX
    if (pe == ESP_ERR_NOT_SUPPORTED) {   // (Pi) a ping socket refused: the kernel's net.ipv4.ping_group_range
      snprintf(r.summary, sizeof r.summary, "%s", "ping is not allowed for the service's user (net.ipv4.ping_group_range)");
      return;
    }
#endif
    snprintf(r.summary, sizeof r.summary, "%s", "could not start the ping (out of memory?)");
    return;
  }
  const uint32_t limit = GW_NETTEST_PING_COUNT * 1500 + 2000;
  while (!st->done && millis() - t0 < limit) delay(50);
  r.ms = millis() - t0;
  if (!st->done) {
    esp_ping_stop(h);
    snprintf(r.summary, sizeof r.summary, "%s", "the ping did not finish in time");
    return;   // st stays allocated: the ping task may still use it
  }
  uint32_t rep = st->replies, sent = st->sent ? st->sent : GW_NETTEST_PING_COUNT;
  r.detail("Replies", "%lu of %lu", (unsigned long)rep, (unsigned long)sent);
  if (rep) {
    r.detail("Round trip", "min %lu / avg %lu / max %lu ms", (unsigned long)st->minMs,
             (unsigned long)(st->sumMs / rep), (unsigned long)st->maxMs);
  }
  r.ok = rep > 0;
  if (rep == sent) snprintf(r.summary, sizeof r.summary, "%s answers (%lu/%lu)", target, (unsigned long)rep, (unsigned long)sent);
  else if (rep) snprintf(r.summary, sizeof r.summary, "%s answers, %lu of %lu lost", target, (unsigned long)(sent - rep), (unsigned long)sent);
  else snprintf(r.summary, sizeof r.summary, "%s does not answer (or blocks ping)", target);
  free(st);
}
#else
static void runPing(const Req&, Result& r) {
  snprintf(r.summary, sizeof r.summary, "%s", "this core has no ping (ping/ping_sock.h)");
}
#endif

// ---- the job --------------------------------------------------------------------------------

static void job(void* arg) {
  Req* q = (Req*)arg;
  Result* r = (Result*)bigAlloc(sizeof(Result));
  if (r) {
    r->kind = q->kind;
    copyStr(r->target, sizeof r->target, g_runTarget);
    switch (q->kind) {
      case K_DNS: runDns(*q, *r); break;
      case K_TCP: runTcp(*q, *r); break;
      case K_HTTPS: runHttps(*q, *r); break;
      case K_NTP: runNtp(*q, *r); break;
      case K_PING: runPing(*q, *r); break;
      default: break;
    }
    LOGI("nettest", "%s %s: %s - %s", kNames[r->kind], r->target, r->ok ? "ok" : "FAILED", r->summary);
  }
  bigFree(q);
  Guard g;
  if (r) {
    if (g_last) bigFree(g_last);
    g_last = r;
  }
  g_running = false;
  g_doneAt = monoS();
  g_seq++;
}

bool start(const char* kind, const char* host, const char* port, const char* url, const char* source, String& err) {
  uint8_t k = K_NONE;
  for (uint8_t i = 1; i < sizeof kNames / sizeof kNames[0]; i++)
    if (kind && strcmp(kind, kNames[i]) == 0) k = i;
  if (k == K_NONE) { err = "test: dns, tcp, https, ntp or ping"; return false; }
  Req* q = (Req*)bigAlloc(sizeof(Req));
  if (!q) { err = "out of memory"; return false; }
  q->kind = k;
  const char* h = host ? host : "";
  char target[208] = "";
  bool okIn = true;
  switch (k) {
    case K_DNS:
      if (!*h) h = "api.yeeloc.com";
      okIn = netcfg::isHostName(h);
      if (!okIn) err = "host: a name such as api.yeeloc.com, or an IPv4 address";
      snprintf(target, sizeof target, "%s", h);
      break;
    case K_TCP:
      okIn = netcfg::isHostName(h) && netcfg::parsePort(port ? port : "", &q->port);
      if (!okIn) err = "host and port, e.g. api.yeeloc.com 443";
      snprintf(target, sizeof target, "%s:%s", h, port ? port : "");
      break;
    case K_HTTPS: {
      char hh[64];
      uint16_t p;
      const char* u = url && *url ? url : "https://api.yeeloc.com/";
      okIn = netcfg::parseHttpsUrl(u, hh, sizeof hh, &p);
      if (!okIn) err = "url: https://host[:port]/path";
      else copyStr(q->url, sizeof q->url, u);
      snprintf(target, sizeof target, "%s", u);
      break;
    }
    case K_NTP:
      snprintf(target, sizeof target, "%s", config::timeCfg().ntp[0]);
      break;
    case K_PING: {
      uint8_t b[4];
      okIn = !*h || (parseIPv4(h, b) && netcfg::isHostAddr(b));
      if (!okIn) err = "ping: an IPv4 address (empty = the router)";
      snprintf(target, sizeof target, "%s", *h ? h : "the router");
      break;
    }
  }
  if (!okIn) { bigFree(q); return false; }
  if (k != K_HTTPS) copyStr(q->host, sizeof q->host, h);
  Guard g;
  if (g_running) {
    bigFree(q);
    err = String("a test is running (") + kNames[g_runKind] + ")";
    return false;
  }
  g_running = true;
  g_runKind = k;
  copyStr(g_runTarget, sizeof g_runTarget, target);
  g_startedMs = millis();
  if (!worker::submit(job, q)) {
    g_running = false;
    bigFree(q);
    err = "the network worker is busy or out of memory: try again";
    return false;
  }
  LOGI("nettest", "%s %s started (%s)", kNames[k], target, source);
  return true;
}

bool running() { return g_running; }
uint32_t seq() { return g_seq; }

void get(JsonObject o) {
  Guard g;
  o["running"] = (bool)g_running;
  o["seq"] = g_seq;
  if (g_running) {
    o["kind"] = kNames[g_runKind];
    o["target"] = g_runTarget;
    o["elapsed"] = (uint32_t)(millis() - g_startedMs);
    return;
  }
  if (!g_last) return;
  const Result& r = *g_last;
  o["kind"] = kNames[r.kind];
  o["target"] = r.target;
  o["ok"] = r.ok;
  o["ms"] = r.ms;
  o["summary"] = r.summary;
  o["age"] = monoS() - g_doneAt;
  JsonArray d = o["details"].to<JsonArray>();
  for (uint8_t i = 0; i < r.n; i++) {
    JsonArray kv = d.add<JsonArray>();
    kv.add(r.k[i]);
    kv.add(r.v[i]);
  }
}

void print(Print& p) {
  Guard g;
  if (g_running) { p.printf("  %s %s: running...\n", kNames[g_runKind], g_runTarget); return; }
  if (!g_last) { p.println("  no test yet"); return; }
  const Result& r = *g_last;
  p.printf("  %s %s: %s  (%lu ms)\n  %s\n", kNames[r.kind], r.target, r.ok ? "OK" : "FAILED", (unsigned long)r.ms, r.summary);
  for (uint8_t i = 0; i < r.n; i++) p.printf("    %-13s %s\n", r.k[i], r.v[i]);
}

}  // namespace nettest
}  // namespace gw
