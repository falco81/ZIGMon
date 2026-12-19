// ZIGMon ESP32 Gateway - the Bluetooth proxy's protocol (see bleproxy_api.h). Portable.
#include "bleproxy_api.h"

#include <stdlib.h>
#include <string.h>

namespace gw {
namespace bleproxy {

// ---- bytes ----------------------------------------------------------------------------------------------------------
Buf::~Buf() { release(); }

void Buf::release() {
  free(p_);
  p_ = nullptr;
  n_ = cap_ = 0;
}

bool Buf::put(const uint8_t* p, size_t n) {
  if (!n) return true;
  if (n_ + n > cap_) {
    size_t c = cap_ ? cap_ : 256;
    while (c < n_ + n) c *= 2;
    uint8_t* q = (uint8_t*)realloc(p_, c);
    if (!q) return false;
    p_ = q;
    cap_ = c;
  }
  memcpy(p_ + n_, p, n);
  n_ += n;
  return true;
}

void Buf::drop(size_t k) {
  if (k >= n_) { n_ = 0; return; }
  memmove(p_, p_ + k, n_ - k);
  n_ -= k;
}

void Pb::varint(uint64_t v) {
  uint8_t t[10];
  size_t n = 0;
  do {
    uint8_t b = v & 0x7F;
    v >>= 7;
    t[n++] = v ? (b | 0x80) : b;
  } while (v);
  b_->put(t, n);
}

void Pb::bytes(uint32_t f, const uint8_t* p, size_t n) {
  tag(f, 2);
  varint(n);
  b_->put(p, n);
}

void Pb::str(uint32_t f, const char* s) {
  if (s && *s) bytes(f, (const uint8_t*)s, strlen(s));
}

void Pb::packed64(uint32_t f, const uint64_t* v, size_t n) {
  Buf t;
  Pb q(&t);
  for (size_t i = 0; i < n; i++) q.varint(v[i]);
  bytes(f, t.data(), t.size());
}

void Pb::fixed32(uint32_t f, uint32_t v) {
  tag(f, 5);
  uint8_t t[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
  b_->put(t, 4);
}

static bool readVarint(const uint8_t* p, size_t len, size_t* pos, uint64_t* v) {
  uint64_t r = 0;
  for (int s = 0; s < 64; s += 7) {
    if (*pos >= len) return false;
    uint8_t b = p[(*pos)++];
    r |= (uint64_t)(b & 0x7F) << s;
    if (!(b & 0x80)) { *v = r; return true; }
  }
  return false;
}

bool nextField(const uint8_t* msg, size_t len, size_t* pos, Field* f) {
  uint64_t key;
  if (*pos >= len || !readVarint(msg, len, pos, &key)) return false;
  f->num = (uint32_t)(key >> 3);
  f->wire = (uint8_t)(key & 7);
  f->v = 0;
  f->p = nullptr;
  f->n = 0;
  switch (f->wire) {
    case 0: return readVarint(msg, len, pos, &f->v);
    case 1:
      if (*pos + 8 > len) return false;
      for (int i = 7; i >= 0; i--) f->v = (f->v << 8) | msg[*pos + i];
      *pos += 8;
      return true;
    case 5:
      if (*pos + 4 > len) return false;
      for (int i = 3; i >= 0; i--) f->v = (f->v << 8) | msg[*pos + i];
      *pos += 4;
      return true;
    case 2: {
      uint64_t n;
      if (!readVarint(msg, len, pos, &n) || n > len - *pos) return false;
      f->p = msg + *pos;
      f->n = (size_t)n;
      *pos += (size_t)n;
      return true;
    }
    default: return false;
  }
}

uint64_t macToAddr(const uint8_t mac[6]) {
  uint64_t a = 0;
  for (int i = 0; i < 6; i++) a = (a << 8) | mac[i];
  return a;
}

void addrToMac(uint64_t a, uint8_t mac[6]) {
  for (int i = 5; i >= 0; i--) { mac[i] = (uint8_t)a; a >>= 8; }
}

void uuidHalves(const uint8_t u[16], uint64_t* high, uint64_t* low) {
  *high = *low = 0;
  for (int i = 0; i < 8; i++) *high = (*high << 8) | u[i];
  for (int i = 8; i < 16; i++) *low = (*low << 8) | u[i];
}

void uuid16(uint16_t u, uint8_t out[16]) {
  static const uint8_t base[16] = {0, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0x80, 0x5F, 0x9B, 0x34, 0xFB};
  memcpy(out, base, 16);
  out[2] = (uint8_t)(u >> 8);
  out[3] = (uint8_t)u;
}

// ---- the server -----------------------------------------------------------------------------------------------------
void Server::send(uint32_t type, Buf& msg) {
  Pb o(&out_);
  out_.byte(0x00);
  o.varint(msg.size());
  o.varint(type);
  out_.put(msg.data(), msg.size());
}

bool Server::feed(const uint8_t* p, size_t n) {
  if (closing_) return false;
  if (!in_.put(p, n)) { closing_ = true; return false; }
  for (;;) {
    const uint8_t* d = in_.data();
    size_t len = in_.size(), pos = 0;
    if (!len) break;
    if (d[0] != 0x00) { closing_ = true; return false; }   // 0x01 is the encrypted (Noise) framing: not spoken here
    pos = 1;
    uint64_t sz, type;
    size_t save = pos;
    if (!readVarint(d, len, &pos, &sz)) {
      if (len - save > 10) { closing_ = true; return false; }
      break;
    }
    if (sz > MAX_FRAME) { closing_ = true; return false; }
    size_t save2 = pos;
    if (!readVarint(d, len, &pos, &type)) {
      if (len - save2 > 10) { closing_ = true; return false; }
      break;
    }
    if (len - pos < sz) break;
    handle((uint32_t)type, d + pos, (size_t)sz);
    in_.drop(pos + (size_t)sz);
    if (closing_) return false;
  }
  return true;
}

uint8_t Server::used() const {
  uint8_t k = 0;
  for (size_t i = 0; i < MAX_SLOTS && i < info_.slots; i++) k += slots_[i] != 0;
  return k;
}

bool Server::slotOf(uint64_t addr, size_t* i) const {
  for (size_t k = 0; k < MAX_SLOTS && k < info_.slots; k++)
    if (slots_[k] == addr) { *i = k; return true; }
  return false;
}

void Server::sendFree() {
  Buf m;
  Pb o(&m);
  uint8_t lim = info_.slots > MAX_SLOTS ? MAX_SLOTS : info_.slots;
  o.u32(1, (uint32_t)(lim - used()));
  o.u32(2, lim);
  uint64_t a[MAX_SLOTS];
  size_t na = 0;
  for (size_t i = 0; i < lim; i++)
    if (slots_[i]) a[na++] = slots_[i];
  if (na) o.packed64(3, a, na);
  send(M_BT_FREE, m);
}

void Server::sendScannerState() {
  Buf m;
  Pb o(&m);
  o.u32(1, advSub_ ? 2 : 5);          // RUNNING / STOPPED
  o.u32(2, active_ ? 1 : 0);
  o.u32(3, active_ ? 1 : 0);
  send(M_BT_SCANNER_STATE, m);
}

void Server::handle(uint32_t type, const uint8_t* m, size_t n) {
  Buf r;
  Pb o(&r);
  size_t pos = 0;
  Field f;
  // before the client has said hello (and logged in, with a password) only those two, and a ping
  if (!hello_ && type != M_HELLO_REQ) { closing_ = true; return; }
  bool needAuth = info_.password && *info_.password;
  if (type > M_AUTH_REQ && type != M_PING_REQ && type != M_DISCONNECT_REQ && type != M_DEVICE_INFO_REQ && needAuth &&
      !authed_) {
    closing_ = true;
    return;
  }
  switch (type) {
    case M_HELLO_REQ:
      hello_ = true;
      if (!needAuth) authed_ = true;
      o.u32(1, 1);
      o.u32(2, 10);
      o.str(3, "ZIGMon Gateway (Bluetooth proxy)");
      o.str(4, info_.name);
      send(M_HELLO_RESP, r);
      return;
    case M_AUTH_REQ: {
      const char* pw = "";
      size_t pl = 0;
      while (nextField(m, n, &pos, &f))
        if (f.num == 1 && f.wire == 2) { pw = (const char*)f.p; pl = f.n; }
      bool ok = !needAuth || (pl == strlen(info_.password) && memcmp(pw, info_.password, pl) == 0);
      o.boolean(1, !ok);
      send(M_AUTH_RESP, r);
      if (ok) authed_ = true;
      else closing_ = true;
      return;
    }
    case M_DISCONNECT_REQ:
      send(M_DISCONNECT_RESP, r);
      closing_ = true;
      return;
    case M_PING_REQ:
      send(M_PING_RESP, r);
      return;
    case M_DEVICE_INFO_REQ:
      o.boolean(1, needAuth);
      o.str(2, info_.name);
      o.str(3, info_.mac);
      o.str(4, "2025.12.0");          // the API level this proxy speaks like (Home Assistant reads it as a version)
      o.str(5, "ZIGMon Gateway");
      o.str(6, info_.model);
      o.str(8, "zigmon.gateway");
      o.str(9, info_.projectVersion);
      o.u32(11, 5);                   // legacy: an active-connection proxy with raw advertisements
      o.str(12, "ZIGMon");
      o.str(13, info_.friendlyName);
      o.u32(15, F_PASSIVE_SCAN | F_ACTIVE_CONNECTIONS | F_REMOTE_CACHING | F_RAW_ADVERTISEMENTS | F_STATE_AND_MODE);
      o.str(18, info_.btMac);
      send(M_DEVICE_INFO_RESP, r);
      return;
    case M_LIST_ENTITIES_REQ:
      send(M_LIST_ENTITIES_DONE, r);  // a proxy: no entities of its own
      return;
    case M_SUBSCRIBE_STATES:
    case M_SUBSCRIBE_LOGS:
    case M_SUBSCRIBE_HA_SERVICES:
    case M_SUBSCRIBE_HA_STATES:
    case M_GET_TIME_RESP:
      return;
    case M_BT_SUBSCRIBE_ADV:
      advSub_ = true;
      be_->scan(true, active_);
      sendScannerState();
      return;
    case M_BT_UNSUBSCRIBE_ADV:
      advSub_ = false;
      nAdv_ = 0;
      be_->scan(false, active_);
      sendScannerState();
      return;
    case M_BT_SCANNER_MODE:
      while (nextField(m, n, &pos, &f))
        if (f.num == 1 && f.wire == 0) active_ = f.v == 1;
      if (advSub_) be_->scan(true, active_);
      sendScannerState();
      return;
    case M_BT_SUBSCRIBE_FREE:
      freeSub_ = true;
      sendFree();
      return;
    case M_BT_DEVICE_REQ: {
      uint64_t addr = 0, req = 0, at = 0;
      bool hasType = false;
      while (nextField(m, n, &pos, &f)) {
        if (f.num == 1 && f.wire == 0) addr = f.v;
        if (f.num == 2 && f.wire == 0) req = f.v;
        if (f.num == 3 && f.wire == 0) hasType = f.v != 0;
        if (f.num == 4 && f.wire == 0) at = f.v;
      }
      if (req == REQ_CONNECT || req == REQ_CONNECT_V3_CACHE || req == REQ_CONNECT_V3_NO_CACHE) {
        size_t i;
        if (slotOf(addr, &i)) { be_->connect(addr, hasType ? (int)at : -1); return; }   // asked again: try again
        if (!slotOf(0, &i)) {         // no free connection
          o.u64(1, addr);
          o.i32(4, -1);               // not connected, an error
          send(M_BT_CONNECTION, r);
          sendFree();
          return;
        }
        slots_[i] = addr;
        sendFree();
        be_->connect(addr, hasType ? (int)at : -1);
      } else if (req == REQ_DISCONNECT) {
        be_->disconnect(addr);
      } else if (req == REQ_PAIR) {
        o.u64(1, addr);
        o.i32(3, -1);                 // pairing is not offered
        send(M_BT_PAIRING, r);
      } else if (req == REQ_UNPAIR) {
        o.u64(1, addr);
        o.i32(3, -1);
        send(M_BT_UNPAIRING, r);
      } else if (req == REQ_CLEAR_CACHE) {
        o.u64(1, addr);
        o.boolean(2, true);           // nothing is cached here
        send(M_BT_CLEAR_CACHE, r);
      }
      return;
    }
    case M_BT_GET_SERVICES:
    case M_BT_READ:
    case M_BT_READ_DESC:
    case M_BT_WRITE:
    case M_BT_WRITE_DESC:
    case M_BT_NOTIFY: {
      uint64_t addr = 0, handle = 0;
      bool resp = false, en = false;
      const uint8_t* d = nullptr;
      size_t dl = 0;
      while (nextField(m, n, &pos, &f)) {
        if (f.num == 1 && f.wire == 0) addr = f.v;
        if (f.num == 2 && f.wire == 0) handle = f.v;
        if (f.num == 3 && f.wire == 0) { resp = f.v != 0; en = f.v != 0; }
        if (type == M_BT_WRITE && f.num == 4 && f.wire == 2) { d = f.p; dl = f.n; }
        if (type == M_BT_WRITE_DESC && f.num == 3 && f.wire == 2) { d = f.p; dl = f.n; }
      }
      size_t i;
      if (!slotOf(addr, &i)) {        // not a connection of ours
        if (type == M_BT_GET_SERVICES) {
          o.u64(1, addr);
          send(M_BT_SERVICES_DONE, r);
        } else {
          onError(addr, (uint16_t)handle, -1);
        }
        return;
      }
      if (type == M_BT_GET_SERVICES) be_->services(addr);
      else if (type == M_BT_READ) be_->read(addr, (uint16_t)handle, false);
      else if (type == M_BT_READ_DESC) be_->read(addr, (uint16_t)handle, true);
      else if (type == M_BT_WRITE) be_->write(addr, (uint16_t)handle, false, resp, d, dl);
      else if (type == M_BT_WRITE_DESC) be_->write(addr, (uint16_t)handle, true, true, d, dl);
      else be_->notify(addr, (uint16_t)handle, en);
      return;
    }
    default:
      return;                         // not a proxy's business: ignored, as ESPHome ignores what it does not have
  }
}

// ---- the radio's results ----------------------------------------------------------------------------------------
void Server::advert(const uint8_t mac[6], uint8_t addrType, int rssi, const uint8_t* data, size_t len) {
  if (!advSub_) return;
  if (nAdv_ >= ADV_BATCH) flushAdverts();
  Adv& a = adv_[nAdv_++];
  a.addr = macToAddr(mac);
  a.rssi = (int8_t)(rssi < -127 ? -127 : rssi > 20 ? 20 : rssi);
  a.type = addrType;
  a.len = (uint8_t)(len > sizeof a.data ? sizeof a.data : len);
  memcpy(a.data, data, a.len);
}

void Server::flushAdverts() {
  if (!nAdv_) return;
  Buf m;
  Pb o(&m);
  for (size_t i = 0; i < nAdv_; i++) {
    Buf one;
    Pb q(&one);
    q.u64(1, adv_[i].addr);
    q.s32(2, adv_[i].rssi);
    q.u32(3, adv_[i].type);
    q.bytes(4, adv_[i].data, adv_[i].len);
    o.bytes(1, one.data(), one.size());
  }
  nAdv_ = 0;
  send(M_BT_RAW_ADVS, m);
}

void Server::onConnected(uint64_t addr, bool ok, uint16_t mtu, int err) {
  size_t i;
  bool mine = slotOf(addr, &i);
  if (!ok && mine) slots_[i] = 0;
  Buf m;
  Pb o(&m);
  o.u64(1, addr);
  o.boolean(2, ok);
  o.u32(3, ok ? mtu : 0);
  o.i32(4, ok ? 0 : (err ? err : -1));
  send(M_BT_CONNECTION, m);
  sendFree();
}

void Server::onDisconnected(uint64_t addr, int reason) {
  size_t i;
  if (!slotOf(addr, &i)) return;
  slots_[i] = 0;
  Buf m;
  Pb o(&m);
  o.u64(1, addr);
  o.i32(4, reason);
  send(M_BT_CONNECTION, m);
  sendFree();
}

void Server::servicesBegin(uint64_t addr) {
  svcAddr_ = addr;
  inSvc_ = inChr_ = false;
  svc_.clear();
  chr_.clear();
  descs_.clear();
}

static void putUuid(Pb& o, uint32_t f, const uint8_t u[16]) {
  uint64_t h[2];
  uuidHalves(u, &h[0], &h[1]);
  o.packed64(f, h, 2);
}

void Server::flushService() {
  if (inChr_) {
    Buf c;
    Pb o(&c);
    putUuid(o, 1, chrUuid_);
    o.u32(2, chrHandle_);
    o.u32(3, chrProps_);
    c.put(descs_.data(), descs_.size());
    Pb(&chr_).bytes(3, c.data(), c.size());
    descs_.clear();
    inChr_ = false;
  }
  if (!inSvc_) return;
  Buf s;
  Pb o(&s);
  putUuid(o, 1, svcUuid_);
  o.u32(2, svcHandle_);
  s.put(chr_.data(), chr_.size());
  chr_.clear();
  Buf m;
  Pb mm(&m);
  mm.u64(1, svcAddr_);
  mm.bytes(2, s.data(), s.size());
  send(M_BT_SERVICES, m);
  inSvc_ = false;
}

void Server::service(const uint8_t uuid[16], uint16_t handle) {
  flushService();
  memcpy(svcUuid_, uuid, 16);
  svcHandle_ = handle;
  inSvc_ = true;
}

void Server::characteristic(const uint8_t uuid[16], uint16_t handle, uint8_t props) {
  if (!inSvc_) return;
  if (inChr_) {
    Buf c;
    Pb o(&c);
    putUuid(o, 1, chrUuid_);
    o.u32(2, chrHandle_);
    o.u32(3, chrProps_);
    c.put(descs_.data(), descs_.size());
    Pb(&chr_).bytes(3, c.data(), c.size());
    descs_.clear();
  }
  memcpy(chrUuid_, uuid, 16);
  chrHandle_ = handle;
  chrProps_ = props;
  inChr_ = true;
}

void Server::descriptor(const uint8_t uuid[16], uint16_t handle) {
  if (!inChr_) return;
  Buf d;
  Pb o(&d);
  putUuid(o, 1, uuid);
  o.u32(2, handle);
  Pb(&descs_).bytes(4, d.data(), d.size());
}

void Server::servicesDone(uint64_t addr) {
  flushService();
  svc_.release();
  chr_.release();
  descs_.release();
  Buf m;
  Pb o(&m);
  o.u64(1, addr);
  send(M_BT_SERVICES_DONE, m);
}

void Server::onRead(uint64_t addr, uint16_t handle, const uint8_t* d, size_t n) {
  Buf m;
  Pb o(&m);
  o.u64(1, addr);
  o.u32(2, handle);
  o.bytes(3, d, n);
  send(M_BT_READ_RESP, m);
}

void Server::onWritten(uint64_t addr, uint16_t handle) {
  Buf m;
  Pb o(&m);
  o.u64(1, addr);
  o.u32(2, handle);
  send(M_BT_WRITE_RESP, m);
}

void Server::onNotifySet(uint64_t addr, uint16_t handle) {
  Buf m;
  Pb o(&m);
  o.u64(1, addr);
  o.u32(2, handle);
  send(M_BT_NOTIFY_RESP, m);
}

void Server::onNotifyData(uint64_t addr, uint16_t handle, const uint8_t* d, size_t n) {
  Buf m;
  Pb o(&m);
  o.u64(1, addr);
  o.u32(2, handle);
  o.bytes(3, d, n);
  send(M_BT_NOTIFY_DATA, m);
}

void Server::onError(uint64_t addr, uint16_t handle, int err) {
  Buf m;
  Pb o(&m);
  o.u64(1, addr);
  o.u32(2, handle);
  o.i32(3, err ? err : -1);
  send(M_BT_ERROR, m);
}

}  // namespace bleproxy
}  // namespace gw
