// ZIGMon ESP32 Gateway - (1.5.0) 802.15.4 / Zigbee frames (see zb_frame.h).
#include "zb_frame.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace zb {

uint16_t fcs(const uint8_t* p, size_t n) {
  uint16_t c = 0;
  for (size_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int b = 0; b < 8; b++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
  }
  return c;
}

static uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t le64(const uint8_t* p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
  return v;
}

bool parseMac(const uint8_t* p, size_t n, Mac* m) {
  memset(m, 0, sizeof *m);
  m->dstPan = m->srcPan = 0xFFFF;
  if (n < 3) return false;
  uint16_t fc = le16(p);
  m->type = fc & 7;
  m->security = (fc >> 3) & 1;
  m->pending = (fc >> 4) & 1;
  m->ackReq = (fc >> 5) & 1;
  m->panComp = (fc >> 6) & 1;
  m->dstMode = (fc >> 10) & 3;
  m->version = (fc >> 12) & 3;
  m->srcMode = (fc >> 14) & 3;
  m->seq = p[2];
  if (m->type == 4 || m->type > 5) return false;
  if (m->dstMode == 1 || m->srcMode == 1) return false;   // reserved
  size_t k = 3;
  if (m->type == F_ACK) {   // an Imm-Ack: no addresses
    m->hdrLen = 3;
    return true;
  }
  if (m->type == F_MULTIPURPOSE) {   // read the header no further (rare; 2015 frames)
    m->hdrLen = 3;
    return true;
  }
  if (m->dstMode) {
    if (k + 2 > n) return false;
    m->dstPan = le16(p + k);
    k += 2;
    if (m->dstMode == A_SHORT) {
      if (k + 2 > n) return false;
      m->dst16 = le16(p + k);
      k += 2;
    } else {
      if (k + 8 > n) return false;
      m->dst64 = le64(p + k);
      k += 8;
    }
  }
  if (m->srcMode) {
    if (!(m->panComp && m->dstMode)) {
      if (k + 2 > n) return false;
      m->srcPan = le16(p + k);
      k += 2;
    } else {
      m->srcPan = m->dstPan;
    }
    if (m->srcMode == A_SHORT) {
      if (k + 2 > n) return false;
      m->src16 = le16(p + k);
      k += 2;
    } else {
      if (k + 8 > n) return false;
      m->src64 = le64(p + k);
      k += 8;
    }
  }
  if (m->security) {   // the MAC auxiliary security header (Zigbee never uses MAC security; skip it as it says)
    if (k + 5 > n) return false;
    uint8_t sc = p[k];
    uint8_t idMode = (sc >> 3) & 3;
    k += 5 + (idMode == 1 ? 1 : idMode == 2 ? 5 : idMode == 3 ? 9 : 0);
    if (k > n) return false;
  }
  if (m->type == F_CMD) {
    if (k + 1 > n) return false;
    m->cmd = p[k];
  }
  m->hdrLen = (uint8_t)k;
  return true;
}

const char* frameTypeName(uint8_t t) {
  switch (t) {
    case F_BEACON: return "beacon";
    case F_DATA: return "data";
    case F_ACK: return "ack";
    case F_CMD: return "command";
    case F_MULTIPURPOSE: return "multipurpose";
    default: return "reserved";
  }
}

const char* macCmdName(uint8_t c) {
  switch (c) {
    case 0x01: return "association request";
    case 0x02: return "association response";
    case 0x03: return "disassociation";
    case 0x04: return "data request";
    case 0x05: return "PAN ID conflict";
    case 0x06: return "orphan notification";
    case 0x07: return "beacon request";
    case 0x08: return "coordinator realignment";
    default: return "command";
  }
}

bool parseBeacon(const Mac& m, const uint8_t* p, size_t n, Beacon* b) {
  memset(b, 0, sizeof *b);
  if (m.type != F_BEACON) return false;
  size_t k = m.hdrLen;
  if (k + 4 > n) return false;
  uint16_t sf = le16(p + k);
  b->permitJoin = (sf >> 15) & 1;
  b->panCoordinator = (sf >> 14) & 1;
  k += 2;
  uint8_t gts = p[k++];
  if (gts & 7) k += 1 + 3u * (gts & 7);   // GTS directions and list
  if (k >= n) return true;
  uint8_t pend = p[k++];
  k += 2u * (pend & 7) + 8u * ((pend >> 4) & 7);
  if (k + 15 > n || p[k] != 0) return true;   // no Zigbee beacon payload
  b->zigbee = true;
  b->stackProfile = p[k + 1] & 0x0F;
  b->protocolVersion = p[k + 1] >> 4;
  b->routerCapacity = (p[k + 2] >> 2) & 1;
  b->depth = (p[k + 2] >> 3) & 0x0F;
  b->endDeviceCapacity = (p[k + 2] >> 7) & 1;
  b->extPan = le64(p + k + 3);
  b->updateId = p[k + 14];
  return true;
}

bool parseNwk(const uint8_t* p, size_t n, Nwk* w) {
  memset(w, 0, sizeof *w);
  if (n < 8) return false;
  uint16_t fc = le16(p);
  w->type = fc & 3;
  w->protocol = (fc >> 2) & 0x0F;
  if (w->protocol != 2) return false;   // Zigbee 2006/PRO only (Green Power: isGreenPower)
  w->discoverRoute = ((fc >> 6) & 3) != 0;
  w->multicast = (fc >> 8) & 1;
  w->security = (fc >> 9) & 1;
  w->sourceRoute = (fc >> 10) & 1;
  w->hasDst64 = (fc >> 11) & 1;
  w->hasSrc64 = (fc >> 12) & 1;
  w->dst16 = le16(p + 2);
  w->src16 = le16(p + 4);
  w->radius = p[6];
  w->seq = p[7];
  size_t k = 8;
  if (w->hasDst64) {
    if (k + 8 > n) return false;
    w->dst64 = le64(p + k);
    k += 8;
  }
  if (w->hasSrc64) {
    if (k + 8 > n) return false;
    w->src64 = le64(p + k);
    k += 8;
  }
  if (w->multicast) k += 1;
  if (w->sourceRoute) {
    if (k + 2 > n) return false;
    k += 2u + 2u * p[k];
  }
  if (k > n) return false;
  if (w->security) {
    if (k + 5 > n) { w->hdrLen = (uint8_t)k; return true; }
    uint8_t sc = p[k];
    w->keyId = (sc >> 3) & 3;
    bool extNonce = (sc >> 5) & 1;
    w->counter = le32(p + k + 1);
    k += 5;
    if (extNonce) {
      if (k + 8 > n) return false;
      w->hasSecSrc64 = true;
      w->secSrc64 = le64(p + k);
      k += 8;
    }
    if (w->keyId == 1) {
      if (k + 1 > n) return false;
      w->keySeq = p[k++];
    }
    w->secParsed = true;
  } else if (w->type == N_CMD && k < n) {
    w->cmd = p[k];
  }
  w->hdrLen = (uint8_t)k;
  return true;
}

const char* nwkCmdName(uint8_t c) {
  switch (c) {
    case 0x01: return "route request";
    case 0x02: return "route reply";
    case 0x03: return "network status";
    case 0x04: return "leave";
    case 0x05: return "route record";
    case 0x06: return "rejoin request";
    case 0x07: return "rejoin response";
    case 0x08: return "link status";
    case 0x09: return "network report";
    case 0x0A: return "network update";
    case 0x0B: return "end device timeout request";
    case 0x0C: return "end device timeout response";
    default: return "command";
  }
}

bool isGreenPower(const uint8_t* p, size_t n) {
  if (n < 1) return false;
  uint8_t ft = p[0] & 3, proto = (p[0] >> 2) & 0x0F;
  return proto == 3 && (ft == 0 || ft == 1);
}

void ieeeStr(uint64_t a, char out[24]) {
  snprintf(out, 24, "%02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x", (unsigned)(a >> 56) & 0xFF, (unsigned)(a >> 48) & 0xFF,
           (unsigned)(a >> 40) & 0xFF, (unsigned)(a >> 32) & 0xFF, (unsigned)(a >> 24) & 0xFF, (unsigned)(a >> 16) & 0xFF,
           (unsigned)(a >> 8) & 0xFF, (unsigned)a & 0xFF);
}

bool parseIeee(const char* s, uint64_t* out) {
  uint64_t v = 0;
  int digits = 0;
  for (; *s; s++) {
    char c = *s;
    int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (d < 0) {
      if (c == ':' || c == '-' || c == ' ') continue;
      if ((c == 'x' || c == 'X') && digits == 1 && v == 0) { digits = 0; continue; }   // "0x..."
      return false;
    }
    if (++digits > 16) return false;
    v = v << 4 | (uint64_t)d;
  }
  if (digits != 16) return false;
  *out = v;
  return true;
}

static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

void pcapHeader(uint8_t o[PCAP_HEADER]) {
  put32(o, 0xA1B2C3D4u);           // microsecond timestamps, our byte order (little-endian)
  o[4] = 2; o[5] = 0; o[6] = 4; o[7] = 0;   // version 2.4
  put32(o + 8, 0);                 // thiszone
  put32(o + 12, 0);                // sigfigs
  put32(o + 16, 128);              // snaplen
  put32(o + 20, 195);              // LINKTYPE_IEEE802_15_4_WITHFCS
}

void pcapRecord(uint8_t o[PCAP_RECORD], uint32_t s, uint32_t us, uint32_t n) {
  put32(o, s);
  put32(o + 4, us);
  put32(o + 8, n);
  put32(o + 12, n);
}

}  // namespace zb
}  // namespace gw
