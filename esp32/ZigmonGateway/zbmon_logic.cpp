// ZIGMon ESP32 Gateway - (1.5.0) the Zigbee monitor's logic (see zbmon_logic.h).
#include "zbmon_logic.h"

#include <stdio.h>
#include <string.h>

namespace gw {
namespace zbmon {

using namespace zb;

const char* roleName(uint8_t r) {
  return r == R_COORDINATOR ? "coordinator" : r == R_ROUTER ? "router" : r == R_END_DEVICE ? "end device" : "unknown";
}

const char* kindName(uint8_t k) {
  switch (k) {
    case K_NEW_DEVICE: return "new_device";
    case K_JOIN: return "join";
    case K_REJOIN: return "rejoin";
    case K_STORM: return "storm";
    case K_PERMIT: return "permit_join";
    case K_PAN_CONFLICT: return "pan_conflict";
    case K_SILENT: return "silent";
    case K_SCAN: return "scan";
    case K_FOREIGN: return "foreign_network";
    default: return "alert";
  }
}

bool kindIsWarning(uint8_t k) { return k == K_NEW_DEVICE || k == K_STORM || k == K_PAN_CONFLICT || k == K_SILENT || k == K_PERMIT; }

void Monitor::reset(uint32_t nowS) {
  memset(dev_, 0, sizeof dev_);
  memset(net_, 0, sizeof net_);
  nDev_ = nNet_ = 0;
  frames_ = fcsBad_ = gp_ = 0;
  memset(byType_, 0, sizeof byType_);
  ackWait_ = false;
  winS_ = lastTickS_ = nowS;
  winFrames_ = 0;
  winAirUs_ = 0;
  perMin_ = 0;
  airPct_ = 0;
  if (!nKnown_) learnUntil_ = nowS + cfg_.learnS;   // nothing known yet: learn what is there
}

bool Monitor::isKnown(uint64_t ieee) const {
  for (size_t i = 0; i < nKnown_; i++)
    if (known_[i] == ieee) return true;
  return ieee && cfg_.alsoKnown && cfg_.alsoKnown(ieee);
}

void Monitor::recheckKnown() {
  for (size_t i = 0; i < nDev_; i++)
    if (dev_[i].ieee && !dev_[i].known && isKnown(dev_[i].ieee)) dev_[i].known = true;
  // (1.5.4) and the "not seen before" alerts of the devices known now go: they were only not known yet
  size_t k = 0;
  for (size_t i = 0; i < nAlert_; i++) {
    const Alert& a = alerts_[(alertHead_ + i) % MAX_ALERTS];
    if (a.kind == K_NEW_DEVICE && a.ieee && isKnown(a.ieee)) continue;
    if (k != i) alerts_[(alertHead_ + k) % MAX_ALERTS] = a;
    k++;
  }
  nAlert_ = k;
}

const Dev* Monitor::find(uint16_t pan, uint16_t addr) const {
  for (size_t i = 0; i < nDev_; i++)
    if (dev_[i].pan == pan && dev_[i].addr == addr) return &dev_[i];
  return nullptr;
}

// the ring: a frame at minute m; the slots of the minutes skipped since the newest are emptied first
static void ringAt(Dev* d, uint32_t s, int8_t rssi) {
  uint32_t m = s / 60;
  if (!d->minAt || m >= d->minAt + MINUTES) {   // first, or the whole ring is older: all of it emptied
    memset(d->minFrames, 0, sizeof d->minFrames);
    memset(d->minRssi, 0, sizeof d->minRssi);
    d->minAt = m;
  } else if (m > d->minAt) {   // the minutes skipped since the newest: emptied
    for (uint32_t k = d->minAt + 1; k <= m; k++) {
      d->minFrames[k % MINUTES] = 0;
      d->minRssi[k % MINUTES] = 0;
    }
    d->minAt = m;
  } else if (m + MINUTES <= d->minAt) {
    return;   // older than the ring (the clock stepped back): not kept
  }
  size_t slot = (size_t)(m % MINUTES);
  uint8_t k = d->minFrames[slot];
  if (k < 255) d->minFrames[slot] = (uint8_t)(k + 1);
  int v = k ? d->minRssi[slot] + (rssi - d->minRssi[slot]) / (k + 1) : rssi;
  d->minRssi[slot] = (int8_t)(v ? v : -1);   // 0 means "no frame"
}

void Monitor::minutes(const Dev& d, uint32_t nowS, size_t n, uint8_t* frames, int8_t* rssi) {
  if (n > MINUTES) n = MINUTES;
  uint32_t now = nowS / 60;
  for (size_t i = 0; i < n; i++) {
    uint32_t m = now - (uint32_t)(n - 1 - i);
    bool in = d.minAt && m <= d.minAt && m + MINUTES > d.minAt && now >= (uint32_t)(n - 1 - i);
    frames[i] = in ? d.minFrames[m % MINUTES] : 0;
    rssi[i] = in ? d.minRssi[m % MINUTES] : 0;
  }
}

static void peerAdd(Dev* d, uint16_t to) {
  size_t i = 0;
  for (; i < PEERS && d->peer[i].n && d->peer[i].addr != to; i++) {}
  if (i == PEERS) {   // full: the least used goes
    i = PEERS - 1;
    d->peer[i].addr = to;
    d->peer[i].n = 0;
  }
  if (!d->peer[i].n) d->peer[i].addr = to;
  if (d->peer[i].n < 65535) d->peer[i].n++;
  for (; i > 0 && d->peer[i].n > d->peer[i - 1].n; i--) {   // the busiest first
    Peer t = d->peer[i];
    d->peer[i] = d->peer[i - 1];
    d->peer[i - 1] = t;
  }
}

bool Monitor::addKnown(uint64_t ieee) {
  if (!ieee || isKnown(ieee)) return false;
  if (nKnown_ >= MAX_KNOWN) return false;
  known_[nKnown_++] = ieee;
  for (size_t i = 0; i < nDev_; i++)
    if (dev_[i].ieee == ieee) dev_[i].known = true;
  return true;
}

bool Monitor::removeKnown(uint64_t ieee) {
  for (size_t i = 0; i < nKnown_; i++)
    if (known_[i] == ieee) {
      known_[i] = known_[--nKnown_];
      for (size_t k = 0; k < nDev_; k++)
        if (dev_[k].ieee == ieee) dev_[k].known = false;
      return true;
    }
  return false;
}

void Monitor::learnAll() {
  for (size_t i = 0; i < nDev_; i++)
    if (dev_[i].ieee) addKnown(dev_[i].ieee);
}

const Dev* Monitor::findIeee(uint64_t ieee) const {
  const Dev* best = nullptr;
  for (size_t i = 0; i < nDev_; i++)
    if (dev_[i].ieee == ieee && (!best || dev_[i].lastS > best->lastS)) best = &dev_[i];
  return best;
}

uint16_t Monitor::myPan() const {
  if (cfg_.myPan != 0xFFFF) return cfg_.myPan;
  const Net* best = nullptr;
  for (size_t i = 0; i < nNet_; i++) {
    const Net& n = net_[i];
    if (myCh_ && n.ch != myCh_) continue;   // (1.5.6) a network surveyed on another channel is never ours
    if (!best || (n.hasCoordinator && !best->hasCoordinator) || (n.hasCoordinator == best->hasCoordinator && n.frames > best->frames))
      best = &n;
  }
  return best && (best->frames >= 3 || best->hasCoordinator) ? best->pan : 0xFFFF;
}

Net* Monitor::netOf(uint16_t pan, uint8_t ch, uint32_t s, bool make) {
  for (size_t i = 0; i < nNet_; i++)   // (1.5.6) a PAN on its channel: the same PAN ID elsewhere is another network
    if (net_[i].pan == pan && (!ch || net_[i].ch == ch)) return &net_[i];
  if (!make) return nullptr;
  Net* n;
  if (nNet_ < MAX_NET) {
    n = &net_[nNet_++];
  } else {   // full: the one heard longest ago goes
    n = &net_[0];
    for (size_t i = 1; i < nNet_; i++)
      if (net_[i].lastS < n->lastS) n = &net_[i];
  }
  memset(n, 0, sizeof *n);
  n->pan = pan;
  n->ch = ch;
  n->lastS = s;
  return n;
}

Dev* Monitor::devOf(uint16_t pan, uint16_t addr, uint32_t s, bool make) {
  for (size_t i = 0; i < nDev_; i++)
    if (dev_[i].pan == pan && dev_[i].addr == addr) return &dev_[i];
  if (!make) return nullptr;
  return alloc(pan, addr, s);
}

const char* netKindName(uint8_t k) { return k == NK_ZIGBEE ? "zigbee" : k == NK_THREAD ? "thread" : "unknown"; }

bool isLowpan(const uint8_t* p, size_t n) {
  if (!p || n < 2) return false;
  uint8_t b = p[0];
  return (b & 0xE0) == 0x60 ||   // IPHC (RFC 6282): 011xxxxx
         (b & 0xC0) == 0x80 ||   // mesh header: 10xxxxxx
         (b & 0xF8) == 0xC0 ||   // first fragment: 11000xxx
         (b & 0xF8) == 0xE0 ||   // next fragment: 11100xxx
         b == 0x41;              // an uncompressed IPv6 header
}

Dev* Monitor::devOfLong(uint16_t pan, uint64_t ieee, uint32_t s) {
  for (size_t i = 0; i < nDev_; i++)   // the device with that IEEE address on that PAN, by its short address if it has one
    if (dev_[i].pan == pan && dev_[i].ieee == ieee && dev_[i].addr != 0xFFFE) return &dev_[i];
  Dev* d = alloc(pan, ADDR_LONG, s);
  d->ieee = ieee;
  d->known = isKnown(ieee);
  return d;
}

const Dev* Monitor::findLong(uint16_t pan, uint64_t ieee) const {
  for (size_t i = 0; i < nDev_; i++)
    if (dev_[i].pan == pan && dev_[i].ieee == ieee && dev_[i].addr == ADDR_LONG) return &dev_[i];
  return nullptr;
}

Dev* Monitor::alloc(uint16_t pan, uint16_t addr, uint32_t s) {
  Dev* d;
  if (nDev_ < MAX_DEV) {
    d = &dev_[nDev_++];
  } else {   // full: (1.5.6) another network's device heard longest ago goes first, then an unknown one, then any
    d = nullptr;
    uint16_t my = myPan();
    for (int pass = 0; pass < 3 && !d; pass++)
      for (size_t i = 0; i < nDev_; i++) {
        bool may = pass == 2 || (pass == 1 ? !dev_[i].known : (my != 0xFFFF && dev_[i].pan != my));
        if (may && (!d || dev_[i].lastS < d->lastS)) d = &dev_[i];
      }
  }
  memset(d, 0, sizeof *d);
  d->pan = pan;
  d->addr = addr;
  d->firstS = d->lastS = s;
  d->rssiMin = 127;
  d->rssiMax = -128;
  d->pollTo = 0xFFFF;
  if (addr == 0x0000) d->role = R_COORDINATOR;
  return d;
}

void Monitor::alert(uint8_t kind, uint32_t s, uint16_t pan, uint16_t addr, uint64_t ieee, const char* text) {
  Alert& a = alerts_[(alertHead_ + nAlert_) % MAX_ALERTS];
  if (nAlert_ < MAX_ALERTS) nAlert_++;
  else alertHead_ = (alertHead_ + 1) % MAX_ALERTS;   // full: the oldest goes
  a.seq = ++alertSeq_;
  a.atS = s;
  a.kind = kind;
  a.pan = pan;
  a.addr = addr;
  a.ieee = ieee;
  snprintf(a.text, sizeof a.text, "%s", text);
}

size_t Monitor::alertsAfter(uint32_t after, Alert* out, size_t max) const {
  size_t k = 0;
  for (size_t i = 0; i < nAlert_ && k < max; i++) {
    const Alert& a = alerts_[(alertHead_ + i) % MAX_ALERTS];
    if (a.seq > after) out[k++] = a;
  }
  return k;
}

void Monitor::learnIeee(Dev* d, uint64_t ieee, uint32_t s) {
  if (!ieee || d->ieee == ieee) return;
  d->ieee = ieee;
  if (isKnown(ieee)) { d->known = true; return; }
  if (learning(s)) { addKnown(ieee); return; }
  d->known = false;
  if (d->pan != myPan()) return;   // another network's device: no alert
  char a[24], t[112];
  ieeeStr(ieee, a);
  snprintf(t, sizeof t, "A device not seen before: %s (0x%04x) on PAN 0x%04x", a, d->addr, d->pan);
  alert(K_NEW_DEVICE, s, d->pan, d->addr, ieee, t);
}

void Monitor::join(Dev* d, uint32_t s, const char* how) {
  d->joins++;
  if (!d->joinWinS || s - d->joinWinS > cfg_.stormWindowS) {
    d->joinWinS = s;
    d->joinWin = 0;
    d->stormSaid = false;
  }
  if (d->joinWin < 255) d->joinWin++;
  if (cfg_.stormJoins && d->joinWin >= cfg_.stormJoins && !d->stormSaid) {
    d->stormSaid = true;
    char a[24] = "", t[112];
    if (d->ieee) ieeeStr(d->ieee, a);
    snprintf(t, sizeof t, "%s%s0x%04x %s %u times in %u min: a weak link, a flat battery or a fault", a, *a ? " / " : "", d->addr,
             how, (unsigned)d->joinWin, (unsigned)(cfg_.stormWindowS / 60));
    alert(K_STORM, s, d->pan, d->addr, d->ieee, t);
  }
}

void Monitor::feed(const Frame& f) {
  frames_++;
  if (!f.fcsOk) { fcsBad_++; return; }
  // (1.5.6) traffic and airtime: of our channel only (not the networks surveyed elsewhere)
  bool home = !myCh_ || f.ch == myCh_;
  if (home) {
    winFrames_++;
    winAirUs_ += airtimeUs((size_t)f.n + 2);
  }
  Mac m;
  if (!parseMac(f.d, f.n, &m)) return;
  if (m.type < 6) byType_[m.type]++;
  if (m.type == F_ACK) {   // the acknowledgement of the frame that asked for one (same seq, within 3 ms)
    if (ackWait_ && m.seq == ackSeq_ && f.us - ackUs_ < 3000) {
      Dev* d = devOf(ackPan_, ackAddr_, f.s, false);
      if (d) d->acked++;
    }
    ackWait_ = false;
    return;
  }
  uint16_t pan = m.srcMode ? m.srcPan : m.dstPan;
  Net* n = pan != 0xFFFF ? netOf(pan, f.ch, f.s, true) : nullptr;
  if (n) {
    n->frames++;
    n->lastS = f.s;
    n->ch = f.ch;
    if (n->frames == 5 && home && cfg_.alertForeign && myPan() != 0xFFFF && pan != myPan()) {
      char t[112];
      snprintf(t, sizeof t, "Another Zigbee network on channel %u: PAN 0x%04x", (unsigned)f.ch, pan);
      alert(K_FOREIGN, f.s, pan, 0xFFFF, 0, t);
    }
  }
  Dev* d = nullptr;
  // (1.7.0) also a device heard by its long address only (Thread, a Zigbee rejoin): before, such frames made a network
  // without devices; an association request stays the joiner's (below)
  const bool longSrc = m.srcMode == A_EXT && m.src64 && !(m.type == F_CMD && m.cmd == 0x01);
  if ((m.srcMode == A_SHORT || longSrc) && pan != 0xFFFF) {
    d = m.srcMode == A_SHORT ? devOf(pan, m.src16, f.s, true) : devOfLong(pan, m.src64, f.s);
    if (d->frames && d->lastSeq == m.seq && f.us - d->lastUs < 100000u) d->retries++;   // sent again: no ack came
    d->lastSeq = m.seq;
    d->lastUs = f.us;
    if (!d->frames) { d->rssi8 = (int16_t)(f.rssi * 8); d->lqi = f.lqi; }
    else {
      d->rssi8 = (int16_t)(d->rssi8 + (f.rssi * 8 - d->rssi8) / 8);
      d->lqi = (uint8_t)(d->lqi + ((int)f.lqi - (int)d->lqi) / 8);
    }
    if (f.rssi < d->rssiMin) d->rssiMin = f.rssi;
    if (f.rssi > d->rssiMax) d->rssiMax = f.rssi;
    if (d->frames && f.s > d->lastS) {   // (1.5.4) the gap since its last frame (an hour at most counted)
      uint32_t g = f.s - d->lastS;
      d->gapSumS += g < 3600 ? g : 3600;
      d->gapN++;
    }
    ringAt(d, f.s, f.rssi);
    if (m.type == F_DATA) d->nData++;
    else if (m.type == F_CMD) d->nCmd++;
    else if (m.type == F_BEACON) d->nBeacon++;
    if (m.dstMode == A_SHORT && m.dst16 == BROADCAST) d->nBcast++;
    else if (m.dstMode == A_SHORT) peerAdd(d, m.dst16);
    if (m.type == F_CMD && m.cmd == 0x04 && m.dstMode == A_SHORT && m.dst16 != BROADCAST) {
      d->nPoll++;
      d->pollTo = m.dst16;   // a data request goes to its parent
    }
    d->frames++;
    d->bytes += f.n;
    if (d->silentSaid) d->silentSaid = false;
    d->lastS = f.s;
    if (m.srcMode == A_SHORT && m.src16 == 0x0000 && n) n->hasCoordinator = true;
    bool unicast = m.dstMode == A_EXT || (m.dstMode == A_SHORT && m.dst16 != BROADCAST);
    if (m.ackReq && unicast && m.srcMode == A_SHORT) {
      ackWait_ = true;
      ackSeq_ = m.seq;
      ackPan_ = pan;
      ackAddr_ = m.src16;
      ackUs_ = f.us;
      d->ackReq++;
    }
  }
  if (m.type == F_BEACON) {
    Beacon b;
    parseBeacon(m, f.d, f.n, &b);
    if (n) {
      n->beacons++;
      if (b.zigbee) {
        if (n->extPan && b.extPan && n->extPan != b.extPan && pan == myPan()) {
          char t[112];
          snprintf(t, sizeof t, "Two networks use PAN 0x%04x (different extended PAN IDs): a PAN ID conflict", pan);
          alert(K_PAN_CONFLICT, f.s, pan, 0xFFFF, 0, t);
        }
        if (!n->extPan) n->extPan = b.extPan;
      n->kind = NK_ZIGBEE;
        n->stackProfile = b.stackProfile;
      }
      if (b.permitJoin && !n->permitJoin) {
        n->permitJoin = true;
        n->permitS = f.s;
        if (pan == myPan()) {
          char t[112];
          snprintf(t, sizeof t, "PAN 0x%04x is open for joining (a router or the coordinator permits joins)", pan);
          alert(K_PERMIT, f.s, pan, d ? d->addr : 0xFFFF, 0, t);
        }
      } else if (b.permitJoin) {
        n->permitS = f.s;
      } else if (m.srcMode == A_SHORT && m.src16 == 0x0000) {
        n->permitJoin = false;   // the coordinator says it is closed
      }
    }
    if (d && b.zigbee) {   // (1.5.4) its room for joiners and its depth in the tree
      d->haveBeacon = true;
      d->routerRoom = b.routerCapacity;
      d->endRoom = b.endDeviceCapacity;
      d->depth = b.depth;
    }
    if (d && d->role != R_COORDINATOR) d->role = R_ROUTER;   // only routers and the coordinator send beacons
    return;
  }
  if (m.type == F_CMD) {
    if (m.cmd == 0x01) {   // association request: a device asks to join (from its IEEE address)
      uint64_t ieee = m.srcMode == A_EXT ? m.src64 : 0;
      uint16_t jp = m.dstPan;
      // the joiner has no short address yet: kept under 0xFFFE + its IEEE until it gets one
      Dev* j = nullptr;
      for (size_t i = 0; i < nDev_ && !j; i++)
        if (dev_[i].pan == jp && dev_[i].ieee == ieee && (ieee || dev_[i].addr == 0xFFFE)) j = &dev_[i];
      if (!j) {
        j = alloc(jp, 0xFFFE, f.s);
        j->ieee = ieee;
        j->known = isKnown(ieee);
      }
      if ((size_t)m.hdrLen + 1 < f.n) {   // (1.5.4) what it says of itself: router or not, mains, sleepy
        j->cap = f.d[m.hdrLen + 1];
        j->haveCap = true;
      }
      j->lastS = f.s;
      j->rssi8 = (int16_t)(f.rssi * 8);
      char a[24], t[112];
      ieeeStr(ieee, a);
      if (jp == myPan() || myPan() == 0xFFFF) {
        snprintf(t, sizeof t, "Join attempt by %s%s", a, j->known ? " (known)" : " (not seen before)");
        alert(K_JOIN, f.s, jp, 0xFFFE, ieee, t);
        if (!j->known && !learning(f.s)) {
          snprintf(t, sizeof t, "A device not seen before asks to join: %s", a);
          alert(K_NEW_DEVICE, f.s, jp, 0xFFFE, ieee, t);
          j->known = true;   // said once
          d = j;
        } else if (!j->known && learning(f.s)) {
          addKnown(ieee);
        }
      }
      join(j, f.s, "asked to join");
    } else if (m.cmd == 0x04 && d && d->role == R_UNKNOWN) {
      d->role = R_END_DEVICE;   // polls its parent: a sleepy end device
    } else if (m.cmd == 0x07 && cfg_.alertScan) {
      alert(K_SCAN, f.s, 0xFFFF, 0xFFFF, 0, "A beacon request: something looks for Zigbee networks");
    }
    return;
  }
  if (m.type == F_DATA && f.n > m.hdrLen) {
    const uint8_t* p = f.d + m.hdrLen;
    size_t pn = f.n - m.hdrLen;
    if (isGreenPower(p, pn)) { gp_++; return; }
    if (isLowpan(p, pn)) {   // (1.7.0) Thread: an IPv6 network, not Zigbee - its devices are counted, nothing more is read
      if (n) n->kind = NK_THREAD;
      return;
    }
    Nwk w;
    if (!parseNwk(p, pn, &w)) return;
    if (n && n->kind != NK_THREAD) n->kind = NK_ZIGBEE;
    if (d && w.hasSecSrc64) learnIeee(d, w.secSrc64, f.s);   // NWK security is per hop: the MAC sender's address
    if (d) {   // (1.5.4)
      if (w.security) d->nSecured++;
      else d->nPlain++;
      if (w.src16 != m.src16) d->nRelayed++;
      if (w.security && w.secParsed && (!w.hasSecSrc64 || w.secSrc64 == d->ieee || !d->ieee)) {
        d->nwkCounter = w.counter;
        d->keySeq = w.keySeq;
        d->haveCounter = true;
      }
    }
    if (w.hasSrc64 && pan != 0xFFFF) learnIeee(devOf(pan, w.src16, f.s, true), w.src64, f.s);
    if (d && w.src16 != m.src16 && d->role == R_UNKNOWN) d->role = R_ROUTER;   // it relays
    if (!w.security && w.type == N_CMD && w.cmd == 0x06 && pan != 0xFFFF) {
      Dev* r = devOf(pan, w.src16, f.s, true);
      if (w.hasSrc64) learnIeee(r, w.src64, f.s);
      char a[24] = "", t[112];
      if (r->ieee) ieeeStr(r->ieee, a);
      snprintf(t, sizeof t, "Rejoin request from 0x%04x%s%s (unsecured)", r->addr, *a ? " / " : "", a);
      alert(K_REJOIN, f.s, pan, r->addr, r->ieee, t);
      join(r, f.s, "rejoined");
    }
  }
}

void Monitor::tick(uint32_t s) {
  if (s - winS_ >= 60) {
    uint32_t span = s - winS_;
    perMin_ = (uint32_t)((uint64_t)winFrames_ * 60 / span);
    uint64_t pct = winAirUs_ * 100 / ((uint64_t)span * 1000000u);
    airPct_ = (uint8_t)(pct > 100 ? 100 : pct);
    winS_ = s;
    winFrames_ = 0;
    winAirUs_ = 0;
  }
  if (s == lastTickS_) return;
  lastTickS_ = s;
  uint16_t my = myPan();
  for (size_t i = 0; i < nNet_; i++)   // Zigbee permits joining for at most 254 s
    if (net_[i].permitJoin && s - net_[i].permitS > 260) net_[i].permitJoin = false;
  if (!cfg_.silentH) return;
  uint32_t lim = (uint32_t)cfg_.silentH * 3600u;
  for (size_t i = 0; i < nDev_; i++) {
    Dev& d = dev_[i];
    if (!d.known || !d.ieee || d.silentSaid || d.pan != my || d.addr == 0xFFFE || s - d.lastS < lim) continue;
    d.silentSaid = true;
    char a[24], t[112];
    ieeeStr(d.ieee, a);
    snprintf(t, sizeof t, "%s (0x%04x) has not been heard for %u h", a, d.addr, (unsigned)((s - d.lastS) / 3600));
    alert(K_SILENT, s, d.pan, d.addr, d.ieee, t);
  }
}

uint8_t nextOtherChannel(uint8_t c, uint8_t ours) {
  for (int k = 0; k < 16; k++) {
    c = (uint8_t)(c >= 26 || c < 11 ? 11 : c + 1);
    if (c != ours) return c;
  }
  return 0;
}

uint32_t surveyStepMs(uint16_t roundMin, uint32_t dwellMs) {
  uint32_t step = (uint32_t)roundMin * 60000u / 15u;
  return step < 2 * dwellMs ? 2 * dwellMs : step;
}

}  // namespace zbmon
}  // namespace gw
