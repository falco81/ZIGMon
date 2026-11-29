// ZIGMon ESP32 Gateway - telling ZIGMon that the gateway's address changed: the portable part (PROTOCOL.md 15).
#include "core_announce_logic.h"

#include <stdio.h>
#include <string.h>

#include "core_crypto.h"
#include "core_proto.h"
#include "core_util.h"

namespace gw {
namespace announce {

// ---- when ------------------------------------------------------------------------------------

void IpWatch::reset() {
  cur_ = since_ = told_ = tries_ = nextAt_ = lastTry_ = 0;
  inFlight_ = false;
}

void IpWatch::feed(uint32_t ip, uint32_t now) {
  if (ip == cur_) return;
  cur_ = ip;
  since_ = now;
  tries_ = 0;
  nextAt_ = 0;
}

bool IpWatch::due(uint32_t now) const {
  if (!cur_ || cur_ == told_ || inFlight_ || tries_ >= MAX_TRIES) return false;
  if (now - since_ < SETTLE_S) return false;
  if (lastTry_ && now - lastTry_ < MIN_GAP_S) return false;
  return now >= nextAt_;
}

void IpWatch::started(uint32_t now) {
  inFlight_ = true;
  lastTry_ = now;
}

void IpWatch::done(bool ok, uint32_t now) {
  inFlight_ = false;
  if (ok) {
    told_ = cur_;
    tries_ = 0;
    nextAt_ = 0;
    return;
  }
  tries_++;
  uint32_t wait = 30u << (tries_ < 5 ? tries_ : 5);   // 60, 120, 240, 480, then 600
  if (wait > 600) wait = 600;
  nextAt_ = now + wait;
}

void IpWatch::kick(uint32_t now) {
  told_ = 0;
  tries_ = 0;
  nextAt_ = 0;
  // a try a moment ago: the next one after KICK_GAP_S, not MIN_GAP_S
  if (lastTry_ && now - lastTry_ < MIN_GAP_S) lastTry_ = now - MIN_GAP_S + KICK_GAP_S;
}

uint32_t IpWatch::nextIn(uint32_t now) const {
  if (!cur_ || cur_ == told_ || inFlight_ || tries_ >= MAX_TRIES) return 0;
  uint32_t at = nextAt_;
  if (lastTry_ && lastTry_ + MIN_GAP_S > at) at = lastTry_ + MIN_GAP_S;
  if (since_ + SETTLE_S > at) at = since_ + SETTLE_S;
  return at > now ? at - now : 0;
}

// ---- addresses -------------------------------------------------------------------------------

void ipText(uint32_t ip, char out[16]) {
  snprintf(out, 16, "%u.%u.%u.%u", (unsigned)(ip & 0xFF), (unsigned)((ip >> 8) & 0xFF), (unsigned)((ip >> 16) & 0xFF),
           (unsigned)(ip >> 24));
}

bool parseIp(const char* s, uint32_t* ip) {
  uint32_t v = 0;
  for (int i = 0; i < 4; i++) {
    if (*s < '0' || *s > '9') return false;
    uint32_t part = 0;
    int n = 0;
    while (*s >= '0' && *s <= '9') {
      part = part * 10 + (uint32_t)(*s++ - '0');
      if (++n > 3 || part > 255) return false;
    }
    v |= part << (8 * i);
    if (i < 3) {
      if (*s != '.') return false;
      s++;
    }
  }
  if (*s) return false;
  *ip = v;
  return true;
}

static bool hostChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_';
}

bool parseUrl(const char* text, Url* u, const char** err) {
  memset(u, 0, sizeof *u);
  if (!text || !*text) { *err = "ZIGMon's address is needed, like https://192.168.1.10"; return false; }
  if (strlen(text) > URL_MAX) { *err = "ZIGMon's address is too long"; return false; }
  const char* p = text;
  u->tls = true;
  if (strncmp(p, "https://", 8) == 0) p += 8;
  else if (strncmp(p, "http://", 7) == 0) { p += 7; u->tls = false; }
  else if (strstr(p, "://")) { *err = "ZIGMon's address starts with https:// (or http://)"; return false; }
  size_t n = 0;
  while (p[n] && p[n] != ':' && p[n] != '/' && p[n] != '?') {
    if (!hostChar(p[n])) { *err = "ZIGMon's address has a character a host name cannot have"; return false; }
    n++;
  }
  if (!n || n >= sizeof u->host) { *err = "ZIGMon's address needs a host: an IP address or a name"; return false; }
  memcpy(u->host, p, n);
  u->host[n] = 0;
  if (u->host[0] == '.' || u->host[0] == '-' || u->host[n - 1] == '.' || u->host[n - 1] == '-') {
    *err = "ZIGMon's host name is not valid";
    return false;
  }
  p += n;
  u->port = u->tls ? 443 : 80;
  if (*p == ':') {
    p++;
    uint32_t v = 0;
    int k = 0;
    while (*p >= '0' && *p <= '9' && k < 6) { v = v * 10 + (uint32_t)(*p++ - '0'); k++; }
    if (!k || v == 0 || v > 65535) { *err = "the port of ZIGMon's address is 1-65535"; return false; }
    u->port = (uint16_t)v;
  }
  if (*p && *p != '/' && *p != '?') { *err = "ZIGMon's address is not https://host[:port][/path]"; return false; }
  for (const char* q = p; *q; q++) {
    if ((unsigned char)*q <= 0x20 || (unsigned char)*q >= 0x7F || *q == '"' || *q == '\\' || *q == '#') {
      *err = "ZIGMon's address has a space or a character a path cannot have";
      return false;
    }
  }
  const size_t pl = strlen(p);
  char path[96];
  if (!pl || strcmp(p, "/") == 0) {
    copyStr(path, sizeof path, DEFAULT_PATH);
  } else if (*p == '?') {
    *err = "ZIGMon's address: a path, not only a query";
    return false;
  } else if (pl >= 9 && strcmp(p + pl - 9, "index.php") == 0) {
    if (snprintf(path, sizeof path, "%s?api=esp-announce", p) >= (int)sizeof path) { *err = "the path is too long"; return false; }
  } else if (pl >= 10 && strcmp(p + pl - 10, "index.php/") == 0) {
    if (snprintf(path, sizeof path, "%.*s?api=esp-announce", (int)(pl - 1), p) >= (int)sizeof path) { *err = "the path is too long"; return false; }
  } else {
    if (pl >= sizeof path) { *err = "the path is too long"; return false; }
    copyStr(path, sizeof path, p);
  }
  copyStr(u->path, sizeof u->path, path);
  return true;
}

// ---- the notice ------------------------------------------------------------------------------

static bool plain(const char* s, size_t most) {
  if (!s) return false;
  size_t n = 0;
  for (; s[n]; n++) {
    unsigned char c = (unsigned char)s[n];
    if (c < 0x20 || c >= 0x7F || c == '"' || c == '\\' || n >= most) return false;
  }
  return true;
}

size_t buildBody(char* out, size_t cap, const char* id, uint32_t ip, uint16_t port, const char* hostname,
                 const char* net, const char* fw, const char* boot, const char* why) {
  if (!plain(id, 12) || !plain(hostname, 32) || !plain(net, 8) || !plain(fw, 16) || !plain(boot, 16) || !plain(why, 16))
    return 0;
  if (!ip) return 0;
  char a[16];
  ipText(ip, a);
  int n = snprintf(out, cap,
                   "{\"v\":1,\"id\":\"%s\",\"ip\":\"%s\",\"port\":%u,\"hostname\":\"%s\",\"net\":\"%s\",\"fw\":\"%s\","
                   "\"boot\":\"%s\",\"why\":\"%s\"}",
                   id, a, (unsigned)port, hostname, net, fw, boot, why);
  if (n <= 0 || (size_t)n >= cap) return 0;
  return (size_t)n;
}

void sign(const uint8_t key[32], const char* id, const char* ts, const char* nonce, const void* body, size_t len,
          char out[65]) {
  char bh[65];
  proto::bodyHash(body, len, bh);
  crypto::HmacSha256 m;
  m.begin(key, 32);
  m.update("zigmon-gw-announce-v1\n");
  m.update(id);
  m.update("\n");
  m.update(ts);
  m.update("\n");
  m.update(nonce);
  m.update("\n");
  m.update(bh);
  uint8_t mac[crypto::SHA256_LEN];
  m.finish(mac);
  toHex(mac, sizeof mac, out);
}

// The string value of "key" in a flat JSON object (no escapes: ZIGMon's answer has none). False if absent.
static bool jsonStr(const char* json, size_t len, const char* key, char* out, size_t cap) {
  char pat[24];
  int pn = snprintf(pat, sizeof pat, "\"%s\"", key);
  if (pn <= 0 || (size_t)pn >= sizeof pat) return false;
  for (size_t i = 0; i + (size_t)pn < len; i++) {
    if (memcmp(json + i, pat, (size_t)pn) != 0) continue;
    size_t j = i + (size_t)pn;
    while (j < len && (json[j] == ' ' || json[j] == ':')) j++;
    if (j >= len || json[j] != '"') return false;
    j++;
    size_t k = 0;
    while (j < len && json[j] != '"') {
      if (json[j] == '\\' || k + 1 >= cap) return false;
      out[k++] = json[j++];
    }
    if (j >= len) return false;
    out[k] = 0;
    return true;
  }
  return false;
}

bool answerOk(const uint8_t key[32], const char* nonce, const char* json, size_t len, char result[16]) {
  char sig[72];
  result[0] = 0;
  if (!jsonStr(json, len, "result", result, 16) || !jsonStr(json, len, "sig", sig, sizeof sig)) return false;
  crypto::HmacSha256 m;
  m.begin(key, 32);
  m.update("zigmon-announce-resp\n");
  m.update(nonce);
  m.update("\n");
  m.update(result);
  uint8_t mac[crypto::SHA256_LEN];
  m.finish(mac);
  char ours[65];
  toHex(mac, sizeof mac, ours);
  return proto::sigMatches(sig, ours);
}

bool parseHttp(const char* buf, size_t len, int* status, size_t* bodyAt) {
  if (len < 12 || memcmp(buf, "HTTP/1.", 7) != 0 || buf[8] != ' ') return false;
  int st = 0;
  for (int i = 9; i < 12; i++) {
    if (buf[i] < '0' || buf[i] > '9') return false;
    st = st * 10 + (buf[i] - '0');
  }
  for (size_t i = 12; i + 3 < len; i++) {
    if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
      *status = st;
      *bodyAt = i + 4;
      return true;
    }
  }
  return false;
}

}  // namespace announce
}  // namespace gw
