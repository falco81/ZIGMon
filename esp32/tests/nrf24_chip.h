// A byte-level model of an nRF24L01+ on SPI for the native tests (esp32/tests/test_lightremote.cpp): the
// commands and registers of the datasheet, CE as a wire of its own, a microsecond clock, power-up (Tpd2stby),
// the 130 us RX/TX settling, RPD, the 3-deep RX FIFO, payloads on the air at a time and channel, and the
// faults the Light remotes module diagnoses:
//   ceWired false          CE does not reach the chip (SPI fine): it never receives nor sends
//   ceStuckHigh            pin 3 on 3.3 V: a TX FIFO payload goes without a CE pulse
//   rpdWorks false         an RPD-less clone (RPD always 0, packets still come)
//   rpdLatchOnly (default) RPD as the datasheet latches it: the value at the end of a receive period (CE low,
//                          or a packet), cleared when a period begins; read while CE is still high it is 0.
//                          That reproduces the user's chip under firmware 1.2.0-1.3.0, which read it with CE
//                          high: every channel 0, while the same chip read after CE low (their driver) works.
//   clone                  takes no SETUP_AW 0 (reads back 01)
// Bookkeeping the tests check: writesInRx (a register written while receiving), ceHighBeforeStandby (CE raised
// before Tpd2stby was over), shortPeriods (RPD read after a receive period under 170 us), drops (a packet lost to a full FIFO).
#pragma once

#include <stdint.h>
#include <string.h>

#include <vector>

struct Nrf24Chip {
  uint8_t reg[0x20];
  uint8_t p0[5], p1[5], tx[5];
  bool ce = false, csn = true;
  uint32_t now = 0;
  // faults
  bool ceWired = true, ceStuckHigh = false, rpdWorks = true, rpdLatchOnly = true, clone = false;
  // the air
  bool onAir[126];                         // a carrier on the channel all the time
  struct Burst { uint8_t ch; uint32_t from, to; };
  std::vector<Burst> bursts;               // a carrier on ch from..to (us)
  struct Air { uint32_t at; uint8_t ch, rate, aw; uint8_t addr[5]; uint8_t d[32]; uint8_t n; bool done; };
  std::vector<Air> air;                    // packets: addr in register order (aw bytes), heard if listening then
  uint32_t noiseEvery = 0;                 // promiscuous (SETUP_AW 0): a noise capture every n us of RX (0: none)
  bool noiseOnAirOnly = false;             // ... only while there is a carrier on the channel
  // state
  bool pwr = false;
  uint32_t pwrAt = 0, ceAt = 0, chAt = 0, cfgAt = 0;
  bool rpdLatch = false, lastShort = false;
  std::vector<std::vector<uint8_t>> rxq;   // the RX FIFO
  int txn = 0;
  bool txGoing = false;
  uint32_t txFrom = 0, ceHighTx = 0, noiseAcc = 0;
  int cmd = -1, idx = 0;
  // bookkeeping
  int writesInRx = 0, ceHighBeforeStandby = 0, shortPeriods = 0, drops = 0, sent = 0, spiBytes = 0, rpdReads = 0;
  uint8_t sentCh = 0;
  std::vector<uint8_t> sentData;

  Nrf24Chip() {
    memset(reg, 0, sizeof reg);
    memset(onAir, 0, sizeof onAir);
    reg[0x00] = 0x08; reg[0x01] = 0x3F; reg[0x02] = 0x03; reg[0x03] = 0x03; reg[0x04] = 0x03; reg[0x05] = 0x02;
    reg[0x06] = 0x0F; reg[0x07] = 0x0E;
    memset(p0, 0xE7, 5); memset(p1, 0xC2, 5); memset(tx, 0xE7, 5);
  }
  bool chipCe() const { return ceStuckHigh || (ceWired && ce); }
  bool standby(uint32_t t) const { return pwr && t - pwrAt >= 1500; }
  bool primRx() const { return reg[0] & 1; }
  uint8_t ch() const { return (uint8_t)(reg[5] > 125 ? 125 : reg[5]); }
  uint8_t rate() const { return (reg[6] & 0x20) ? 2 : (reg[6] & 0x08) ? 1 : 0; }
  uint32_t rxStart() const {
    uint32_t s = ceAt;
    if (chAt > s) s = chAt;
    if (cfgAt > s) s = cfgAt;
    if (pwrAt + 1500 > s) s = pwrAt + 1500;
    return s;
  }
  bool receiving(uint32_t t) const { return primRx() && chipCe() && standby(t) && t - rxStart() >= 130; }
  bool energy(uint8_t c, uint32_t t) const {
    if (onAir[c]) return true;
    for (const Burst& b : bursts)
      if (b.ch == c && t >= b.from && t < b.to) return true;
    return false;
  }
  bool rpdLive(uint32_t t) const { return rpdWorks && receiving(t) && t - rxStart() >= 170 && energy(ch(), t); }
  // the end of a receive period: RPD latched (as it is now)
  void endPeriod() {
    if (primRx() && chipCe() && standby(now)) {
      lastShort = now - rxStart() < 170;
      rpdLatch = rpdLive(now);
    }
  }
  void advance(uint32_t us) {
    for (uint32_t i = 0; i < us; i++) step();
  }
  void step() {
    now++;
    if (receiving(now)) {
      if (noiseEvery && reg[3] == 0 && (reg[2] & 1) && (!noiseOnAirOnly || energy(ch(), now)) && ++noiseAcc >= noiseEvery) {
        noiseAcc = 0;
        push(std::vector<uint8_t>(rxLen(), 0x00));
      }
      for (Air& a : air) {
        if (a.done || a.at != now) continue;
        a.done = true;
        if (a.ch != ch() || a.rate != rate() || !(reg[2] & 1)) continue;
        uint8_t aw = (uint8_t)(reg[3] == 0 ? 2 : reg[3] + 2);
        if (a.aw != aw || memcmp(a.addr, p0, aw) != 0) continue;
        std::vector<uint8_t> d(rxLen(), 0);
        for (uint8_t k = 0; k < rxLen() && k < a.n; k++) d[k] = a.d[k];
        push(d);
        rpdLatch = rpdWorks;   // latched on a valid packet
      }
    }
    // TX: PRIM_RX off, powered, CE high >= 10 us with a payload
    if (!primRx() && standby(now) && txn) {
      if (chipCe()) ceHighTx++;
      if (!txGoing && ceHighTx >= 10) { txGoing = true; txFrom = now; }
      if (txGoing && now - txFrom >= 130 + 300) {
        txn--; txGoing = false; ceHighTx = 0; sent++; sentCh = ch();
        reg[7] |= 0x20;
      }
    }
  }
  uint8_t rxLen() const { uint8_t n = (uint8_t)(reg[0x11] & 0x3F); return n < 1 ? 1 : n > 32 ? 32 : n; }
  void push(const std::vector<uint8_t>& d) {
    if (rxq.size() >= 3) { drops++; return; }
    rxq.push_back(d);
    reg[7] |= 0x40;
  }
  uint8_t status() const { return (uint8_t)((reg[7] & 0x70) | (rxq.empty() ? 0x0E : 0x00) | (txn >= 3 ? 1 : 0)); }
  void setCe(bool v) {
    if (v == ce) return;
    if (!v) endPeriod();
    ce = v;
    if (v) {
      ceAt = now;
      if (rpdLatchOnly) rpdLatch = false;   // a new receive period: nothing latched yet
      if (pwr && !standby(now)) ceHighBeforeStandby++;
    } else {
      ceHighTx = 0;
    }
  }
  void setCsn(bool v) { if (v == csn) return; csn = v; if (!v) { cmd = -1; idx = 0; } }
  uint8_t xfer(uint8_t b) {
    step();
    spiBytes++;
    if (csn) return 0xFF;
    if (cmd < 0) {
      cmd = b; idx = 0;
      if (b == 0xE1) { txn = 0; txGoing = false; }
      if (b == 0xE2) rxq.clear();
      return status();
    }
    int i = idx++;
    if ((cmd & 0xE0) == 0x00) return readReg((uint8_t)(cmd & 0x1F), i);
    if ((cmd & 0xE0) == 0x20) { writeReg((uint8_t)(cmd & 0x1F), i, b); return 0; }
    if (cmd == 0x61) {   // R_RX_PAYLOAD
      if (rxq.empty()) return 0;
      uint8_t v = i < (int)rxq.front().size() ? rxq.front()[i] : 0;
      if (i + 1 >= (int)rxq.front().size()) rxq.erase(rxq.begin());
      return v;
    }
    if (cmd == 0xA0) {   // W_TX_PAYLOAD
      if (i == 0) { if (txn < 3) txn++; sentData.clear(); }
      sentData.push_back(b);
      return 0;
    }
    return 0;
  }
  uint8_t readReg(uint8_t r, int i) {
    if (r == 0x0A) return p0[i % 5];
    if (r == 0x0B) return p1[i % 5];
    if (r == 0x10) return tx[i % 5];
    if (r == 0x07) return status();
    if (r == 0x09) {
      rpdReads++;
      if (lastShort && !receiving(now)) shortPeriods++;   // read after a period under 170 us
      bool v = rpdLatchOnly || !receiving(now) ? rpdLatch : rpdLive(now);
      return v ? 1 : 0;
    }
    if (r == 0x17)
      return (uint8_t)((txn == 0 ? 0x10 : 0) | (txn >= 3 ? 0x20 : 0) | (rxq.empty() ? 1 : 0) | (rxq.size() >= 3 ? 2 : 0));
    return reg[r];
  }
  void writeReg(uint8_t r, int i, uint8_t b) {
    if (i == 0 && primRx() && chipCe() && r != 0x07) writesInRx++;
    if (r == 0x0A) { if (i < 5) p0[i] = b; return; }
    if (r == 0x0B) { if (i < 5) p1[i] = b; return; }
    if (r == 0x10) { if (i < 5) tx[i] = b; return; }
    if (i) return;
    if (r == 0x07) { reg[7] = (uint8_t)(reg[7] & ~(b & 0x70)); return; }
    if (r == 0x03 && clone && b == 0) b = 1;
    if (r == 0x00) {
      bool up = b & 2;
      if (up && !pwr) { pwr = true; pwrAt = now; }
      if (!up) pwr = false;
      if ((b ^ reg[0]) & 1) { endPeriod(); cfgAt = now; }
    }
    if (r == 0x05) { endPeriod(); chAt = now; }
    if (r == 0x17 || r == 0x09 || r == 0x08) return;   // read-only
    reg[r] = b;
  }
};

// The driver's port on the model
struct ChipPort {
  Nrf24Chip* c;
  int breaths = 0;
  void select(bool on) { c->setCsn(!on); }
  uint8_t xfer(uint8_t b) { return c->xfer(b); }
  void ce(bool high) { c->setCe(high); }
  void waitUs(uint32_t us) { c->advance(us); }
  void breathe() { breaths++; c->advance(1000); }
};
