// (Pico) WiFiClient, WiFiClientSecure (zgw_client.h) and esp_http_client on zgw_sockets and Mbed TLS: the Raspberry Pi
// build's esp32/linux/src/client.cpp, with the bundled root certificates (zgw_ca_roots.h) instead of the system's.
#include <Arduino.h>
#include <esp_http_client.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>

#include <errno.h>
#include <strings.h>
#include <cstring>
#include <map>
#include <string>

#include "zgw_ca_roots.h"
#include "zgw_client.h"
#include "zgw_sockets.h"
#include "zgw_thread.h"

#define MBEDTLS_ERR_NET_SEND_FAILED -0x004E
#define MBEDTLS_ERR_NET_RECV_FAILED -0x004C
#define WiFiClient ZgwWiFiClient
#define WiFiClientSecure ZgwWiFiClientSecure

namespace {

bool ciFind(const char* h, const char* n) {
  size_t nl = strlen(n);
  for (; *h; h++)
    if (!strncasecmp(h, n, nl)) return true;
  return false;
}

int tcpConnect(const char* host, uint16_t port, int timeoutMs) {
  struct addrinfo hints, *res = nullptr;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  char ps[8];
  snprintf(ps, sizeof ps, "%u", port);
  if (getaddrinfo(host, ps, &hints, &res) != 0) return -1;
  int fd = -1;
  for (auto* a = res; a; a = a->ai_next) {
    fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (fd < 0) continue;
    int fl = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int rc = connect(fd, a->ai_addr, a->ai_addrlen);
    if (rc != 0 && errno == EINPROGRESS) {
      struct pollfd p = {fd, POLLOUT, 0};
      int err = 0;
      socklen_t el = sizeof err;
      if (poll(&p, 1, timeoutMs > 0 ? timeoutMs : 10000) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && !err) rc = 0;
    }
    if (rc == 0) {
      fcntl(fd, F_SETFL, fl);
      int one = 1;
      setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
      break;
    }
    close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  return fd;
}

void setTimeouts(int fd, unsigned long ms) {
  struct timeval tv;
  tv.tv_sec = (time_t)(ms / 1000);
  tv.tv_usec = (suseconds_t)((ms % 1000) * 1000);
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

}  // namespace

// ---- WiFiClient ----------------------------------------------------------------------------------------------------
struct ClientState {
  int fd = -1;
  int peek = -1;
  unsigned long timeout = 5000;
  // TLS
  bool tls = false, insecure = false;
  std::string pin;   // a SHA-256 fingerprint the peer's certificate must have (hex), "" = the CA store
  mbedtls_ssl_context ssl;
  mbedtls_ssl_config conf;
  mbedtls_x509_crt ca;
  mbedtls_ctr_drbg_context drbg;
  mbedtls_entropy_context ent;
  bool tlsUp = false;
  bool handshaken = false;   // (1.15.0) the handshake done: verify() checks the peer now
};
// (1.15.0) one map for every client of every thread (the announce, audio, GitHub, tests, cloud calls run at once): its
// lookups and changes under a lock. A client's own state is used by the one thread that owns the client; its address
// stays put once made, so it is used outside the lock.
static std::map<const WiFiClient*, ClientState*> g_cs;
static zstd::mutex g_csMu;
static ClientState& cs(const WiFiClient* c) {
  std::lock_guard<zstd::mutex> g(g_csMu);
  auto& p = g_cs[c];
  if (!p) p = new ClientState();
  return *p;
}

WiFiClient::WiFiClient() { (void)cs(this); }
WiFiClient::~WiFiClient() {
  stop();
  ClientState* gone = nullptr;
  {
    std::lock_guard<zstd::mutex> g(g_csMu);
    auto it = g_cs.find(this);
    if (it != g_cs.end()) { gone = it->second; g_cs.erase(it); }
  }
  delete gone;
}
int WiFiClient::connect(const char* host, uint16_t port, int32_t timeout_ms) {
  stop();
  auto& s = cs(this);
  s.fd = tcpConnect(host, port, timeout_ms);
  if (s.fd < 0) return 0;
  setTimeouts(s.fd, s.timeout);
  return 1;
}
static ssize_t rawRead(ClientState& s, uint8_t* b, size_t n) {
  if (s.tls) {
    int r = mbedtls_ssl_read(&s.ssl, b, n);
    if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_TIMEOUT) return -2;
    return r;   // 0 or <0: closed / error
  }
  ssize_t r = recv(s.fd, b, n, 0);
  if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return -2;
  return r;
}
static ssize_t rawWrite(ClientState& s, const uint8_t* b, size_t n) {
  size_t off = 0;
  while (off < n) {
    ssize_t w = s.tls ? mbedtls_ssl_write(&s.ssl, b + off, n - off) : send(s.fd, b + off, n - off, MSG_NOSIGNAL);
    if (w <= 0) return off ? (ssize_t)off : -1;
    off += (size_t)w;
  }
  return (ssize_t)off;
}
size_t WiFiClient::write(uint8_t c) { return write(&c, 1); }
size_t WiFiClient::write(const uint8_t* b, size_t n) {
  auto& s = cs(this);
  if (s.fd < 0) return 0;
  ssize_t w = rawWrite(s, b, n);
  return w < 0 ? 0 : (size_t)w;
}
int WiFiClient::available() {
  auto& s = cs(this);
  if (s.fd < 0) return 0;
  if (s.peek >= 0) return 1;
  if (s.tls && mbedtls_ssl_get_bytes_avail(&s.ssl) > 0) return (int)mbedtls_ssl_get_bytes_avail(&s.ssl);
  struct pollfd p = {s.fd, POLLIN, 0};
  if (poll(&p, 1, 0) != 1) return 0;
  if (s.tls) {   // a TLS record may hold no application data: try to read one byte
    uint8_t c;
    ssize_t r = rawRead(s, &c, 1);
    if (r == 1) { s.peek = c; return 1; }
    return 0;
  }
  return 1;   // something is there (lwIP keeps no count to ask)
}
int WiFiClient::read() {
  uint8_t c;
  return read(&c, 1) == 1 ? c : -1;
}
int WiFiClient::read(uint8_t* b, size_t n) {
  auto& s = cs(this);
  if (s.fd < 0 || !n) return -1;
  if (s.peek >= 0) { b[0] = (uint8_t)s.peek; s.peek = -1; return 1; }
  ssize_t r = rawRead(s, b, n);
  if (r == -2) return -1;
  if (r <= 0) { stop(); return -1; }
  return (int)r;
}
int WiFiClient::peek() {
  auto& s = cs(this);
  if (s.peek < 0 && available()) { uint8_t c; if (read(&c, 1) == 1) s.peek = c; }
  return s.peek;
}
void WiFiClient::stop() {
  auto& s = cs(this);
  if (s.tlsUp) {
    mbedtls_ssl_close_notify(&s.ssl);
    mbedtls_ssl_free(&s.ssl);
    mbedtls_ssl_config_free(&s.conf);
    mbedtls_x509_crt_free(&s.ca);
    mbedtls_ctr_drbg_free(&s.drbg);
    mbedtls_entropy_free(&s.ent);
    s.tlsUp = false;
  }
  s.handshaken = false;
  if (s.fd >= 0) { close(s.fd); s.fd = -1; }
  s.peek = -1;
}
uint8_t WiFiClient::connected() {
  auto& s = cs(this);
  if (s.fd < 0) return 0;
  struct pollfd p = {s.fd, POLLIN, 0};
  if (poll(&p, 1, 0) == 1 && !s.tls && s.peek < 0) {
    char c;
    ssize_t r = recv(s.fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
    if (r == 0) return 0;
  }
  return 1;
}
void WiFiClient::setTimeout(unsigned long ms) {
  auto& s = cs(this);
  s.timeout = ms;
  _timeout = ms;
  if (s.fd >= 0) setTimeouts(s.fd, ms);
}

// ---- WiFiClientSecure ----------------------------------------------------------------------------------------------
WiFiClientSecure::WiFiClientSecure() { cs(this).tls = true; }
WiFiClientSecure::~WiFiClientSecure() {}
void WiFiClientSecure::setInsecure() { cs(this).insecure = true; }
void WiFiClientSecure::setHandshakeTimeout(unsigned long) {}
int WiFiClient::fd() const { auto it = g_cs.find(this); return it == g_cs.end() ? -1 : it->second->fd; }
static int netSend(void* ctx, const unsigned char* b, size_t n) {
  ssize_t w = send(*(int*)ctx, b, n, MSG_NOSIGNAL);
  if (w < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
  return (int)w;
}
static int netRecv(void* ctx, unsigned char* b, size_t n) {
  ssize_t r = recv(*(int*)ctx, b, n, 0);
  if (r < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_NET_RECV_FAILED;
  return (int)r;
}
// the open connection's peer certificate against a pin (its SHA-256 in hex; separators ignored)
static bool pinMatches(ClientState& s, const std::string& pin) {
  const mbedtls_x509_crt* c = mbedtls_ssl_get_peer_cert(&s.ssl);
  if (!c) return false;
  unsigned char h[32];
  mbedtls_sha256(c->raw.p, c->raw.len, h, 0);
  char hex[65];
  for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", h[i]);
  std::string want;
  for (char ch : pin) if (isxdigit((unsigned char)ch)) want += (char)tolower((unsigned char)ch);
  return want.size() == 64 && want == hex;
}
static bool tlsHandshake(ClientState& s, const char* host) {
  mbedtls_ssl_init(&s.ssl);
  mbedtls_ssl_config_init(&s.conf);
  mbedtls_x509_crt_init(&s.ca);
  mbedtls_ctr_drbg_init(&s.drbg);
  mbedtls_entropy_init(&s.ent);
  s.tlsUp = true;
  if (mbedtls_ctr_drbg_seed(&s.drbg, mbedtls_entropy_func, &s.ent, (const unsigned char*)"zgw-c", 5) != 0) return false;
  if (mbedtls_ssl_config_defaults(&s.conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0)
    return false;
  mbedtls_ssl_conf_rng(&s.conf, mbedtls_ctr_drbg_random, &s.drbg);
  bool verifyCa = !s.insecure && s.pin.empty();
  if (verifyCa) {
    mbedtls_x509_crt_parse(&s.ca, (const unsigned char*)kZgwCaRoots, sizeof kZgwCaRoots);
    mbedtls_ssl_conf_ca_chain(&s.conf, &s.ca, nullptr);
    mbedtls_ssl_conf_authmode(&s.conf, MBEDTLS_SSL_VERIFY_REQUIRED);
  } else {
    mbedtls_ssl_conf_authmode(&s.conf, MBEDTLS_SSL_VERIFY_NONE);
  }
  if (mbedtls_ssl_setup(&s.ssl, &s.conf) != 0) return false;
  if (host && *host) mbedtls_ssl_set_hostname(&s.ssl, host);
  mbedtls_ssl_set_bio(&s.ssl, &s.fd, netSend, netRecv, nullptr);
  int rc;
  while ((rc = mbedtls_ssl_handshake(&s.ssl)) != 0)
    if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE && rc != MBEDTLS_ERR_SSL_TIMEOUT) return false;
  if (!s.pin.empty() && !pinMatches(s, s.pin)) return false;   // the peer's certificate must be the one pinned
  s.handshaken = true;
  return true;
}
int WiFiClientSecure::connect(const char* host, uint16_t port, int32_t timeout_ms) {
  auto& s = cs(this);
  if (!WiFiClient::connect(host, port, timeout_ms)) return 0;
  s.tls = true;
  if (!tlsHandshake(s, host)) { stop(); return 0; }
  return 1;
}
bool WiFiClientSecure::verify(const char* fp, const char*) {
  // (1.15.0) as on the ESP: an open connection's peer certificate checked now (the audio module calls this after
  // connect() with setInsecure(): before, it only stored the pin and said yes); before a connection, kept for the
  // handshake
  auto& s = cs(this);
  s.pin = fp ? fp : "";
  if (s.tls && s.handshaken) return !s.pin.empty() && pinMatches(s, s.pin);
  return !s.pin.empty();
}

// ---- esp_http_client -----------------------------------------------------------------------------------------------
struct esp_http_client {
  std::string url, method;
  std::map<std::string, std::string> hdrs;
  int timeout = 10000;
  bool noRedirect = false;
  WiFiClient* c = nullptr;
  int status = 0;
  int64_t len = -1, left = -1;
  bool chunked = false;
  int64_t chunkLeft = 0;
  bool eof = false;
  int err = 0;
};
static bool parseUrl(const std::string& u, bool* tls, std::string* host, uint16_t* port, std::string* path) {
  size_t p = u.find("://");
  if (p == std::string::npos) return false;
  std::string sch = u.substr(0, p);
  *tls = sch == "https";
  if (!*tls && sch != "http") return false;
  size_t hs = p + 3, he = u.find('/', hs);
  std::string hp = u.substr(hs, he == std::string::npos ? std::string::npos : he - hs);
  *path = he == std::string::npos ? "/" : u.substr(he);
  size_t c = hp.rfind(':');
  if (c != std::string::npos && hp.find(']') == std::string::npos) { *host = hp.substr(0, c); *port = (uint16_t)atoi(hp.c_str() + c + 1); }
  else { *host = hp; *port = *tls ? 443 : 80; }
  return !host->empty();
}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t* cfg) {
  if (!cfg || !cfg->url) return nullptr;
  auto* h = new esp_http_client();
  h->url = cfg->url;
  h->method = cfg->method == HTTP_METHOD_POST ? "POST" : cfg->method == HTTP_METHOD_PUT ? "PUT" : "GET";
  if (cfg->timeout_ms > 0) h->timeout = cfg->timeout_ms;
  h->noRedirect = cfg->disable_auto_redirect;
  return h;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t h, const char* k, const char* v) {
  if (!h || !k) return ESP_ERR_INVALID_ARG;
  h->hdrs[k] = v ? v : "";
  return ESP_OK;
}
static bool readLine(WiFiClient* c, std::string* line, int timeoutMs) {
  line->clear();
  unsigned long t0 = millis();
  while (millis() - t0 < (unsigned long)timeoutMs) {
    uint8_t ch;
    int r = c->read(&ch, 1);
    if (r == 1) {
      if (ch == '\n') { if (!line->empty() && line->back() == '\r') line->pop_back(); return true; }
      line->push_back((char)ch);
      if (line->size() > 8192) return false;
      continue;
    }
    if (!c->connected()) return false;
  }
  return false;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t h, int writeLen) {
  if (!h) return ESP_ERR_INVALID_ARG;
  bool tls;
  std::string host, path;
  uint16_t port;
  if (!parseUrl(h->url, &tls, &host, &port, &path)) return ESP_ERR_INVALID_ARG;
  delete h->c;
  h->c = tls ? new WiFiClientSecure() : new WiFiClient();
  h->c->setTimeout((unsigned long)h->timeout);
  if (!h->c->connect(host.c_str(), port, h->timeout)) { h->err = ECONNREFUSED; return ESP_FAIL; }
  std::string req = h->method + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n";
  bool ua = false;
  for (auto& kv : h->hdrs) { req += kv.first + ": " + kv.second + "\r\n"; if (!strcasecmp(kv.first.c_str(), "User-Agent")) ua = true; }
  if (!ua) req += "User-Agent: ZIGMon-Gateway\r\n";
  if (writeLen > 0) req += "Content-Length: " + std::to_string(writeLen) + "\r\n";
  req += "\r\n";
  if (h->c->write((const uint8_t*)req.data(), req.size()) != req.size()) return ESP_FAIL;
  return ESP_OK;
}
int esp_http_client_write(esp_http_client_handle_t h, const char* b, int n) {
  if (!h || !h->c) return -1;
  return (int)h->c->write((const uint8_t*)b, (size_t)n);
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t h) {
  if (!h || !h->c) return -1;
  for (int hop = 0; hop < 5; hop++) {
    std::string line, loc;
    if (!readLine(h->c, &line, h->timeout)) return -1;
    h->status = line.size() > 9 ? atoi(line.c_str() + 9) : 0;
    h->len = -1;
    h->chunked = false;
    while (readLine(h->c, &line, h->timeout) && !line.empty()) {
      size_t c = line.find(':');
      if (c == std::string::npos) continue;
      std::string k = line.substr(0, c), v = line.substr(c + 1);
      while (!v.empty() && v[0] == ' ') v.erase(0, 1);
      if (!strcasecmp(k.c_str(), "Content-Length")) h->len = atoll(v.c_str());
      else if (!strcasecmp(k.c_str(), "Transfer-Encoding") && ciFind(v.c_str(), "chunked")) h->chunked = true;
      else if (!strcasecmp(k.c_str(), "Location")) loc = v;
    }
    if (!h->noRedirect && (h->status == 301 || h->status == 302 || h->status == 303 || h->status == 307 || h->status == 308) &&
        !loc.empty() && h->method == "GET") {
      h->url = loc;
      h->hdrs.erase("Authorization");   // never carried to another host
      if (esp_http_client_open(h, 0) != ESP_OK) return -1;
      continue;
    }
    break;
  }
  h->left = h->len;
  h->eof = false;
  h->chunkLeft = 0;
  return h->chunked ? 0 : h->len;
}
int esp_http_client_get_status_code(esp_http_client_handle_t h) { return h ? h->status : 0; }
int esp_http_client_read(esp_http_client_handle_t h, char* b, int n) {
  if (!h || !h->c || h->eof || n <= 0) return 0;
  if (h->chunked) {
    if (h->chunkLeft == 0) {
      std::string line;
      if (!readLine(h->c, &line, h->timeout)) return -1;
      if (line.empty() && !readLine(h->c, &line, h->timeout)) return -1;   // the CRLF after the last chunk
      h->chunkLeft = strtoll(line.c_str(), nullptr, 16);
      if (h->chunkLeft == 0) { h->eof = true; return 0; }
    }
    if (n > h->chunkLeft) n = (int)h->chunkLeft;
  } else if (h->left >= 0) {
    if (h->left == 0) { h->eof = true; return 0; }
    if (n > h->left) n = (int)h->left;
  }
  int got = 0;
  unsigned long t0 = millis();
  while (got < n && millis() - t0 < (unsigned long)h->timeout) {
    int r = h->c->read((uint8_t*)b + got, (size_t)(n - got));
    if (r > 0) { got += r; break; }
    if (!h->c->connected()) { h->eof = true; break; }
  }
  if (h->chunked) h->chunkLeft -= got;
  else if (h->left >= 0) h->left -= got;
  return got;
}
esp_err_t esp_http_client_close(esp_http_client_handle_t h) {
  if (h && h->c) { h->c->stop(); delete h->c; h->c = nullptr; }
  return ESP_OK;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h) { esp_http_client_close(h); delete h; return ESP_OK; }
esp_err_t esp_http_client_get_and_clear_last_tls_error(esp_http_client_handle_t, int* code, int* flags) {
  if (code) *code = 0;
  if (flags) *flags = 0;
  return ESP_OK;
}
int esp_http_client_get_errno(esp_http_client_handle_t h) { return h ? h->err : 0; }
esp_err_t esp_http_client_set_redirection(esp_http_client_handle_t) { return ESP_OK; }
