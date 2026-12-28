// (Pico) The GATT client over ATT (att_client.h), on BTstack (zgw_bt.h).
#include "att_client.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "zgw_bt.h"

namespace gw {
namespace att {

static const uint8_t BASE[16] = {0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80, 0x00, 0x10, 0x00, 0x00, 0, 0, 0, 0};

Uuid Uuid::of16(uint16_t u) {
  Uuid x;
  memcpy(x.b, BASE, 16);
  x.b[12] = (uint8_t)(u & 0xFF);
  x.b[13] = (uint8_t)(u >> 8);
  return x;
}
bool Uuid::is16(uint16_t* u) const {
  if (memcmp(b, BASE, 12) || b[14] || b[15]) return false;
  if (u) *u = (uint16_t)(b[12] | (b[13] << 8));
  return true;
}
bool Uuid::operator==(const Uuid& o) const { return memcmp(b, o.b, 16) == 0; }
bool Uuid::parse(const std::string& in, Uuid* out) {
  std::string h;
  for (char c : in) if (c != '-') h += c;
  if (h.size() > 2 && h[0] == '0' && (h[1] == 'x' || h[1] == 'X')) h.erase(0, 2);
  for (char c : h) if (!isxdigit((unsigned char)c)) return false;
  if (h.size() == 4) { *out = of16((uint16_t)strtoul(h.c_str(), nullptr, 16)); return true; }
  if (h.size() == 8) {
    uint32_t v = (uint32_t)strtoul(h.c_str(), nullptr, 16);
    *out = of16(0);
    out->b[12] = (uint8_t)v; out->b[13] = (uint8_t)(v >> 8); out->b[14] = (uint8_t)(v >> 16); out->b[15] = (uint8_t)(v >> 24);
    return true;
  }
  if (h.size() != 32) return false;
  for (int i = 0; i < 16; i++) out->b[15 - i] = (uint8_t)strtoul(h.substr(i * 2, 2).c_str(), nullptr, 16);
  return true;
}
std::string Uuid::str() const {
  uint16_t u;
  char t[40];
  if (is16(&u)) { snprintf(t, sizeof t, "0x%04x", u); return t; }
  snprintf(t, sizeof t, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[15], b[14], b[13], b[12], b[11],
           b[10], b[9], b[8], b[7], b[6], b[5], b[4], b[3], b[2], b[1], b[0]);
  return t;
}

Client::~Client() { close(); }

bool Client::begin(int fd) {
  fd_ = fd;
  alive_ = true;
  th_ = zstd::thread([this] { reader(); }, 4096, "att", 2);
  std::vector<uint8_t> r;
  uint16_t want = 247;
  if (request({0x02, (uint8_t)(want & 0xFF), (uint8_t)(want >> 8)}, 0x03, &r, 3000) && r.size() >= 3) {
    uint16_t srv = (uint16_t)(r[1] | (r[2] << 8));
    mtu_ = srv < want ? (srv < 23 ? 23 : srv) : want;
    zbt::attMtu(fd_, mtu_);
  }
  return alive_;
}

void Client::close() {
  if (fd_ >= 0) {
    zbt::disconnect(fd_);   // the reader's attRecv() returns 0 and it ends
    fd_ = -1;
  }
  {
    std::lock_guard<zstd::mutex> g(mx_);
    alive_ = false;
  }
  cv_.notify_all();
  if (th_.joinable()) th_.join();
}

void Client::reader() {
  uint8_t b[600];
  for (;;) {
    int fd = fd_;
    if (fd < 0) break;
    int n = zbt::attRecv(fd, b, sizeof b, 500);
    if (n < 0) continue;   // nothing yet
    if (n == 0) break;     // disconnected
    uint8_t op = b[0];
    if ((op == 0x1B || op == 0x1D) && n >= 3) {   // a notification / an indication
      uint16_t h = (uint16_t)(b[1] | (b[2] << 8));
      if (op == 0x1D) {
        uint8_t c = 0x1E;
        zbt::attSend(fd, &c, 1);
      }
      Notify fn;
      {
        std::lock_guard<zstd::mutex> g(mx_);
        fn = notify_;
      }
      if (fn) fn(h, b + 3, (size_t)n - 3, op == 0x1B);
      continue;
    }
    std::lock_guard<zstd::mutex> g(mx_);
    rsp_.assign(b, b + n);
    haveRsp_ = true;
    cv_.notify_all();
  }
  std::lock_guard<zstd::mutex> g(mx_);
  alive_ = false;
  cv_.notify_all();
}

bool Client::request(const std::vector<uint8_t>& pdu, uint8_t expect, std::vector<uint8_t>* rsp, int timeoutMs) {
  std::lock_guard<zstd::mutex> one(reqMx_);
  std::unique_lock<zstd::mutex> g(mx_);
  if (!alive_ || fd_ < 0) { err_ = "not connected"; return false; }
  haveRsp_ = false;
  if (zbt::attSend(fd_, pdu.data(), pdu.size()) != (int)pdu.size()) { err_ = "send failed"; return false; }
  if (!cv_.wait_for(g, std::chrono::milliseconds(timeoutMs), [this] { return haveRsp_ || !alive_; }) || !haveRsp_) {
    err_ = alive_ ? "no answer" : "disconnected";
    return false;
  }
  *rsp = rsp_;
  if (!rsp->empty() && (*rsp)[0] == 0x01) {   // an error response: [01 req handle(2) code]
    char t[48];
    snprintf(t, sizeof t, "ATT error 0x%02x", rsp->size() >= 5 ? (*rsp)[4] : 0);
    err_ = t;
    return false;
  }
  if (rsp->empty() || (*rsp)[0] != expect) { err_ = "unexpected answer"; return false; }
  return true;
}

bool Client::services(std::vector<Svc>* out) {
  out->clear();
  uint16_t start = 1;
  while (start != 0 && start <= 0xFFFF) {
    std::vector<uint8_t> r;
    if (!request({0x10, (uint8_t)start, (uint8_t)(start >> 8), 0xFF, 0xFF, 0x00, 0x28}, 0x11, &r)) {
      if (err_ == "ATT error 0x0a") return true;   // attribute not found: the end
      return !out->empty();
    }
    if (r.size() < 2) break;
    size_t len = r[1];
    if (len != 6 && len != 20) break;
    uint16_t last = 0;
    for (size_t i = 2; i + len <= r.size(); i += len) {
      Svc s;
      s.start = (uint16_t)(r[i] | (r[i + 1] << 8));
      s.end = (uint16_t)(r[i + 2] | (r[i + 3] << 8));
      if (len == 6) s.uuid = Uuid::of16((uint16_t)(r[i + 4] | (r[i + 5] << 8)));
      else memcpy(s.uuid.b, &r[i + 4], 16);
      out->push_back(s);
      last = s.end;
    }
    if (last == 0xFFFF || last < start) break;
    start = (uint16_t)(last + 1);
  }
  return true;
}

bool Client::characteristics(Svc* s) {
  s->chrs.clear();
  uint16_t start = s->start;
  // (1.15.0) every round must move forward: a device answering with handles below the asked start kept the job task
  // in here for ever; and never more than 256 rounds or characteristics
  for (int round = 0; start <= s->end && round < 256 && s->chrs.size() < 256; round++) {
    std::vector<uint8_t> r;
    if (!request({0x08, (uint8_t)start, (uint8_t)(start >> 8), (uint8_t)s->end, (uint8_t)(s->end >> 8), 0x03, 0x28}, 0x09, &r)) break;
    if (r.size() < 2) break;
    size_t len = r[1];
    if (len != 7 && len != 21) break;
    uint16_t last = 0;
    for (size_t i = 2; i + len <= r.size(); i += len) {
      Chr c;
      c.decl = (uint16_t)(r[i] | (r[i + 1] << 8));
      c.props = r[i + 2];
      c.value = (uint16_t)(r[i + 3] | (r[i + 4] << 8));
      if (len == 7) c.uuid = Uuid::of16((uint16_t)(r[i + 5] | (r[i + 6] << 8)));
      else memcpy(c.uuid.b, &r[i + 5], 16);
      c.cccd = 0;
      c.end = s->end;
      if (!s->chrs.empty()) s->chrs.back().end = (uint16_t)(c.decl - 1);
      s->chrs.push_back(c);
      last = c.decl;
    }
    if (last == 0 || last < start || last >= s->end) break;
    start = (uint16_t)(last + 1);
  }
  // each one's descriptors (the client configuration 0x2902 among them, for notify / indicate)
  for (auto& c : s->chrs) {
    uint16_t a = (uint16_t)(c.value + 1);
    for (int round = 0; a && a <= c.end && round < 64 && c.descs.size() < 64; round++) {
      std::vector<uint8_t> r;
      if (!request({0x04, (uint8_t)a, (uint8_t)(a >> 8), (uint8_t)c.end, (uint8_t)(c.end >> 8)}, 0x05, &r) || r.size() < 2) break;
      size_t len = r[1] == 1 ? 4 : 18;
      uint16_t last = 0;
      for (size_t i = 2; i + len <= r.size(); i += len) {
        uint16_t h = (uint16_t)(r[i] | (r[i + 1] << 8));
        Uuid u;
        if (len == 4) u = Uuid::of16((uint16_t)(r[i + 2] | (r[i + 3] << 8)));
        else memcpy(u.b, &r[i + 2], 16);
        uint16_t u16;
        if (u.is16(&u16) && u16 == 0x2902) c.cccd = h;
        c.descs.push_back({h, u});
        last = h;
      }
      if (!last || last < a || last >= c.end) break;
      a = (uint16_t)(last + 1);
    }
  }
  s->chrsKnown = true;
  return true;
}

bool Client::read(uint16_t handle, std::vector<uint8_t>* out) {
  std::vector<uint8_t> r;
  out->clear();
  if (!request({0x0A, (uint8_t)handle, (uint8_t)(handle >> 8)}, 0x0B, &r)) return false;
  out->assign(r.begin() + 1, r.end());
  while (out->size() >= (size_t)(mtu_ - 1) && out->size() < 512) {   // a long value: the blobs after it
    uint16_t off = (uint16_t)out->size();
    if (!request({0x0C, (uint8_t)handle, (uint8_t)(handle >> 8), (uint8_t)off, (uint8_t)(off >> 8)}, 0x0D, &r) || r.size() <= 1) break;
    out->insert(out->end(), r.begin() + 1, r.end());
    if (r.size() - 1 < (size_t)(mtu_ - 1)) break;
  }
  return true;
}

bool Client::write(uint16_t handle, const uint8_t* d, size_t n, bool response) {
  if (n > (size_t)(mtu_ - 3)) n = (size_t)(mtu_ - 3);
  std::vector<uint8_t> pdu = {(uint8_t)(response ? 0x12 : 0x52), (uint8_t)handle, (uint8_t)(handle >> 8)};
  pdu.insert(pdu.end(), d, d + n);
  if (!response) {
    std::lock_guard<zstd::mutex> one(reqMx_);
    std::lock_guard<zstd::mutex> g(mx_);
    if (!alive_ || fd_ < 0) { err_ = "not connected"; return false; }
    return zbt::attSend(fd_, pdu.data(), pdu.size()) == (int)pdu.size();
  }
  std::vector<uint8_t> r;
  return request(pdu, 0x13, &r);
}

// ---- the connection --------------------------------------------------------------------------------------------
int connectLe(const char* mac, uint8_t addrType, int timeoutMs, std::string* why) {
  unsigned v[6];
  if (sscanf(mac, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) { *why = "bad address"; return -1; }
  uint8_t m[6];
  for (int i = 0; i < 6; i++) m[i] = (uint8_t)v[i];
  return zbt::connectLe(m, addrType, timeoutMs, why);
}

}  // namespace att
}  // namespace gw
