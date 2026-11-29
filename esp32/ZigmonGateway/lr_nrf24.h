// ZIGMon ESP32 Gateway - the Light remotes module's own nRF24L01+ driver (firmware 1.3.0, PROTOCOL.md 11.9).
// Portable: a template over a port (the SPI bus, CSN, CE, a microsecond wait), so that the native tests run it
// byte for byte against a model of the chip (esp32/tests/test_lightremote.cpp: Nrf24Chip) and the Arduino side
// (mod_lightremote.cpp: ArduinoPort) is a dozen lines.
//
// Why our own instead of RF24: it is modelled on the minimal driver a user proved on the very same board and
// wiring (ESP32-S3 + nRF24L01+, SPI 8 MHz mode 0, CE and CSN as plain GPIOs) - every register written with CE
// low, CE raised only once the set-up is complete, the chip's own timings waited for (Tpd2stby after PWR_UP,
// 130 us PLL settling + 40 us AGC before RPD means anything) and the Received Power Detector read the way the
// datasheet latches it: at the END of a receive period, after CE went low. Nothing is cached: every set-up writes
// every register it depends on, so a chip that browned out and reset in between comes back with the next one.
//
// The port P:
//   void select(bool on)       CSN low (and the SPI transaction begun) / CSN high (the transaction ended)
//   uint8_t xfer(uint8_t b)    one byte both ways
//   void ce(bool high)         the CE line
//   void waitUs(uint32_t us)   a busy wait
//   void breathe()             let the other tasks run (a long diagnostic)
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace gw {
namespace lr {
namespace nrf {

// registers (datasheet section 9)
enum : uint8_t {
  CONFIG = 0x00, EN_AA = 0x01, EN_RXADDR = 0x02, SETUP_AW = 0x03, SETUP_RETR = 0x04, RF_CH = 0x05, RF_SETUP = 0x06,
  STATUS = 0x07, OBSERVE_TX = 0x08, RPD = 0x09, RX_ADDR_P0 = 0x0A, RX_ADDR_P1 = 0x0B, TX_ADDR = 0x10, RX_PW_P0 = 0x11,
  FIFO_STATUS = 0x17, DYNPD = 0x1C, FEATURE = 0x1D
};
// commands
enum : uint8_t {
  C_R_REG = 0x00, C_W_REG = 0x20, C_R_RX_PAYLOAD = 0x61, C_W_TX_PAYLOAD = 0xA0, C_FLUSH_TX = 0xE1, C_FLUSH_RX = 0xE2,
  C_ACTIVATE = 0x50, C_NOP = 0xFF
};
static const uint8_t PRIM_RX = 0x01, PWR_UP = 0x02, CRCO = 0x04, EN_CRC = 0x08;
static const uint8_t DR_LOW = 0x20, DR_HIGH = 0x08;
static const uint8_t ST_RX_DR = 0x40, ST_TX_DS = 0x20, ST_MAX_RT = 0x10;
static const uint8_t FS_TX_FULL = 0x20, FS_TX_EMPTY = 0x10, FS_RX_FULL = 0x02, FS_RX_EMPTY = 0x01;
// timings (datasheet table 16 and section 6.4)
static const uint32_t T_POR_MS = 110;        // power on reset: 100 ms at most
static const uint32_t T_PWRUP_US = 5000;     // Tpd2stby: 1.5 ms (4.5 ms with a poor crystal); 5 ms as RF24 does
static const uint32_t T_SETTLE_US = 130;     // Tstby2a: standby to RX/TX (the PLL)
static const uint32_t T_RPD_US = 170;        // + 40 us AGC: RPD is right this long after CE high
static const uint32_t T_CE_PULSE_US = 15;    // >= 10 us (Thce)
static const uint32_t T_TX_WAIT_US = 2000;   // TX_DS within this after the pulse (32 bytes at 250 kbps: ~1.3 ms)
static const uint32_t SPI_HZ = 8000000;      // what the proven driver ran at (the chip takes 10 MHz)

// rate: lr::Rate (0 1 Mbps, 1 2 Mbps, 2 250 kbps); pa 0..3
inline uint8_t rfSetup(uint8_t rate, uint8_t pa) {
  uint8_t v = (uint8_t)((pa > 3 ? 3 : pa) << 1);
  if (rate == 1) v |= DR_HIGH;
  if (rate == 2) v |= DR_LOW;
  return v;
}

// A receive set-up: a channel, a rate, an address of aw bytes (2-5; 2 is the "illegal" SETUP_AW 0 of the
// promiscuous trick) in register order (least significant byte first: on the air addr[aw-1] goes first),
// fixed payloads of len bytes, CRC and auto-ack off, pipe 0 only.
struct Rx {
  uint8_t ch, rate, aw, len;
  uint8_t addr[5];
};

template <class P> class Driver {
 public:
  explicit Driver(P& p) : p_(p) {}
  P& port() { return p_; }
  uint8_t pa = 2;

  // ---- raw access ----
  uint8_t command(uint8_t c, const uint8_t* tx = nullptr, uint8_t* rx = nullptr, uint8_t n = 0) {
    p_.select(true);
    uint8_t st = p_.xfer(c);
    for (uint8_t i = 0; i < n; i++) {
      uint8_t v = p_.xfer(tx ? tx[i] : 0xFF);
      if (rx) rx[i] = v;
    }
    p_.select(false);
    return st;
  }
  uint8_t reg(uint8_t r) { uint8_t v = 0; command((uint8_t)(C_R_REG | r), nullptr, &v, 1); return v; }
  void regs(uint8_t r, uint8_t* b, uint8_t n) { command((uint8_t)(C_R_REG | r), nullptr, b, n); }
  void w(uint8_t r, uint8_t v) { command((uint8_t)(C_W_REG | r), &v, nullptr, 1); }
  void wn(uint8_t r, const uint8_t* b, uint8_t n) { command((uint8_t)(C_W_REG | r), b, nullptr, n); }
  uint8_t status() { return command(C_NOP); }
  void flushRx() { command(C_FLUSH_RX); }
  void flushTx() { command(C_FLUSH_TX); }
  void clearStatus() { w(STATUS, ST_RX_DR | ST_TX_DS | ST_MAX_RT); }
  void ceWrite(bool on) { p_.ce(on); ce_ = on; }
  bool ceHigh() const { return ce_; }
  void waitUs(uint32_t us) { p_.waitUs(us); }
  void breathe() { p_.breathe(); }
  bool plus() const { return plus_; }
  bool up() const { return pwr_; }

  // ---- bring-up ----
  // CE low, CSN high, then the SPI proven by writing and reading back (SETUP_AW, RF_CH, the 5-byte TX_ADDR),
  // the variant (RF_DR_LOW, 250 kbps, exists on the + only), and the chip powered up (CRC off, standby).
  // False (and why) when nothing or something wrong answers. The caller waited T_POR_MS after power-on.
  bool begin(char* why, size_t cap) {
    if (why && cap) why[0] = 0;
    ceWrite(false);
    p_.select(false);
    pwr_ = false;
    uint8_t st = status();
    for (uint8_t v : {(uint8_t)1, (uint8_t)2, (uint8_t)3}) {
      w(SETUP_AW, v);
      uint8_t r = (uint8_t)(reg(SETUP_AW) & 3);
      if (r != v) return fail(why, cap, st, "SETUP_AW", v, r);
    }
    for (uint8_t v : {(uint8_t)0x00, (uint8_t)0x2A, (uint8_t)0x55, (uint8_t)0x7D}) {
      w(RF_CH, v);
      uint8_t r = reg(RF_CH);
      if (r != v) return fail(why, cap, st, "RF_CH", v, r);
    }
    static const uint8_t pat[5] = {0xE7, 0x5A, 0xA5, 0x3C, 0xC3};
    uint8_t back[5] = {0};
    wn(TX_ADDR, pat, 5);
    regs(TX_ADDR, back, 5);
    if (memcmp(pat, back, 5)) return fail(why, cap, st, "TX_ADDR", pat[0], back[0]);
    w(RF_SETUP, 0x26);
    plus_ = (reg(RF_SETUP) & DR_LOW) != 0;
    // FEATURE writable: an nRF24L01 (not +) needs ACTIVATE first; then off again (fixed payloads)
    w(FEATURE, 0x04);
    if (reg(FEATURE) != 0x04) {
      uint8_t k = 0x73;
      command(C_ACTIVATE, &k, nullptr, 1);
    }
    w(FEATURE, 0);
    w(DYNPD, 0);
    w(EN_AA, 0);
    w(SETUP_RETR, 0);
    w(SETUP_AW, 3);
    w(RF_CH, 2);
    w(RF_SETUP, rfSetup(0, pa));
    powerUp(false);
    clearStatus();
    flushRx();
    flushTx();
    return true;
  }
  void powerDown() {
    ceWrite(false);
    w(CONFIG, 0);
    pwr_ = false;
  }

  // ---- receiving ----
  // The set-up r (CE low the whole time, every register it depends on), the RX FIFO flushed and STATUS
  // cleared, then CE high: the chip receives 130 us later.
  void listen(const Rx& r) {
    ceWrite(false);
    powerUp(true);
    w(EN_AA, 0);
    w(EN_RXADDR, 0x01);
    w(SETUP_AW, (uint8_t)(r.aw >= 3 ? r.aw - 2 : 0));
    w(SETUP_RETR, 0);
    w(RF_CH, r.ch > 125 ? 125 : r.ch);
    w(RF_SETUP, rfSetup(r.rate, pa));
    uint8_t a[5] = {0};
    memcpy(a, r.addr, r.aw > 5 ? 5 : r.aw);
    wn(RX_ADDR_P0, a, 5);   // the bytes past the width are ignored by the chip
    w(FEATURE, 0);
    w(DYNPD, 0);
    w(RX_PW_P0, (uint8_t)(r.len < 1 ? 1 : r.len > 32 ? 32 : r.len));
    clearStatus();
    flushRx();
    ceWrite(true);
    rx_ = r;
  }
  // Another channel of the same set-up: CE low, RF_CH, CE high (receives again 130 us later).
  void channel(uint8_t ch) {
    ceWrite(false);
    w(RF_CH, ch > 125 ? 125 : ch);
    ceWrite(true);
    rx_.ch = ch;
  }
  const Rx& listening() const { return rx_; }
  bool available() { return !(reg(FIFO_STATUS) & FS_RX_EMPTY); }
  // One payload (the length the set-up said) out of the RX FIFO, RX_DR cleared.
  void read(uint8_t* buf, uint8_t n) {
    command(C_R_RX_PAYLOAD, nullptr, buf, n);
    w(STATUS, ST_RX_DR);
  }

  // ---- the Received Power Detector ----
  // Anything above -64 dBm on ch during dwellUs: receive periods of T_RPD_US each (CE high, CE low, RPD read
  // as latched at CE low), as many as fit, any one of them. The chip is left in standby (CE low) on ch; the
  // caller is listening (listen()) - RPD needs PRIM_RX and PWR_UP.
  bool rpd(uint8_t ch, uint32_t dwellUs) {
    ceWrite(false);
    w(RF_CH, ch > 125 ? 125 : ch);
    rx_.ch = ch;
    bool hit = false;
    uint32_t spent = 0;
    do {
      ceWrite(true);
      p_.waitUs(T_RPD_US);
      ceWrite(false);
      hit = (reg(RPD) & 1) || hit;
      spent += T_RPD_US + 10;
    } while (spent + T_RPD_US <= dwellUs);
    return hit;
  }

  // ---- sending ----
  // TX mode (PRIM_RX off, CRC and auto-ack off, no retries), the address of aw bytes (3-5) as TX_ADDR.
  void txSetup(uint8_t rate, uint8_t aw, const uint8_t* addr) {
    ceWrite(false);
    powerUp(false);
    w(EN_AA, 0);
    w(EN_RXADDR, 0x01);
    if (aw < 3) aw = 3;
    if (aw > 5) aw = 5;
    w(SETUP_AW, (uint8_t)(aw - 2));
    w(SETUP_RETR, 0);
    w(RF_SETUP, rfSetup(rate, pa));
    w(FEATURE, 0);
    w(DYNPD, 0);
    uint8_t a[5] = {0};
    memcpy(a, addr, aw);
    wn(TX_ADDR, a, 5);
    clearStatus();
    flushTx();
    rx_.len = 0;
  }
  // One packet on ch: the payload into the TX FIFO with CE low (W_TX_PAYLOAD; the NOACK command would need
  // EN_DYN_ACK), a CE pulse, TX_DS polled. us: the pulse to TX_DS. False when it did not go.
  bool txOnce(uint8_t ch, const uint8_t* d, uint8_t n, uint32_t* us = nullptr) {
    ceWrite(false);
    w(RF_CH, ch > 125 ? 125 : ch);
    clearStatus();
    flushTx();
    command(C_W_TX_PAYLOAD, d, nullptr, n > 32 ? 32 : n);
    ceWrite(true);
    p_.waitUs(T_CE_PULSE_US);
    ceWrite(false);
    uint32_t t = T_CE_PULSE_US;
    bool ok = false;
    for (;;) {
      if (status() & ST_TX_DS) { ok = true; break; }
      if (t >= T_TX_WAIT_US) break;
      p_.waitUs(20);
      t += 20;
    }
    if (us) *us = t;
    clearStatus();
    if (!ok) flushTx();
    return ok;
  }

 private:
  // CONFIG: PWR_UP (and PRIM_RX for receiving), CRC off; Tpd2stby waited when it was powered down.
  void powerUp(bool rx) {
    w(CONFIG, (uint8_t)(PWR_UP | (rx ? PRIM_RX : 0)));
    if (!pwr_) {
      p_.waitUs(T_PWRUP_US);
      pwr_ = true;
    }
  }
  bool fail(char* why, size_t cap, uint8_t st, const char* what, uint8_t wrote, uint8_t read) {
    if (why && cap) {
      if (st == 0x00 || st == 0xFF)
        snprintf(why, cap, "STATUS reads %02X: MISO open/shorted or no 3.3 V", st);
      else
        snprintf(why, cap, "%s wrote %02X, read %02X: check SCK/MOSI/MISO", what, wrote, read);
    }
    return false;
  }

  P& p_;
  bool plus_ = false, pwr_ = false, ce_ = false;
  Rx rx_ = {};
};

}  // namespace nrf
}  // namespace lr
}  // namespace gw
