// ZIGMon ESP32 Gateway - the HTTPS server.
#include "core_https.h"

#include <WiFi.h>

#include "esp_https_server.h"
#include "esp_heap_caps.h"

#include "api.h"
#include "core_cert.h"
#include "core_config.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_memdiag.h"
#include "core_net.h"
#include "core_proto.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"

namespace gw {
namespace https {

static httpd_handle_t g_https = nullptr;
static httpd_handle_t g_http = nullptr;

const char* statusLine(int code) {
  switch (code) {
    case 200: return "200 OK";
    case 202: return "202 Accepted";
    case 204: return "204 No Content";
    case 301: return "301 Moved Permanently";
    case 400: return "400 Bad Request";
    case 401: return "401 Unauthorized";
    case 403: return "403 Forbidden";
    case 404: return "404 Not Found";
    case 405: return "405 Method Not Allowed";
    case 408: return "408 Request Timeout";
    case 409: return "409 Conflict";
    case 413: return "413 Payload Too Large";
    case 423: return "423 Locked";
    case 428: return "428 Precondition Required";   // (web console) a typed confirmation first
    case 429: return "429 Too Many Requests";
    case 503: return "503 Service Unavailable";
    default: return "500 Internal Server Error";
  }
}

void error(Response& r, int status, const char* msg) {
  r.status = status;
  r.contentType = "application/json";
  // Hand-built: msg is our own text, but escape it anyway.
  String m;
  for (const char* p = msg; *p; p++) {
    if (*p == '"' || *p == '\\') m += '\\';
    m += ((uint8_t)*p < 0x20) ? ' ' : *p;
  }
  r.body = String("{\"ok\":false,\"error\":\"") + m + "\"}";
}

bool header(httpd_req_t* req, const char* name, char* buf, size_t cap) {
  size_t n = httpd_req_get_hdr_value_len(req, name);
  if (n == 0 || n >= cap) { buf[0] = 0; return false; }
  return httpd_req_get_hdr_value_str(req, name, buf, cap) == ESP_OK;
}

// Receives exactly len bytes into dst (timeouts retried a few times).
static int recvAll(httpd_req_t* req, uint8_t* dst, size_t len) {
  size_t got = 0;
  int timeouts = 0;
  while (got < len) {
    int n = httpd_req_recv(req, (char*)dst + got, len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) {
      if (++timeouts > 3) return 408;
      continue;
    }
    if (n <= 0) return 400;
    got += (size_t)n;
  }
  return 0;
}

int readBodyRaw(httpd_req_t* req, size_t maxLen, uint8_t** out, size_t* outLen) {
  *out = nullptr;
  *outLen = 0;
  size_t len = req->content_len;
  if (len == 0) return 0;
  if (len > maxLen) return 413;
  *out = (uint8_t*)bigAlloc(len);
  if (!*out) return 503;
  int st = recvAll(req, *out, len);
  if (!st) *outLen = len;
  return st;
}

int readBody(httpd_req_t* req, String& out, size_t maxLen) {
  out = "";
  size_t len = req->content_len;
  if (len == 0) return 0;
  if (len > maxLen) return 413;
  if (!out.reserve(len)) return 413;
  char buf[512];
  size_t got = 0;
  int timeouts = 0;
  while (got < len) {
    size_t want = len - got;
    if (want > sizeof buf) want = sizeof buf;
    int n = httpd_req_recv(req, buf, want);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) {
      if (++timeouts > 3) return 408;
      continue;
    }
    if (n <= 0) return 400;
    out.concat(buf, (unsigned int)n);
    got += (size_t)n;
  }
  return 0;
}

esp_err_t send(httpd_req_t* req, Response& r) {
  httpd_resp_set_status(req, statusLine(r.status));
  httpd_resp_set_type(req, r.contentType);
  // httpd keeps these pointers until the send below: all are literals or members of r.
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
  httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
  httpd_resp_set_hdr(req, "Cache-Control", r.cacheControl);
  // (1.0.2) Say it: the whole UI then comes over this one TLS session. (1.12.1) Unless the next client's handshake
  // would not fit beside it (no PSRAM, little internal RAM): then it is closed after this answer.
  const bool lean = leanClose();
  httpd_resp_set_hdr(req, "Connection", lean ? "close" : "keep-alive");
  if (r.html) {
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       r.csp ? r.csp
                             : "default-src 'self'; style-src 'self' 'unsafe-inline'; "
                               "frame-ancestors 'none'; base-uri 'none'; form-action 'self'");
  } else {
    httpd_resp_set_hdr(req, "Content-Security-Policy", "default-src 'none'; frame-ancestors 'none'");
  }
  if (r.cookie.length()) httpd_resp_set_hdr(req, "Set-Cookie", r.cookie.c_str());
  // (1.15.6) a JSON answer is valid UTF-8 before it is signed: it carries text the gateway heard (a neighbour's Wi-Fi
  // name, a Bluetooth name), and one byte that is not UTF-8 made ZIGMon refuse the whole answer ("not JSON") and call
  // the gateway offline. Such a byte becomes '?'.
  if (!r.asset && !r.html && r.body.length() && strncmp(r.contentType, "application/json", 16) == 0) {
    const size_t bad = gw::utf8Repair(&r.body[0], r.body.length());
    static uint32_t saidAt = 0;
    if (bad && (saidAt == 0 || millis() - saidAt > 600000UL)) {
      saidAt = millis() | 1;
      LOGW("https", "an answer held %u byte(s) that are not UTF-8 (a name heard over the air?) - sent as '?'", (unsigned)bad);
    }
  }
  char sig[65];
  if (r.sign && r.nonce[0] && (r.keySet || config::paired())) {
    proto::responseSig(r.keySet ? r.key : config::deviceKey(), r.nonce, r.status, r.body.c_str(),
                       r.body.length(), sig);
    httpd_resp_set_hdr(req, "X-Gw-Sig", sig);
  }
  esp_err_t e;
  if (r.asset) {
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    e = httpd_resp_send(req, (const char*)r.asset, (ssize_t)r.assetLen);
  } else {
    e = httpd_resp_send(req, r.body.c_str(), (ssize_t)r.body.length());
  }
  if (lean) httpd_sess_trigger_close(req->handle, httpd_req_to_sockfd(req));
  return e;
}

// (1.12.1) Whether a kept-alive session would leave the next client no room for its handshake: only without PSRAM
// (with it mbedTLS takes its buffers there), when internal RAM is below GW_LEAN_KEEP_FREE or its largest block
// below GW_LEAN_KEEP_BLOCK. ZIGMon (5.90.2) keeps no connection to such a gateway; a browser reconnects per request.
bool leanClose() {
  if (havePsram()) return false;
  if (mem::tlsSessionsKept() > 0) return false;   // (1.12.2) the sessions' memory is kept: keep-alive is safe
  return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < GW_LEAN_KEEP_FREE ||
         heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < GW_LEAN_KEEP_BLOCK;
}

// ---- dispatch -----------------------------------------------------------------------------

static esp_err_t onRequest(httpd_req_t* req) {
  const char* uri = req->uri;
  if (strncmp(uri, "/zigmon/v1/", 11) == 0) return api::zigmon(req);
  if (strncmp(uri, "/api/", 5) == 0) return api::web(req);
  return api::asset(req);
}

static esp_err_t onRedirect(httpd_req_t* req) {
  // Always to our own address (never to the Host header a client sent).
  String loc = String("https://") + net::ip() + "/";   // (Ethernet) the address that carries the gateway
  httpd_resp_set_status(req, statusLine(301));
  httpd_resp_set_hdr(req, "Location", loc.c_str());
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_type(req, "text/plain");
  return httpd_resp_send(req, "Use https", HTTPD_RESP_USE_STRLEN);
}

static bool registerAll(httpd_handle_t h, esp_err_t (*fn)(httpd_req_t*), bool post) {
  httpd_uri_t get = {};
  get.uri = "/*";
  get.method = HTTP_GET;
  get.handler = fn;
  get.user_ctx = nullptr;
  if (httpd_register_uri_handler(h, &get) != ESP_OK) return false;
  if (post) {
    httpd_uri_t p = get;
    p.method = HTTP_POST;
    if (httpd_register_uri_handler(h, &p) != ESP_OK) return false;
  }
  return true;
}

static int g_sessions = 0;
int sessions() { return g_sessions; }

bool begin() {
  httpd_ssl_config_t conf = HTTPD_SSL_CONFIG_DEFAULT();
#if defined(ESP_IDF_VERSION_MAJOR) && ESP_IDF_VERSION_MAJOR >= 5
  conf.servercert = cert::certPem();
  conf.servercert_len = cert::certPemLen();
#else
  conf.cacert_pem = cert::certPem();        // IDF 4.4 name of the server certificate
  conf.cacert_len = cert::certPemLen();
#endif
  conf.prvtkey_pem = cert::keyPem();
  conf.prvtkey_len = cert::keyPemLen();
  conf.port_secure = GW_HTTPS_PORT;
  conf.transport_mode = HTTPD_SSL_TRANSPORT_SECURE;
  conf.httpd.uri_match_fn = httpd_uri_match_wildcard;
  conf.httpd.stack_size = GW_HTTPD_STACK;
  // (1.12.2) No PSRAM: as many sessions as have their record buffers kept (core_memdiag.cpp); one more
  // connection closes the least recently used idle one (lru_purge) and takes its buffers.
  const int kept = mem::tlsSessionsKept();
  // (1.16.2) with PSRAM (mbedTLS's buffers there) two more: ZIGMon keeps one connection for its calls and one for its
  // long poll; with three, the browser had one left - ZIGMon closed its own quickly, and each press then waited for a
  // new TLS handshake
  const int sessions = kept > 0 ? kept : (havePsram() ? GW_HTTPD_MAX_SOCKETS_PSRAM : GW_HTTPD_MAX_SOCKETS);
  conf.httpd.max_open_sockets = sessions;
  g_sessions = sessions;
  conf.httpd.backlog_conn = 8;
  conf.httpd.max_uri_handlers = 4;
  conf.httpd.max_resp_headers = 16;
  conf.httpd.lru_purge_enable = true;      // a browser's idle keep-alives make room
  conf.httpd.recv_wait_timeout = 10;
  conf.httpd.send_wait_timeout = 10;
  conf.httpd.ctrl_port = 32768;
  mem::log("https", "before the HTTPS server");
  esp_err_t e = httpd_ssl_start(&g_https, &conf);
  if (e != ESP_OK) {
    LOGE("https", "server start failed: %s", esp_err_to_name(e));
    return false;
  }
  registerAll(g_https, onRequest, true);
  LOGI("https", "listening on :%d (at most %d sessions)", GW_HTTPS_PORT, sessions);
  applyRedirect();
  return true;
}

void applyRedirect() {
  bool want = config::net().httpRedirect;
  if (want && !g_http) {
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.server_port = GW_HTTP_REDIRECT_PORT;
    hc.ctrl_port = 32769;                    // must differ from the HTTPS server's
    hc.uri_match_fn = httpd_uri_match_wildcard;
    hc.max_open_sockets = 2;
    hc.max_uri_handlers = 2;
    hc.stack_size = 4096;
    hc.lru_purge_enable = true;
    if (httpd_start(&g_http, &hc) == ESP_OK) {
      registerAll(g_http, onRedirect, false);
      LOGI("http", "redirect :%d -> https", GW_HTTP_REDIRECT_PORT);
    } else {
      g_http = nullptr;
      LOGW("http", "redirect server on :80 not started");
    }
  } else if (!want && g_http) {
    httpd_stop(g_http);   // its task and its 4 KB stack go away
    g_http = nullptr;
    LOGI("http", "redirect on :%d off", GW_HTTP_REDIRECT_PORT);
  }
}

bool redirectRunning() { return g_http != nullptr; }

void dropSessions() {
  if (!g_https) return;
  size_t n = GW_HTTPD_MAX_SOCKETS + 2;
  int fds[GW_HTTPD_MAX_SOCKETS + 2];
  if (httpd_get_client_list(g_https, &n, fds) != ESP_OK) return;
  for (size_t i = 0; i < n; i++) httpd_sess_trigger_close(g_https, fds[i]);
  LOGW("https", "closed %u web session(s) to free memory for TLS", (unsigned)n);
}

}  // namespace https
}  // namespace gw
