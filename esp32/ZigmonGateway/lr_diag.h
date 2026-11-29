// ZIGMon ESP32 Gateway - the Light remotes module's radio diagnostics (PROTOCOL.md 11.9.5): what
// the nRF24L01+ and the BLE scanner really hear, for a remote of an unknown protocol.
// Portable (no Arduino, no RF24, no NimBLE): unit-tested natively (esp32/tests/test_lightremote.cpp).
//
//  1. The nRF24's listening set-ups (the sniffer's "variants") and the order their registers are
//     written in, as templates over an RF24-like object, so the tests run the same sequence
//     against a register model of RF24 1.4.11 and check every register it leaves behind:
//       promisc_aa / promisc_55  Travis Goodspeed's promiscuous trick: SETUP_AW 0 (the datasheet's
//                                "illegal" value, a 2-byte address), the address 0x00AA / 0x0055
//                                (on the air "00 AA": the zeros a quiet channel demodulates to, then
//                                the end of a preamble), CRC off, auto-ack off on every pipe, no
//                                dynamic payloads, a fixed 32-byte payload, only pipe 1 open
//       xn297                    the XN297's preamble 71 0F 55 as a 3-byte address (what the
//                                multiprotocol module's XN297 dump does): the payload is the XN297's
//                                scrambled address and payload, aligned
//       pl_<family>              a Mi-Light family's PL1167 sync word, bit-reversed, as the address
//     plus the Received Power Detector sweep: CE low, RF_CH, CE high, >= 170 us (130 us PLL settling
//     + 40 us AGC), then RPD (> -64 dBm somewhere in the dwell).
//  2. Channel activity: RPD hits per channel, in a baseline window (nothing pressed) and while a
//     key is held; the channels that light up only while pressing are the remote's. Wi-Fi channels
//     and the BLE advertising channels are named so that they are not mistaken for it.
//  3. The targeted sniff's captures: a ring of raw payloads, grouped by their first bytes (a real
//     packet repeats; noise does not), the stable length of a group (where its captures stop
//     agreeing: the packet's end), the bytes that change between keys.
//  4. BLE bursts: any advertiser whose rate jumps (or that appears) while keys are pressed.
//  5. A learned remote's layout: which bytes are its id (the same in every key), which the
//     command, which count up, and a checksum if one of the common ones fits - so that a remote of
//     the same layout with a new id can be made and paired as one more remote.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lr_model.h"
#include "lr_proto.h"

namespace gw {
namespace lr {
namespace dg {

// ---- nRF24L01+ registers (datasheet section 9) ---------------------------------------------------
enum Reg : uint8_t {
  R_CONFIG = 0x00, R_EN_AA = 0x01, R_EN_RXADDR = 0x02, R_SETUP_AW = 0x03, R_SETUP_RETR = 0x04, R_RF_CH = 0x05,
  R_RF_SETUP = 0x06, R_STATUS = 0x07, R_OBSERVE_TX = 0x08, R_RPD = 0x09, R_RX_ADDR_P0 = 0x0A, R_RX_ADDR_P1 = 0x0B,
  R_TX_ADDR = 0x10, R_RX_PW_P0 = 0x11, R_RX_PW_P1 = 0x12, R_FIFO_STATUS = 0x17, R_DYNPD = 0x1C, R_FEATURE = 0x1D
};
static const uint8_t CFG_PRIM_RX = 0x01, CFG_PWR_UP = 0x02, CFG_CRCO = 0x04, CFG_EN_CRC = 0x08;
static const uint8_t RF_DR_LOW = 0x20, RF_DR_HIGH = 0x08;
static const uint8_t NCH = 126;                  // RF_CH 0-125: 2400-2525 MHz
static const uint16_t RPD_SETTLE_US = 170;       // CE high this long before RPD is valid

// ---- what the sniffer listens for ------------------------------------------------------------------
enum Var : uint8_t { V_AA = 0, V_55, V_XN297, V_PL0, V_PL1, V_PL2, V_PL3, V_COUNT };
const char* varName(int v);      // "promisc_aa", "promisc_55", "xn297", "pl_milight_rgb_cct", ...
const char* varLabel(int v);     // "promiscuous 00 AA", ...
struct Listen {
  uint8_t var, ch, rate, aw, len;
  uint8_t addr[5];               // register order (least significant byte first)
};
// The set-up of a variant on a channel and rate; false for a bad variant.
bool listenFor(int var, uint8_t ch, uint8_t rate, Listen* out);
// The nRF24 channel of a PL1167 channel: the LT8900/PL1167 is at 2402 + n MHz, the nRF24 at 2400 + n.
inline uint8_t plToNrf(uint8_t plCh) { return (uint8_t)(plCh + 2); }
// A Mi-Light variant's channels on the nRF24 (3), nullptr-free: false for the other variants.
bool varChannels(int var, uint8_t out[3]);

// The listening set-up through an RF24-like object R (RF24 1.4.x's API, plus setRate(uint8_t Rate)).
// The order matters: auto-ack off before CRC off (EN_CRC is forced on while any EN_AA bit is set),
// the address width before the address (RF24 writes as many address bytes as the width it holds),
// the FIFO flushed and STATUS cleared (startListening) before CE goes high.
template <class R> void applyListen(R& rf, const Listen& l) {
  rf.stopListening();              // CE low, PRIM_RX off: registers are written in standby
  rf.setAutoAck(false);            // EN_AA = 0 on every pipe
  rf.disableDynamicPayloads();     // DYNPD = 0, FEATURE = 0
  rf.disableCRC();                 // EN_CRC = 0
  rf.setRetries(0, 0);
  rf.setAddressWidth(l.aw);        // 2 -> SETUP_AW 0
  rf.setRate(l.rate);
  rf.setChannel(l.ch);
  rf.setPayloadSize(l.len);        // RX_PW_P0..5
  rf.closeReadingPipe(0);          // only pipe 1: pipe 0 would hear its own (reset or TX) address
  rf.openReadingPipe(1, l.addr);
  rf.flush_rx();
  rf.startListening();             // PRIM_RX, STATUS cleared, CE high (RX after 130 us)
}

// The registers applyListen leaves, as read back from the chip: 0 when all are right, else the
// number wrong and (why) the first one ("SETUP_AW reads 03, wrote 00").
template <class R> int verifyListen(R& rf, const Listen& l, char* why, size_t cap);

// One RPD sample on ch (the chip already listening, applyListen): CE low, the channel, CE high,
// at least RPD_SETTLE_US, RPD. R also has ceWrite(bool) and waitUs(uint32_t).
template <class R> bool rpdSample(R& rf, uint8_t ch, uint16_t dwellUs) {
  rf.ceWrite(false);
  rf.setChannel(ch);
  rf.ceWrite(true);
  rf.waitUs(dwellUs < RPD_SETTLE_US ? RPD_SETTLE_US : dwellUs);
  return rf.testRPD();
}

// ---- channel activity (RPD) ------------------------------------------------------------------------
enum Phase : uint8_t { PH_BASE = 0, PH_PRESS = 1 };
struct Activity {
  uint8_t phase;
  uint16_t sweeps[2];
  uint16_t hits[2][NCH];
  uint8_t level[NCH];            // live: a hit adds 96 (up to 255), each sweep takes a fifth away
  uint8_t next;                  // the next channel to sample
  uint32_t samples;
  void reset();
  void setPhase(uint8_t p);      // to the pressing window (or back, which starts the baseline anew)
  void sample(uint8_t ch, bool hit);   // a sweep ends with channel NCH-1
};
// hits per 1000 sweeps of a phase
uint16_t ratePm(const Activity& a, uint8_t phase, uint8_t ch);
enum ChFlag : uint8_t { CF_QUIET = 0, CF_BUSY, CF_MORE, CF_PRESS };
const char* flagName(int f);     // "quiet" "busy" "more" "press"
// CF_PRESS: (almost) nothing in the baseline, often while pressing - the remote's channel;
// CF_MORE: busy in the baseline too, much more while pressing; CF_BUSY: busy either way (Wi-Fi,
// BLE, a microwave); needs >= 3 pressing sweeps.
uint8_t chFlag(const Activity& a, uint8_t ch);
// The channels flagged CF_PRESS or CF_MORE, the strongest (press minus baseline) first.
size_t pressChannels(const Activity& a, uint8_t* out, size_t cap);

// ---- what else is on 2.4 GHz -------------------------------------------------------------------------
// Wi-Fi channel w (1-14) as nRF24 channels: its centre and +-11 MHz.
uint8_t wifiCentre(uint8_t w);
bool wifiCovers(uint8_t w, uint8_t ch);
// The BLE advertising channel (37-39) on nch, 0 if none: 2402, 2426, 2480 MHz.
uint8_t bleAdvAt(uint8_t ch);

// ---- "Test radio": SPI, CE and the transmitter, the receiver - end to end ----------------------------------
// "Found" (SPI answers) proves CSN, SCK, MOSI and MISO only; CE is never touched by it. So the test also
// sends one packet (CE pulsed: TX_DS proves CE, the PLL and the transmitter) and listens on the gateway's
// own Wi-Fi channel (RPD hits, and the promiscuous trick's noise "packets" a working receiver always
// demodulates). R is RF24-like as above, plus wreg(reg, value), startFastWrite(buf, len, multicast, startTx),
// flush_tx(), available(), read(buf, len) and breathe() (let the other tasks run: the test takes ~1.5 s).
static const uint8_t ST_RX_DR = 0x40, ST_TX_DS = 0x20, ST_MAX_RT = 0x10;
static const uint8_t FIFO_TX_FULL = 0x20, FIFO_TX_EMPTY = 0x10, FIFO_RX_EMPTY = 0x01;
static const uint16_t CE_PULSE_US = 15;      // >= 10 us (the datasheet's Thce)
static const uint16_t TX_SELF_US = 600;      // CE low this long first: a CE stuck high sends meanwhile (130 + ~310 us)
static const uint16_t TX_WAIT_US = 4000;     // TX_DS within this after the pulse
enum TxRes : uint8_t { TX_SKIP = 0, TX_OK, TX_NO_CE, TX_CE_HIGH, TX_LOST };
const char* txName(int r);       // "skipped" "ok" "no_ce" "ce_high" "lost"
struct TxTest {
  uint8_t res;                   // TxRes
  uint16_t us;                   // the pulse to TX_DS (or the time waited)
  uint8_t status, fifo;          // STATUS and FIFO_STATUS at the end
};

// One packet out: TX mode (auto-ack off, no retries, 1 Mbps, 5-byte address, channel ch), the payload into
// the TX FIFO with CE low, then a CE pulse, then STATUS polled for TX_DS. The listening is set up again by
// the caller (applyListen).
template <class R> void txTest(R& rf, uint8_t ch, TxTest* t) {
  static const uint8_t addr[5] = {0xE1, 0xF0, 0xF0, 0xF0, 0xF0};
  uint8_t pl[32];
  for (uint8_t i = 0; i < 32; i++) pl[i] = (uint8_t)(0x5A ^ i);
  t->res = TX_SKIP; t->us = 0; t->status = 0; t->fifo = 0;
  rf.stopListening();             // CE low, PRIM_RX off
  rf.setAutoAck(false);           // no ACK awaited: TX_DS as soon as it is sent
  rf.disableDynamicPayloads();
  rf.setRetries(0, 0);
  rf.setAddressWidth(5);
  rf.setRate(RATE_1M);
  rf.setChannel(ch);
  rf.setPayloadSize(32);
  rf.openWritingPipe(addr);
  rf.flush_tx();
  rf.wreg(R_STATUS, (uint8_t)(ST_RX_DR | ST_TX_DS | ST_MAX_RT));
  // into the TX FIFO, CE still low; W_TX_PAYLOAD (not the NOACK command: that needs EN_DYN_ACK, else the
  // chip drops the payload) - auto-ack is off on pipe 0, so TX_DS comes as soon as it is sent
  rf.startFastWrite(pl, 32, false, false);
  rf.waitUs(TX_SELF_US);
  uint8_t st = rf.reg(R_STATUS);
  if (st & ST_TX_DS) {
    t->res = TX_CE_HIGH;          // it went without our pulse: CE is high on its own
  } else {
    rf.ceWrite(true);
    rf.waitUs(CE_PULSE_US);
    rf.ceWrite(false);
    uint32_t us = CE_PULSE_US;
    for (;;) {
      st = rf.reg(R_STATUS);
      if ((st & ST_TX_DS) || us >= TX_WAIT_US) break;
      rf.waitUs(50);
      us += 50;
    }
    t->us = (uint16_t)us;
  }
  t->status = st;
  t->fifo = rf.reg(R_FIFO_STATUS);
  if (t->res != TX_CE_HIGH) t->res = (st & ST_TX_DS) ? TX_OK : !(t->fifo & FIFO_TX_EMPTY) ? TX_NO_CE : TX_LOST;
  rf.flush_tx();
  rf.wreg(R_STATUS, (uint8_t)(ST_RX_DR | ST_TX_DS | ST_MAX_RT));
}

// Promiscuous noise "packets" on ch in dwellUs (the chip already listening, applyListen with V_AA):
// a working receiver demodulates noise into a capture now and then - an RPD-less clone too.
template <class R> uint16_t noiseSample(R& rf, uint8_t ch, uint16_t dwellUs) {
  rf.ceWrite(false);
  rf.setChannel(ch);
  rf.flush_rx();
  rf.ceWrite(true);
  uint8_t b[32];
  uint16_t n = 0;
  for (uint32_t us = 0; us < dwellUs; us += 100) {
    while (n < 0xFFFF && rf.available()) { rf.read(b, 32); n++; }
    rf.waitUs(100);
  }
  while (n < 0xFFFF && rf.available()) { rf.read(b, 32); n++; }
  return n;
}

// The receiver: RPD sampled across ch from..to (dwellUs each; kick(i) before each sample lets the
// gateway's own Wi-Fi send something), then the promiscuous trick on each channel for slotUs, counting captures.
struct RxProbe {
  uint8_t from, to;
  uint16_t samples, rpdHits;
  uint32_t pkts, listenUs;
};
template <class R, class K> void rxProbe(R& rf, uint8_t from, uint8_t to, uint16_t samples, uint16_t dwellUs, uint16_t slotUs, K kick,
                                         RxProbe* p) {
  if (to >= NCH) to = NCH - 1;
  if (from > to) from = to;
  p->from = from; p->to = to; p->samples = samples; p->rpdHits = 0; p->pkts = 0; p->listenUs = 0;
  Listen l;
  listenFor(V_AA, from, RATE_1M, &l);
  applyListen(rf, l);
  uint8_t n = (uint8_t)(to - from + 1);
  for (uint16_t i = 0; i < samples; i++) {
    kick(i);
    if (rpdSample(rf, (uint8_t)(from + i % n), dwellUs)) p->rpdHits++;
    if ((i & 31) == 31) rf.breathe();
  }
  for (uint16_t c = from; c <= to; c++) {
    kick(c);
    p->pkts += noiseSample(rf, (uint8_t)c, slotUs);
    p->listenUs += slotUs;
    rf.breathe();
  }
}

// What the receiver test says: with the gateway's own Wi-Fi on the air an RPD hit is certain on a working
// chip; noise captures without any RPD hit are an RPD-less clone; neither is a deaf receiver.
enum RxVerdict : uint8_t { RXV_SKIP = 0, RXV_OK, RXV_NO_RPD, RXV_DEAF, RXV_OK_NOWIFI, RXV_DEAF_NOWIFI };
const char* rxvName(int v);      // "skipped" "ok" "no_rpd" "deaf" "ok_no_wifi" "deaf_no_wifi"
uint8_t rxVerdict(bool ownWifi, uint32_t rpdHits, uint32_t pkts);

// Channel activity's measure: RPD hits, or (an RPD-less clone) noise captures per channel.
enum Measure : uint8_t { MS_RPD = 0, MS_NOISE = 1 };
inline uint8_t measureFor(uint8_t rxv) { return rxv == RXV_NO_RPD ? MS_NOISE : MS_RPD; }
const char* measureName(int m);  // "rpd" "noise"
// One channel activity sample by the measure: an RPD hit, or at least one noise capture in the dwell.
template <class R> bool actSample(R& rf, uint8_t measure, uint8_t ch, uint16_t dwellUs) {
  return measure == MS_NOISE ? noiseSample(rf, ch, dwellUs < 1000 ? 1000 : dwellUs) > 0 : rpdSample(rf, ch, dwellUs);
}

struct RadioTest {
  bool done, spi, plus;
  char spiText[112];             // found on ..., or the problem
  TxTest tx;
  uint8_t txCh;
  bool wifi;                     // the gateway's own Wi-Fi was up (a station, connected)
  uint8_t wifiCh;
  RxProbe rx;
  uint8_t rxv;                   // RxVerdict
  int8_t ce;                     // the CE GPIO
};
// The channels the receiver test listens on: the own Wi-Fi channel's centre +-10 MHz, else all of them.
void rxBand(bool wifi, uint8_t wifiCh, uint8_t* from, uint8_t* to);
enum Level : uint8_t { LV_OK = 0, LV_WARN, LV_FAIL, LV_SKIP };
const char* levelName(int l);    // "ok" "warn" "fail" "skip"
static const int N_STEPS = 4;    // spi, ce_tx, rx, power
const char* stepName(int s);     // "spi" "ce_tx" "rx" "power"
const char* stepLabel(int s);    // "SPI", "CE and transmitter", "Receiver", "Power supply"
// A step's words and level
uint8_t testStep(const RadioTest& t, int s, char* buf, size_t cap);
// The one line (the first failing step, else the first warning, else all well); true when nothing fails
bool testSummary(const RadioTest& t, char* buf, size_t cap);

// Channel activity heard nothing at all: every channel 0 in both windows after the baseline (>= 10
// sweeps), the own Wi-Fi's channels included - a deaf receiver, not a quiet band.
static const uint16_t SILENT_SWEEPS = 10;
bool allSilent(const Activity& a);

// ---- the targeted sniff: raw captures --------------------------------------------------------------------
static const size_t N_RAW = 64, N_GROUP = 16, PREFIX = 6;
struct Raw {
  uint32_t n;                    // 0 = empty
  uint32_t ms;
  uint8_t ch, rate, var, phase;
  bool rpd;
  uint8_t len;
  uint8_t d[32];
};
struct RawRing {
  Raw r[N_RAW];
  uint32_t next;                 // the n of the next capture
  void reset();
  const Raw& add(uint32_t ms, uint8_t ch, uint8_t rate, uint8_t var, uint8_t phase, bool rpd, const uint8_t* d, uint8_t len);
};
struct Group {
  uint32_t n;                    // the newest capture's n (its id)
  uint8_t var, rate;
  uint8_t chMask[16];            // the channels it was heard on
  uint16_t count, press, base;   // captures, while pressing, in the baseline
  uint8_t stable;                // bytes its captures agree on from the start (32 with one capture)
  uint8_t len;
  uint8_t d[32];                 // the newest capture
};
// The groups of the ring (same variant, rate and first PREFIX bytes), the most captures first.
size_t groupRaw(const RawRing& ring, Group* out, size_t cap);
// A group is a real packet (not noise): heard at least twice and while pressing.
inline bool groupReal(const Group& g) { return g.count >= 2 && g.press >= 1 && g.stable >= PREFIX; }

// Counts per variant and rate in each window, for "heard something it could not decode".
struct VarCounts {
  uint32_t n[2][V_COUNT][3];
  uint32_t ms[2];                // time spent listening in each window
  void reset();
};

// The bytes (bit i: byte i, the first `len`) that differ between the packets; 0 for fewer than 2.
uint32_t changeMask(const uint8_t* const* p, size_t n, size_t len);

// An XN297 capture (the bytes after its preamble) descrambled for an address of aw bytes: the
// address bytes xored with the table, the payload's also bit-reversed (the XN297 sends them LSB first).
void xn297Descramble(const uint8_t* in, size_t n, uint8_t aw, uint8_t* out);

// ---- BLE bursts -----------------------------------------------------------------------------------------
static const size_t N_BLE = 24;
struct BleDev {
  uint32_t n;                    // 0 = empty; its id
  uint8_t mac[6];
  uint8_t addrType;
  int8_t rssi, rssiMax;
  uint16_t cnt[2];               // adverts in the baseline, while pressing
  uint32_t first, last;          // ms
  uint8_t len;
  uint8_t data[31];
  uint8_t np;                    // distinct payloads kept, newest first
  uint8_t plen[4];
  uint8_t pl[4][31];
};
struct BleBursts {
  BleDev d[N_BLE];
  uint8_t phase;
  uint32_t startMs, pressMs;     // the baseline began, the pressing window began (0: not yet)
  uint32_t nextN;
  uint32_t adverts;
  void reset(uint32_t now);
  void setPhase(uint8_t p, uint32_t now);
  void add(const uint8_t mac[6], uint8_t addrType, int8_t rssi, const uint8_t* data, size_t len, uint32_t now);
};
// A burst: an advertiser that appeared while pressing (>= 3 adverts, none in the baseline) or whose
// rate while pressing is at least 3x its baseline rate and 2/s more.
bool isBurst(const BleBursts& b, const BleDev& d, uint32_t now);
// adverts per 10 s in a window
uint32_t rate10s(const BleBursts& b, const BleDev& d, uint8_t phase, uint32_t now);
const BleDev* bleDev(const BleBursts& b, uint32_t n);

// ---- a learned remote's layout ---------------------------------------------------------------------------
enum Check : uint8_t { CK_NONE = 0, CK_SUM8, CK_XOR8, CK_NEGSUM8, CK_CRC8, CK_CRC16, CK_CRC16LE, CK_COUNT };
const char* checkName(int c);    // "none" "sum8" "xor8" "negsum8" "crc8" "crc16" "crc16le"
int parseCheck(const char* s);
// The checksum of p[from..at) of kind c (1 or 2 bytes), the CRC-8 poly 0x07, the CRC-16 CCITT-FALSE.
uint16_t checkOf(int c, const uint8_t* p, size_t from, size_t at);
inline size_t checkBytes(int c) { return c == CK_CRC16 || c == CK_CRC16LE ? 2 : c ? 1 : 0; }
// Puts the checksum in place (at); nothing for CK_NONE or one that does not fit.
void putCheck(int c, uint8_t* p, size_t len, uint8_t from, uint8_t at);
bool checkOk(int c, const uint8_t* p, size_t len, uint8_t from, uint8_t at);

struct Layout {
  uint8_t len;
  uint32_t same;                 // bytes equal in every key
  uint32_t cmd;                  // bytes that differ between keys (not the counter, not the checksum)
  int8_t counter;                // -1: none
  uint8_t idFrom, idLen;         // the suggested id: the longest run of equal bytes (0 len: none)
  uint8_t check;                 // Check
  uint8_t checkFrom, checkAt;
};
// The layout of n keys' packets of the same length (n >= 2; counters: per key, -1 for none).
bool analyseLayout(const uint8_t* const* p, const int8_t* counters, size_t n, size_t len, Layout* out);
// A key's packet with a new id (idLen bytes at idFrom) and its checksum recomputed.
void withId(const Layout& l, const uint8_t* in, const uint8_t* id, uint8_t* out);

}  // namespace dg
}  // namespace lr
}  // namespace gw

// ---- the template's body ---------------------------------------------------------------------------------
#include <stdio.h>
#include <string.h>
namespace gw {
namespace lr {
namespace dg {
template <class R> int verifyListen(R& rf, const Listen& l, char* why, size_t cap) {
  int bad = 0;
  if (why && cap) why[0] = 0;
  auto want = [&](const char* name, uint8_t got, uint8_t exp) {
    if (got == exp) return;
    if (!bad && why) snprintf(why, cap, "%s reads %02x, wrote %02x", name, got, exp);
    bad++;
  };
  uint8_t cfg = rf.reg(R_CONFIG);
  want("CONFIG.EN_CRC", (uint8_t)(cfg & CFG_EN_CRC), 0);
  want("CONFIG.PRIM_RX|PWR_UP", (uint8_t)(cfg & (CFG_PRIM_RX | CFG_PWR_UP)), (uint8_t)(CFG_PRIM_RX | CFG_PWR_UP));
  want("EN_AA", rf.reg(R_EN_AA), 0);
  want("EN_RXADDR", rf.reg(R_EN_RXADDR), 0x02);
  want("SETUP_AW", rf.reg(R_SETUP_AW), (uint8_t)(l.aw - 2));
  want("RF_CH", rf.reg(R_RF_CH), l.ch);
  uint8_t dr = (uint8_t)(rf.reg(R_RF_SETUP) & (RF_DR_LOW | RF_DR_HIGH));
  want("RF_SETUP.RF_DR", dr, l.rate == RATE_250K ? RF_DR_LOW : l.rate == RATE_2M ? RF_DR_HIGH : 0);
  want("RX_PW_P1", rf.reg(R_RX_PW_P1), l.len);
  want("DYNPD", rf.reg(R_DYNPD), 0);
  uint8_t a[5] = {0};
  rf.regs(R_RX_ADDR_P1, a, l.aw);
  for (uint8_t i = 0; i < l.aw; i++) want("RX_ADDR_P1", a[i], l.addr[i]);
  return bad;
}
}  // namespace dg
}  // namespace lr
}  // namespace gw
