// (Pico) ESP-IDF's HTTP server and its HTTPS variant, as the firmware uses them (core_https.cpp, core_events.cpp), on
// the Pico 2 W: the Raspberry Pi build's esp32/linux/src/httpd.cpp over zgw_sockets (lwIP) and FreeRTOS tasks. A
// listening socket, a thread per connection (at most max_open_sockets; one more closes the least recently used
// idle one when lru_purge_enable is set), HTTP/1.1 keep-alive, Content-Length bodies, chunked responses, Mbed TLS for
// the secure server, and the async handler hand-off the long poll uses (the connection waits until it completes).
#include <Arduino.h>
#include <esp_http_server.h>
#include <esp_https_server.h>
#include <esp_heap_caps.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include <strings.h>

#include "zgw_pico.h"
#include "zgw_sockets.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "zgw_thread.h"

namespace {

struct HServer;

struct Conn {
  HServer* srv = nullptr;
  int fd = -1;
  bool tls = false;
  mbedtls_ssl_context ssl;
  bool sslInit = false;
  std::string in;          // bytes read but not used yet
  unsigned long lastUse = 0;
  bool busy = false;       // a request is being handled
  std::atomic<bool> closeReq{false};
  // async hand-off
  zstd::mutex mx;
  zstd::condition_variable cv;
  bool asyncPending = false;
};

struct Handler {
  std::string uri;
  int method;
  esp_err_t (*fn)(httpd_req_t*);
  void* ctx;
};

struct HServer {
  httpd_config_t cfg;
  bool secure = false;
  int lfd = -1;
  std::atomic<bool> stop{false};
  zstd::thread acceptTh;
  std::vector<Handler> handlers;
  zstd::mutex mx;
  std::list<std::shared_ptr<Conn>> conns;
  // TLS
  mbedtls_ssl_config conf;
  mbedtls_x509_crt cert;
  mbedtls_pk_context key;
  mbedtls_entropy_context ent;
  mbedtls_ctr_drbg_context drbg;
};

struct ReqCtx {
  std::shared_ptr<Conn> conn;
  std::vector<std::pair<std::string, std::string>> hdrs;
  std::string query;
  size_t bodyLeft = 0;
  std::string status = "200 OK", type = "text/html";
  std::vector<std::pair<std::string, std::string>> respHdrs;
  bool headersSent = false, chunked = false, done = false;
  bool clientClose = false;
};

ReqCtx* ctxOf(httpd_req_t* r) { return (ReqCtx*)r->aux; }

// ---- raw I/O on a connection ---------------------------------------------------------------------------------------
ssize_t connRead(Conn& c, uint8_t* b, size_t n, int timeoutMs) {
  if (c.tls && mbedtls_ssl_get_bytes_avail(&c.ssl) == 0) {
    struct pollfd p = {c.fd, POLLIN, 0};
    int pr = poll(&p, 1, timeoutMs);
    if (pr == 0) return HTTPD_SOCK_ERR_TIMEOUT;
    if (pr < 0) return HTTPD_SOCK_ERR_FAIL;
  }
  if (c.tls) {
    for (;;) {
      int r = mbedtls_ssl_read(&c.ssl, b, n);
      if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {
        struct pollfd p = {c.fd, POLLIN, 0};
        if (poll(&p, 1, timeoutMs) <= 0) return HTTPD_SOCK_ERR_TIMEOUT;
        continue;
      }
      if (r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
      return r > 0 ? r : (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ? 0 : HTTPD_SOCK_ERR_FAIL);
    }
  }
  struct pollfd p = {c.fd, POLLIN, 0};
  int pr = poll(&p, 1, timeoutMs);
  if (pr == 0) return HTTPD_SOCK_ERR_TIMEOUT;
  if (pr < 0) return HTTPD_SOCK_ERR_FAIL;
  ssize_t r = recv(c.fd, b, n, 0);
  return r < 0 ? HTTPD_SOCK_ERR_FAIL : r;
}
bool connWrite(Conn& c, const void* data, size_t n) {
  const uint8_t* b = (const uint8_t*)data;
  size_t off = 0;
  while (off < n) {
    if (c.tls) {
      int w = mbedtls_ssl_write(&c.ssl, b + off, n - off);
      if (w == MBEDTLS_ERR_SSL_WANT_WRITE || w == MBEDTLS_ERR_SSL_WANT_READ) {
        struct pollfd p = {c.fd, POLLOUT, 0};
        if (poll(&p, 1, 10000) <= 0) return false;
        continue;
      }
      if (w <= 0) return false;
      off += (size_t)w;
    } else {
      ssize_t w = send(c.fd, b + off, n - off, MSG_NOSIGNAL);
      if (w <= 0) return false;
      off += (size_t)w;
    }
  }
  return true;
}
bool connWrite(Conn& c, const std::string& s) { return connWrite(c, s.data(), s.size()); }

int tlsSend(void* ctx, const unsigned char* b, size_t n) {
  ssize_t w = send(*(int*)ctx, b, n, MSG_NOSIGNAL);
  if (w < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
  return (int)w;
}
int tlsRecv(void* ctx, unsigned char* b, size_t n) {
  ssize_t r = recv(*(int*)ctx, b, n, MSG_DONTWAIT);
  if (r < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
  return (int)r;
}

// a line (CRLF) from the connection, from what was read already first
bool readLine(Conn& c, std::string* line, int timeoutMs) {
  for (;;) {
    size_t p = c.in.find('\n');
    if (p != std::string::npos) {
      *line = c.in.substr(0, p);
      if (!line->empty() && line->back() == '\r') line->pop_back();
      c.in.erase(0, p + 1);
      return true;
    }
    if (c.in.size() > 16384) return false;
    uint8_t b[2048];
    ssize_t r = connRead(c, b, sizeof b, timeoutMs);
    if (r <= 0) return false;
    c.in.append((const char*)b, (size_t)r);
  }
}

const char* methodName(int m) {
  switch (m) {
    case HTTP_GET: return "GET";
    case HTTP_POST: return "POST";
    case HTTP_PUT: return "PUT";
    case HTTP_DELETE: return "DELETE";
    case HTTP_HEAD: return "HEAD";
    default: return "?";
  }
}
int methodOf(const std::string& s) {
  if (s == "GET") return HTTP_GET;
  if (s == "POST") return HTTP_POST;
  if (s == "PUT") return HTTP_PUT;
  if (s == "DELETE") return HTTP_DELETE;
  if (s == "HEAD") return HTTP_HEAD;
  return -1;
}

void sendHeaders(ReqCtx* x, long len) {
  std::string h = "HTTP/1.1 " + x->status + "\r\nContent-Type: " + x->type + "\r\n";
  bool closeHdr = false;
  for (auto& kv : x->respHdrs) {
    h += kv.first + ": " + kv.second + "\r\n";
    if (!strcasecmp(kv.first.c_str(), "Connection") && !strcasecmp(kv.second.c_str(), "close")) closeHdr = true;
  }
  if (len >= 0) h += "Content-Length: " + std::to_string(len) + "\r\n";
  else h += "Transfer-Encoding: chunked\r\n";
  if (x->clientClose && !closeHdr) h += "Connection: close\r\n";
  h += "\r\n";
  if (closeHdr) x->conn->closeReq = true;
  connWrite(*x->conn, h);
  x->headersSent = true;
}

}  // namespace
volatile uint32_t g_gwPicoHttpsStackLow = 0xffffffffu;   // the least an HTTPS connection's task left of its stack (`mem`)
namespace {
void handleConn(std::shared_ptr<Conn> c) {
  struct StackLow {
    bool tls;
    ~StackLow() {
      uint32_t w = (uint32_t)zgwStackHighWater(nullptr);   // bytes
      if (tls && w < g_gwPicoHttpsStackLow) g_gwPicoHttpsStackLow = w;
    }
  } stackLow{c->tls};
  HServer* s = c->srv;
  int timeoutMs = (s->cfg.recv_wait_timeout ? s->cfg.recv_wait_timeout : 5) * 1000;
  if (c->tls) {
    mbedtls_ssl_init(&c->ssl);
    c->sslInit = true;
    if (mbedtls_ssl_setup(&c->ssl, &s->conf) != 0) goto out;
    mbedtls_ssl_set_bio(&c->ssl, &c->fd, tlsSend, tlsRecv, nullptr);
    for (;;) {
      int rc = mbedtls_ssl_handshake(&c->ssl);
      if (rc == 0) break;
      if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) goto out;
      struct pollfd p = {c->fd, (short)(rc == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT), 0};
      if (poll(&p, 1, 10000) <= 0) goto out;
    }
  }
  while (!s->stop && !c->closeReq) {
    std::string line;
    c->busy = false;
    // keep-alive: wait for the next request up to 60 s (the firmware's own idle policy closes earlier when it asks)
    if (!readLine(*c, &line, 60000)) break;
    if (line.empty()) continue;
    c->busy = true;
    c->lastUse = millis();
    char m[16], u[HTTPD_MAX_URI_LEN + 64], ver[16];
    if (sscanf(line.c_str(), "%15s %575s %15s", m, u, ver) != 3) break;
    ReqCtx x;
    x.conn = c;
    std::string hl;
    bool bad = false;
    size_t hdrBytes = 0;
    while (readLine(*c, &hl, timeoutMs)) {
      if (hl.empty()) break;
      hdrBytes += hl.size();
      if (hdrBytes > 16384) { bad = true; break; }
      size_t p = hl.find(':');
      if (p == std::string::npos) continue;
      std::string k = hl.substr(0, p), v = hl.substr(p + 1);
      while (!v.empty() && (v[0] == ' ' || v[0] == '\t')) v.erase(0, 1);
      x.hdrs.emplace_back(k, v);
    }
    if (bad) break;
    std::string uri = u;
    if (uri.size() > HTTPD_MAX_URI_LEN) {
      connWrite(*c, std::string("HTTP/1.1 414 URI Too Long\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"));
      break;
    }
    size_t q = uri.find('?');
    if (q != std::string::npos) x.query = uri.substr(q + 1);
    for (auto& kv : x.hdrs) {
      if (!strcasecmp(kv.first.c_str(), "Content-Length")) x.bodyLeft = (size_t)strtoull(kv.second.c_str(), nullptr, 10);
      if (!strcasecmp(kv.first.c_str(), "Connection") && !strcasecmp(kv.second.c_str(), "close")) x.clientClose = true;
    }
    if (!strcmp(ver, "HTTP/1.0")) x.clientClose = true;
    int method = methodOf(m);
    const Handler* h = nullptr;
    std::string path = q == std::string::npos ? uri : uri.substr(0, q);
    for (auto& hd : s->handlers) {
      if (hd.method != method) continue;
      bool match = s->cfg.uri_match_fn ? s->cfg.uri_match_fn(hd.uri.c_str(), uri.c_str(), path.size()) : hd.uri == path;
      if (match) { h = &hd; break; }
    }
    if (!h) {
      connWrite(*c, std::string("HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"));
      break;
    }
    httpd_req_t* req = (httpd_req_t*)calloc(1, sizeof(httpd_req_t));
    if (!req) {   // out of memory: the connection ends, the gateway does not (a null request was written to)
      connWrite(*c, std::string("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"));
      break;
    }
    req->handle = s;
    req->method = method;
    memcpy((char*)req->uri, uri.c_str(), uri.size() + 1);
    req->content_len = x.bodyLeft;
    req->aux = &x;
    req->user_ctx = h->ctx;
    esp_err_t e = h->fn(req);
    // the long poll: another task answers on this connection; wait until it says it is done
    {
      std::unique_lock<zstd::mutex> g(c->mx);
      c->cv.wait(g, [&] { return !c->asyncPending; });
    }
    free(req);
    if (e != ESP_OK) break;
    if (!x.headersSent) { x.status = "500 Internal HServer Error"; sendHeaders(&x, 0); }
    else if (x.chunked && !x.done) connWrite(*c, std::string("0\r\n\r\n"));
    // the body the handler did not read
    while (x.bodyLeft) {
      size_t take = std::min(x.bodyLeft, c->in.size());
      c->in.erase(0, take);
      x.bodyLeft -= take;
      if (!x.bodyLeft) break;
      uint8_t b[4096];
      ssize_t r = connRead(*c, b, std::min(sizeof b, x.bodyLeft), timeoutMs);
      if (r <= 0) { c->closeReq = true; break; }
      c->in.append((const char*)b, (size_t)r);
    }
    c->lastUse = millis();
    if (x.clientClose) break;
  }
out:
  if (c->sslInit) {
    if (c->tls) mbedtls_ssl_close_notify(&c->ssl);
    mbedtls_ssl_free(&c->ssl);
  }
  {
    std::lock_guard<zstd::mutex> g(s->mx);
    s->conns.remove(c);
  }
  shutdown(c->fd, SHUT_RDWR);
  close(c->fd);
}

void acceptLoop(HServer* s) {
  while (!s->stop) {
    struct pollfd p = {s->lfd, POLLIN, 0};
    if (poll(&p, 1, 500) <= 0) continue;
    int fd = accept(s->lfd, nullptr, nullptr);
    if (fd < 0) continue;
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    // (Pico) a connection takes its thread's stack and, with TLS, about 30 KB more (context, outgoing records, the
    // handshake's numbers): without that room it is refused here (the browser asks again) - out of memory, the gateway
    // stopped a while after a page opened several connections at once
    const uint32_t stack = (s->cfg.stack_size ? (uint32_t)s->cfg.stack_size : 4096u) + (s->secure ? 2048u : 6144u);   // HTTPS: 8 KB of 16 were never used
    const size_t need = stack + (s->secure ? 32768u : 4096u) + 24576u;   // and a reserve for the rest of the gateway
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < need || heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < stack + 4096u) {
      close(fd);
      continue;
    }
    auto c = std::make_shared<Conn>();
    c->srv = s;
    c->fd = fd;
    c->tls = s->secure;
    c->lastUse = millis();
    {
      std::lock_guard<zstd::mutex> g(s->mx);
      unsigned maxs = s->cfg.max_open_sockets ? s->cfg.max_open_sockets : 7;
      if (s->conns.size() >= maxs) {
        std::shared_ptr<Conn> lru;
        if (s->cfg.lru_purge_enable)
          for (auto& o : s->conns)
            if (!o->busy && !o->asyncPending && (!lru || o->lastUse < lru->lastUse)) lru = o;
        if (lru) {
          lru->closeReq = true;
          shutdown(lru->fd, SHUT_RDWR);
        } else {
          close(fd);
          continue;
        }
      }
      s->conns.push_back(c);
    }
    // the handler runs on this task: the firmware's HTTPS stack size plus this layer's own buffers
    zstd::thread th([c] { handleConn(c); }, stack, s->secure ? "httpsc" : "httpc", 2);
    if (!th.joinable()) {   // no room for its task: not left in the list with its socket open
      {
        std::lock_guard<zstd::mutex> g(s->mx);
        s->conns.remove(c);
      }
      close(fd);
      continue;
    }
    th.detach();
  }
}

esp_err_t startServer(HServer* s, uint16_t port) {
  s->lfd = socket(AF_INET, SOCK_STREAM, 0);
  if (s->lfd < 0) return ESP_FAIL;
  int one = 1;
  setsockopt(s->lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = 0;
  int rc = bind(s->lfd, (struct sockaddr*)&a, sizeof a);
  if (rc != 0 || listen(s->lfd, s->cfg.backlog_conn ? s->cfg.backlog_conn : 8) != 0) {
    close(s->lfd);
    s->lfd = -1;
    return ESP_FAIL;
  }
  s->acceptTh = zstd::thread([s] { acceptLoop(s); }, 3072, s->secure ? "httpsl" : "httpl", 2);
  return ESP_OK;
}

}  // namespace

httpd_config_t httpd_default_config_stub(void) {
  httpd_config_t c;
  memset(&c, 0, sizeof c);
  c.task_priority = 5;
  c.stack_size = 4096;
  c.core_id = 0x7fffffff;
  c.server_port = 80;
  c.ctrl_port = 32768;
  c.max_open_sockets = 7;
  c.max_uri_handlers = 8;
  c.max_resp_headers = 8;
  c.backlog_conn = 5;
  c.recv_wait_timeout = 5;
  c.send_wait_timeout = 5;
  return c;
}
httpd_ssl_config_t httpd_ssl_config_default_stub(void) {
  httpd_ssl_config_t c;
  memset(&c, 0, sizeof c);
  c.httpd = httpd_default_config_stub();
  c.httpd.server_port = 0;
  c.httpd.ctrl_port = 32768;
  c.httpd.max_open_sockets = 4;
  c.transport_mode = HTTPD_SSL_TRANSPORT_SECURE;
  c.port_secure = 443;
  c.port_insecure = 80;
  return c;
}

esp_err_t httpd_start(httpd_handle_t* handle, const httpd_config_t* config) {
  auto* s = new HServer();
  s->cfg = *config;
  int port = config->server_port;
  if (port <= 0 || startServer(s, (uint16_t)port) != ESP_OK) { delete s; return ESP_FAIL; }
  *handle = s;
  return ESP_OK;
}

esp_err_t httpd_ssl_start(httpd_handle_t* handle, httpd_ssl_config_t* config) {
  auto* s = new HServer();
  s->cfg = config->httpd;
  s->secure = true;
  mbedtls_ssl_config_init(&s->conf);
  mbedtls_x509_crt_init(&s->cert);
  mbedtls_pk_init(&s->key);
  mbedtls_entropy_init(&s->ent);
  mbedtls_ctr_drbg_init(&s->drbg);
  const uint8_t* crt = config->servercert ? config->servercert : config->cacert_pem;
  size_t crtLen = config->servercert ? config->servercert_len : config->cacert_len;
  if (mbedtls_ctr_drbg_seed(&s->drbg, mbedtls_entropy_func, &s->ent, (const unsigned char*)"zgw-s", 5) != 0 ||
      mbedtls_x509_crt_parse(&s->cert, crt, crtLen) != 0 ||
      mbedtls_pk_parse_key(&s->key, config->prvtkey_pem, config->prvtkey_len, nullptr, 0, mbedtls_ctr_drbg_random, &s->drbg) != 0 ||
      mbedtls_ssl_config_defaults(&s->conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0 ||
      mbedtls_ssl_conf_own_cert(&s->conf, &s->cert, &s->key) != 0) {
    delete s;
    return ESP_FAIL;
  }
  mbedtls_ssl_conf_rng(&s->conf, mbedtls_ctr_drbg_random, &s->drbg);
  int port = config->port_secure;
  if (startServer(s, (uint16_t)port) != ESP_OK) { delete s; return ESP_FAIL; }
  *handle = s;
  return ESP_OK;
}

esp_err_t httpd_stop(httpd_handle_t handle) {
  auto* s = (HServer*)handle;
  if (!s) return ESP_ERR_INVALID_ARG;
  s->stop = true;
  if (s->acceptTh.joinable()) s->acceptTh.join();
  close(s->lfd);
  {
    std::lock_guard<zstd::mutex> g(s->mx);
    for (auto& c : s->conns) { c->closeReq = true; shutdown(c->fd, SHUT_RDWR); }
  }
  for (int i = 0; i < 100; i++) {   // the connection threads hold the server: let them end first
    {
      std::lock_guard<zstd::mutex> g(s->mx);
      if (s->conns.empty()) break;
    }
    zstd::sleep_ms(20);
  }
  // (the TLS context is not freed: a server is stopped only for the :80 redirect, which has none)
  return ESP_OK;
}

esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t* u) {
  auto* s = (HServer*)handle;
  if (!s || !u || !u->uri) return ESP_ERR_INVALID_ARG;
  s->handlers.push_back({u->uri, (int)u->method, u->handler, u->user_ctx});
  return ESP_OK;
}

bool httpd_uri_match_wildcard(const char* tpl, const char* uri, size_t upto) {
  size_t tl = strlen(tpl);
  size_t ul = upto ? upto : strlen(uri);
  if (tl && tpl[tl - 1] == '*') {
    size_t pre = tl - 1;
    if (pre && tpl[pre - 1] == '/' && ul == pre - 1 && !strncmp(tpl, uri, pre - 1)) return true;   // "/a/*" matches "/a"
    return ul >= pre && !strncmp(tpl, uri, pre);
  }
  return tl == ul && !strncmp(tpl, uri, ul);
}

esp_err_t httpd_get_client_list(httpd_handle_t handle, size_t* n, int* fds) {
  auto* s = (HServer*)handle;
  if (!s || !n) return ESP_ERR_INVALID_ARG;
  std::lock_guard<zstd::mutex> g(s->mx);
  size_t k = 0;
  for (auto& c : s->conns) {
    if (k >= *n) break;
    fds[k++] = c->fd;
  }
  *n = k;
  return ESP_OK;
}

esp_err_t httpd_sess_trigger_close(httpd_handle_t handle, int fd) {
  auto* s = (HServer*)handle;
  if (!s) return ESP_ERR_INVALID_ARG;
  std::lock_guard<zstd::mutex> g(s->mx);
  for (auto& c : s->conns)
    if (c->fd == fd) {
      c->closeReq = true;
      if (!c->busy) shutdown(fd, SHUT_RDWR);   // idle: wake its thread; busy: it ends after this answer
      return ESP_OK;
    }
  return ESP_ERR_NOT_FOUND;
}

int httpd_req_to_sockfd(httpd_req_t* r) { return r && ctxOf(r) ? ctxOf(r)->conn->fd : -1; }

size_t httpd_req_get_hdr_value_len(httpd_req_t* r, const char* field) {
  for (auto& kv : ctxOf(r)->hdrs)
    if (!strcasecmp(kv.first.c_str(), field)) return kv.second.size();
  return 0;
}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t* r, const char* field, char* val, size_t cap) {
  for (auto& kv : ctxOf(r)->hdrs)
    if (!strcasecmp(kv.first.c_str(), field)) {
      if (!cap) return ESP_ERR_INVALID_SIZE;
      snprintf(val, cap, "%s", kv.second.c_str());
      return kv.second.size() < cap ? ESP_OK : ESP_ERR_INVALID_SIZE;
    }
  return ESP_ERR_NOT_FOUND;
}
esp_err_t httpd_req_get_url_query_str(httpd_req_t* r, char* buf, size_t cap) {
  auto* x = ctxOf(r);
  if (x->query.empty()) return ESP_ERR_NOT_FOUND;
  if (!cap) return ESP_ERR_INVALID_SIZE;
  snprintf(buf, cap, "%s", x->query.c_str());
  return x->query.size() < cap ? ESP_OK : ESP_ERR_INVALID_SIZE;
}
esp_err_t httpd_query_key_value(const char* qry, const char* key, char* val, size_t cap) {
  if (!qry || !key || !val || !cap) return ESP_ERR_INVALID_ARG;
  size_t kl = strlen(key);
  const char* p = qry;
  while (p && *p) {
    const char* amp = strchr(p, '&');
    const char* end = amp ? amp : p + strlen(p);
    const char* eq = (const char*)memchr(p, '=', (size_t)(end - p));
    const char* kEnd = eq ? eq : end;
    if ((size_t)(kEnd - p) == kl && !strncmp(p, key, kl)) {
      const char* v = eq ? eq + 1 : end;
      size_t vl = (size_t)(end - v);
      size_t copy = vl < cap - 1 ? vl : cap - 1;
      memcpy(val, v, copy);
      val[copy] = 0;
      return vl < cap ? ESP_OK : ESP_ERR_INVALID_SIZE;   // ESP-IDF: truncated values say so
    }
    p = amp ? amp + 1 : nullptr;
  }
  return ESP_ERR_NOT_FOUND;
}
int httpd_req_recv(httpd_req_t* r, char* buf, size_t len) {
  auto* x = ctxOf(r);
  if (!x->bodyLeft) return 0;
  if (len > x->bodyLeft) len = x->bodyLeft;
  Conn& c = *x->conn;
  if (!c.in.empty()) {
    size_t n = std::min(len, c.in.size());
    memcpy(buf, c.in.data(), n);
    c.in.erase(0, n);
    x->bodyLeft -= n;
    return (int)n;
  }
  int tmo = (c.srv->cfg.recv_wait_timeout ? c.srv->cfg.recv_wait_timeout : 5) * 1000;
  ssize_t n = connRead(c, (uint8_t*)buf, len, tmo);
  if (n == HTTPD_SOCK_ERR_TIMEOUT) return HTTPD_SOCK_ERR_TIMEOUT;
  if (n <= 0) return HTTPD_SOCK_ERR_FAIL;
  x->bodyLeft -= (size_t)n;
  return (int)n;
}
esp_err_t httpd_resp_set_status(httpd_req_t* r, const char* status) { ctxOf(r)->status = status; return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t* r, const char* type) { ctxOf(r)->type = type; return ESP_OK; }
esp_err_t httpd_resp_set_hdr(httpd_req_t* r, const char* field, const char* value) {
  ctxOf(r)->respHdrs.emplace_back(field, value);
  return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t* r, const char* buf, ssize_t len) {
  auto* x = ctxOf(r);
  if (x->headersSent) return ESP_ERR_INVALID_STATE;
  if (len == HTTPD_RESP_USE_STRLEN) len = buf ? (ssize_t)strlen(buf) : 0;
  sendHeaders(x, (long)len);
  if (len > 0 && r->method != HTTP_HEAD && !connWrite(*x->conn, buf, (size_t)len)) return ESP_FAIL;
  x->done = true;
  return ESP_OK;
}
esp_err_t httpd_resp_send_chunk(httpd_req_t* r, const char* buf, ssize_t len) {
  auto* x = ctxOf(r);
  if (len == HTTPD_RESP_USE_STRLEN) len = buf ? (ssize_t)strlen(buf) : 0;
  if (!x->headersSent) { x->chunked = true; sendHeaders(x, -1); }
  if (!x->chunked) return ESP_ERR_INVALID_STATE;
  char sz[24];
  snprintf(sz, sizeof sz, "%x\r\n", (unsigned)(len > 0 ? len : 0));
  if (len <= 0 || !buf) { x->done = true; return connWrite(*x->conn, std::string("0\r\n\r\n")) ? ESP_OK : ESP_FAIL; }
  if (!connWrite(*x->conn, sz, strlen(sz)) || !connWrite(*x->conn, buf, (size_t)len) || !connWrite(*x->conn, "\r\n", 2)) return ESP_FAIL;
  return ESP_OK;
}
esp_err_t httpd_req_async_handler_begin(httpd_req_t* r, httpd_req_t** out) {
  auto* x = ctxOf(r);
  auto* copy = (httpd_req_t*)calloc(1, sizeof(httpd_req_t));
  if (!copy) return ESP_ERR_NO_MEM;   // the handler answers at once instead (the long poll's own fallback)
  memcpy(copy, r, sizeof *r);
  // the request's state lives on the connection thread's stack, which waits for complete(): it outlives the copy
  {
    std::lock_guard<zstd::mutex> g(x->conn->mx);
    x->conn->asyncPending = true;
  }
  *out = copy;
  return ESP_OK;
}
esp_err_t httpd_req_async_handler_complete(httpd_req_t* r) {
  auto* x = ctxOf(r);
  auto conn = x->conn;
  free(r);
  {
    std::lock_guard<zstd::mutex> g(conn->mx);
    conn->asyncPending = false;
  }
  conn->cv.notify_all();
  return ESP_OK;
}
