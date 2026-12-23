// ZIGMon ESP32 Gateway - the serial protocol to the EFR32 running the ZIGMon radio firmware
// (PROTOCOL.md section 14; the EFR32's side is efr32/src/zr_proto.h, whose numbers these mirror -
// esp32/tests/test_efr32.cpp checks that they agree and that both sides' frames decode on the other).
// Portable: no Arduino.
//
// A frame on the wire: COBS(type seq payload crc16) 0x00. CRC-16/CCITT-FALSE over type, seq, payload.
// Requests (0x01-0x7F) are answered with type | 0x80 and the same seq, the first payload byte a status;
// events (0xC0-0xFF) come unasked with their own counting seq.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace efr {

static const uint32_t BAUD = 460800;
static const uint32_t TIMEOUT_MS = 120;
static const uint8_t RETRIES = 3;
static const size_t MAX_PAYLOAD = 250;
static const size_t MAX_RAW = 2 + MAX_PAYLOAD + 2;
static const size_t MAX_WIRE = MAX_RAW + MAX_RAW / 254 + 2;
static const uint8_t PROTO_VERSION = 1;

enum Type : uint8_t {
  PING = 0x01, INFO = 0x02, SET_RADIO = 0x03, STOP = 0x04, UART = 0x05,
  BLE_SCAN = 0x10, BLE_ADV = 0x11, BLE_ADV_STOP = 0x12,
  GFSK_CFG = 0x20, GFSK_RX = 0x21, GFSK_TX = 0x22,
  ENERGY = 0x30, SELFTEST = 0x31,
  // (ZIGMon radio 1.1.2) 0x40 / 0x41 in 1.1.0 and 1.1.1, whose answers (0xC0 / 0xC1) read as events: never sent to them
  ZB_RX = 0x38, RANGE = 0x39,
  ZB_BEACON = 0x3A,   // (ZIGMon radio 1.1.4) u8 ch (11..26): one beacon request there
  EV_BOOT = 0xC0, EV_ADV = 0xC1, EV_TXDONE = 0xC2, EV_GFSK = 0xC3, EV_ENERGY = 0xC4, EV_LOG = 0xC5,
  EV_ZB = 0xC6, EV_ADV_EXT = 0xC7, EV_RANGE = 0xC8,   // (ZIGMon radio 1.1.0)
  EV_BUSY = 0xC9,   // (ZIGMon radio 1.1.1) a full sweep's busy %, apart from its EV_ENERGY
};
inline uint8_t answerOf(uint8_t t) { return (uint8_t)(t | 0x80); }
inline bool isEvent(uint8_t t) { return t >= 0xC0; }
inline bool isRequest(uint8_t t) { return t <= 0x3F; }   // its answer is never an event's type

enum Status : uint8_t { ST_OK = 0, ST_BAD_LEN, ST_BAD_ARG, ST_UNSUPPORTED, ST_BUSY, ST_RADIO, ST_UNKNOWN };
const char* statusName(int st);   // "ok", "bad length", ... ; "no answer" for -1

enum Cap : uint16_t {
  CAP_BLE_RX = 0x0001, CAP_BLE_TX = 0x0002, CAP_GFSK = 0x0004, CAP_ENERGY = 0x0008,
  CAP_250K = 0x0010, CAP_2M = 0x0020, CAP_FLOW = 0x0040, CAP_TEMP = 0x0080,
  // (ZIGMon radio 1.1.0)
  CAP_OCCUPANCY = 0x0200, CAP_BLE_EXT = 0x0400, CAP_BLE_CODED = 0x0800,
  // (ZIGMon radio 1.1.2) ZB_RX and RANGE at their new types; 1.1.0 / 1.1.1's 0x0100 and 0x1000 are not used
  CAP_ZB_RX = 0x2000, CAP_RANGE = 0x4000,
  // (ZIGMon radio 1.1.4) ZB_BEACON: one standard beacon request on an 802.15.4 channel
  CAP_BEACON_REQ = 0x8000,
};
static const size_t INFO_BASE_LEN = 1 + 3 + 2 + 4 + 2 + 2 + 1 + 1 + 4 * 5 + 1 + 4 + 1 + 1 + 4 + 2;
// (ZIGMon radio 1.0.1) INFO's extension after the base (zr_proto.h); a 1.0.0 radio sends the base only
static const size_t INFO_EXT_LEN = 13 + 4 * 10 + 2;
static const size_t INFO_LEN = INFO_BASE_LEN + INFO_EXT_LEN;
static const size_t INFO_EXT2_LEN = 1 + 4 * 7 + 1;   // (ZIGMon radio 1.1.0) the second extension
static const size_t INFO_EXT3_LEN = 1 + 1 + 4 * 7;   // (ZIGMon radio 1.1.1) the third: what ended the run before
static const size_t INFO_EXT4_LEN = 1 + 2 + 4 * 4;   // (ZIGMon radio 1.1.5) the fourth: the memory
// (1.1.1) what ended the radio's run before this one (efr32/src/zr_proto.h ZR_CRASH_*)
enum { CRASH_NONE = 0, CRASH_HARD = 1, CRASH_MEM = 2, CRASH_BUS = 3, CRASH_USAGE = 4, CRASH_SECURE = 5, CRASH_WATCHDOG = 6 };
static const int16_t TX_UNSET = 0x7FFF;           // tx_ddbm: no power set (or one the radio did not take)
static const size_t SELFTEST_LEN = 1 + 1 + 2 + 2 + 1 + 1 + 1 + 1 + 1 + 2 + 4 + 4 + 1;
static const size_t SELFTEST_EXT_LEN = 2;          // (ZIGMon radio 1.0.2) u8 rx_step, u8 tx_step
// the radio set-up's steps (zr_proto.h ZR_STEP_*): INFO's rail_init, last_error's step, SELFTEST's rx/tx step
static const uint8_t STEP_CONFIG_CHANNELS = 5, STEP_START_RX = 8, STEP_BLE_PHY = 10, STEP_RAIL_INIT = 14, STEP_LAST = 19;
static const uint8_t PIN_NONE = 0xFF;
static const uint8_t CH_MAX = 83;          // 2400 + 83 MHz
static const uint8_t MAX_FILTERS = 8;
static const uint8_t MAX_GFSK_CH = 16;
static const uint8_t MAX_GFSK_LEN = 64;
static const uint8_t MAX_ADV_DATA = 31;
static const uint8_t ADV_SLOTS = 2;
static const uint8_t SWEEP_MAX = 84;
// (ZIGMon radio 1.1.0)
static const uint8_t ZB_CH_MIN = 11, ZB_CH_MAX = 26;
static const uint8_t MAX_ZB_CH = 16;
static const uint8_t MAX_ZB_FRAME = 125;     // an MPDU without its FCS
static const uint8_t MAX_EXT_DATA = 229;
static const uint8_t PHY_1M = 1, PHY_2M = 2, PHY_CODED = 3;
// pin discovery (14.2): the square waves the ESP32 drives on each line, Hz
static const uint32_t DISC_HZ_RX = 1000, DISC_HZ_TX = 2000, DISC_HZ_CTS = 4000, DISC_HZ_RTS = 8000;

// ---- framing ---------------------------------------------------------------------------------------
uint16_t crc16(const uint8_t* p, size_t n, uint16_t crc = 0xFFFF);
size_t cobsEncode(const uint8_t* in, size_t n, uint8_t* out, size_t cap);
size_t cobsDecode(const uint8_t* in, size_t n, uint8_t* out, size_t cap);
size_t frameBuild(uint8_t type, uint8_t seq, const uint8_t* payload, size_t n, uint8_t* out, size_t cap);

struct Frame {
  uint8_t type, seq, len;
  uint8_t payload[MAX_PAYLOAD];
};

class Decoder {
 public:
  // true when b completed a valid frame (in f)
  bool feed(uint8_t b, Frame& f);
  void reset() { n_ = 0; over_ = false; }
  uint32_t bad() const { return bad_; }
  uint32_t zeros() const { return zeros_; }   // delimiters seen (a sign that COBS frames come)

 private:
  uint8_t enc_[MAX_WIRE];
  uint16_t n_ = 0;
  bool over_ = false;
  uint32_t bad_ = 0, zeros_ = 0;
};

// ---- request payloads (return the length written; 0 when it does not fit or is invalid) --------------
struct BleScan {
  bool on;
  uint8_t chmask;        // bit 0: 37, 1: 38, 2: 39
  uint16_t dwellMs;
  int8_t rssiMin;
  uint16_t dedupMs;
  uint8_t nf;
  uint8_t flen[MAX_FILTERS];
  uint8_t fpre[MAX_FILTERS][6];
  uint8_t ext;           // (1.1.0) bit 0 follow extended advertising, bit 1 the coded PHY too; sent only when not 0
};
size_t buildBleScan(const BleScan& s, uint8_t* out, size_t cap);

struct BleAdv {
  uint8_t slot, chmask;
  uint16_t intervalMs, count;
  uint8_t addrType;      // 0 public, 1 random
  uint8_t mac[6];
  uint8_t pdu;           // 2 ADV_NONCONN_IND, 6 ADV_SCAN_IND, 0 ADV_IND
  uint8_t n;
  uint8_t data[MAX_ADV_DATA];
};
size_t buildBleAdv(const BleAdv& a, uint8_t* out, size_t cap);

struct GfskCfgReq {
  uint8_t rate;          // 0 250k, 1 1M, 2 2M
  uint32_t dev;
  uint8_t syncBits;
  uint32_t sync;
  uint8_t len, flags;
  uint16_t preamble;
};
size_t buildGfskCfg(const GfskCfgReq& c, uint8_t* out, size_t cap);
size_t buildGfskRx(uint16_t dwellMs, const uint8_t* ch, uint8_t n, uint8_t* out, size_t cap);
size_t buildGfskTx(uint16_t repeats, uint16_t gapUs, const uint8_t* ch, uint8_t nch, const uint8_t* d, uint8_t n,
                   uint8_t* out, size_t cap);
// busyDbm (ZIGMon radio 1.1.0): 0 none; else the sweeps carry each bin's busy % (sent only when not 0)
size_t buildEnergy(bool on, uint8_t start, uint8_t stop, uint8_t step, uint16_t dwellUs, uint16_t periodMs, uint8_t* out,
                   size_t cap, int8_t busyDbm = 0);
// (ZIGMon radio 1.1.0) 802.15.4 receive: channels 11..26; badFcs: frames whose FCS failed too
size_t buildZbRx(bool on, uint16_t dwellMs, const uint8_t* ch, uint8_t n, bool badFcs, uint8_t* out, size_t cap);
// (ZIGMon radio 1.1.0) the range test: mode 0 off, 1 send, 2 answer, 3 listen
size_t buildRange(uint8_t mode, uint8_t ch, uint16_t count, uint16_t intervalMs, const uint8_t id[4], const uint8_t peer[4],
                  uint8_t* out, size_t cap);
size_t buildSetRadio(int16_t ddbm, uint8_t antenna, uint8_t* out, size_t cap);

// ---- answers and events ------------------------------------------------------------------------------
struct Info {
  uint8_t proto, ver[3];
  uint16_t caps;
  uint32_t uptimeS;
  int16_t tempC10;       // 0x7FFF unknown
  int16_t txDdbm;
  uint8_t antenna, active;
  uint32_t rxAdv, rxGfsk, tx, dropped, badFrames;
  uint8_t radioErr;
  uint8_t pins[4];       // rx, tx, rts, cts: port << 4 | pin
  uint8_t flow, resetCause;
  uint32_t part;
  uint16_t flashKb;
  // (1.0.1) the extension (hasExt false from a 1.0.0 radio: all 0 then)
  bool hasExt;
  uint8_t railInit, calStatus, paStatus, powerStatus, antStatus, rfPath, rxStatus, radioState, hfxo, cpuMhz;
  uint8_t bootBasepri, bootPrimask;
  uint32_t rxStarts, rxPackets, rxCrc, rxLost, rssiValid, railEvents, filtered, dupes, notAdv, lastError;
  int16_t txActual;
  // (ZIGMon radio 1.1.0) the second extension (hasExt2 false before: all 0)
  bool hasExt2;
  uint32_t rxZb, zbFcsBad, rxExt, extPartial, auxScheduled, auxMissed, rtSent;
  uint8_t blePhy;
  // (ZIGMon radio 1.1.1) the third: what ended the run before (CRASH_*), where, and what the main loop was doing
  bool hasCrash;
  struct Crash { uint8_t kind; uint32_t pc, lr, cfsr, hfsr, addr, crumb, count; } crash;
  // (ZIGMon radio 1.1.5) the fourth: the chip's RAM, what the program keeps, its stack and how much of it was never
  // touched, the program's bytes in the flash (0 unknown)
  bool hasMem;
  uint16_t ramKb;
  uint32_t ramUsed, stackSize, stackFree, imageBytes;
};
bool parseInfo(const uint8_t* p, size_t n, Info* out);
// (ZIGMon radio 1.1.1) EV_BUSY into an Energy's busy part (start, step, n, busy; hasBusy): the bins of the EV_ENERGY before
struct Energy;
bool parseBusy(const uint8_t* p, size_t n, Energy* o);   // p: the answer's payload, status first
// tx_ddbm as the page may show it: false for "not set" (TX_UNSET, or RAIL's minimum 0x8000 a 1.0.0 radio sent)
inline bool txKnown(int16_t ddbm) { return ddbm != TX_UNSET && ddbm > -400 && ddbm < 400; }
// "RAIL_Init", "RAIL_ConfigCal", ... for the step of a last_error (step << 24 | status), "" for none
const char* railStep(uint8_t step);
// (1.3.0) a RAIL status (an sl_status_t) in words: "ok", "invalid parameter", ... ; "unknown status" for another
const char* railStatusName(uint32_t st);
// "RAIL_StartRx: invalid parameter (0x21)" for a last_error; "" for none
void railErrorText(uint32_t lastError, char* out, size_t cap);
const char* radioStateName(uint8_t st);   // RAIL_RadioState_t's bits: "idle", "rx", "tx", "rx (active)", ...

// (1.0.1) the radio self-test (SELFTEST)
struct SelfTest {
  uint8_t rxStatus, radioState;
  uint16_t valid, invalid;
  int8_t rssiMin, rssiMax, rssiAvg;   // -128: none
  uint8_t txStatus, txDone;           // txDone 0 no event, 1 sent, 2 failed
  uint16_t txMs;
  uint32_t railEvents, rxPackets;
  uint8_t rfPath;
  bool hasExt;                        // (ZIGMon radio 1.0.2) the two below
  uint8_t rxStep, txStep;             // the step that kept RX / TX from starting (railStep), 0 none
};
size_t buildSelfTest(uint8_t ch, uint16_t ms, uint8_t* out, size_t cap);
bool parseSelfTest(const uint8_t* p, size_t n, SelfTest* out);   // status first
// What a self-test says about our own init, in words: "" when the receiver and the transmitter work.
void selfTestVerdict(const SelfTest& t, const Info* info, char* out, size_t cap);

// (1.0.1) the link's counters, telling the start (the EFR32 booting, pin discovery) from real losses
struct LinkStats {
  uint32_t requests = 0, timeouts = 0;          // while it was up
  uint32_t bootRequests = 0, bootTimeouts = 0;  // while it started (not losses)
  void count(bool booting, bool answered) {
    if (booting) { bootRequests++; if (!answered) bootTimeouts++; }
    else { requests++; if (!answered) timeouts++; }
  }
};
// N pings' round trips (the link self-test)
struct PingStats {
  uint32_t sent = 0, answered = 0, retried = 0;
  uint32_t minUs = 0, maxUs = 0, sumUs = 0;
  void add(bool ok, uint32_t us, bool retry) {
    sent++;
    if (retry) retried++;
    if (!ok) return;
    if (!answered || us < minUs) minUs = us;
    if (us > maxUs) maxUs = us;
    sumUs += us;
    answered++;
  }
  uint32_t avgUs() const { return answered ? sumUs / answered : 0; }
};
void pinName(uint8_t pin, char out[6]);                    // "PA05", "-"

struct Boot {
  uint8_t proto, ver[3], resetCause, pins[4];
  bool hasCrash;            // (ZIGMon radio 1.1.1) BOOT carries the crash record after its pins
  Info::Crash crash;
};
// (1.1.1) words for the log: "a bus fault", "the watchdog"; the crumb ("handling SET_RADIO", "the receive schedule");
// the reset cause's bits ("pin", "system request", "watchdog", "power on", ...)
const char* crashName(uint8_t kind);
const char* requestName(uint8_t type);   // "SET_RADIO"; "a request" for one it does not know
void crumbText(uint32_t crumb, char* out, size_t cap);
void resetCauseText(uint8_t cause, char* out, size_t cap);
void crashText(const Info::Crash& c, char* out, size_t cap);
bool parseBoot(const uint8_t* p, size_t n, Boot* out);

struct Adv {
  uint8_t ch;
  int8_t rssi;
  uint8_t pduType;       // 0 ADV_IND, 2 ADV_NONCONN_IND, 4 SCAN_RSP, 6 ADV_SCAN_IND
  bool randomAddr;
  uint8_t mac[6];        // printed order
  uint8_t n;
  uint8_t data[MAX_ADV_DATA];
};
bool parseAdv(const uint8_t* p, size_t n, Adv* out);

struct Gfsk {
  uint8_t ch;
  int8_t rssi;
  uint8_t n;
  uint8_t data[MAX_GFSK_LEN];
};
bool parseGfsk(const uint8_t* p, size_t n, Gfsk* out);

struct TxDone { uint8_t kind; uint16_t sent; uint8_t status; };
bool parseTxDone(const uint8_t* p, size_t n, TxDone* out);

struct Energy {
  uint8_t start, step, n;
  int8_t avg[SWEEP_MAX], peak[SWEEP_MAX];
  bool hasBusy;                  // (ZIGMon radio 1.1.0) each bin's busy %
  uint8_t busy[SWEEP_MAX];
};
bool parseEnergy(const uint8_t* p, size_t n, Energy* out);

// (ZIGMon radio 1.1.0) an 802.15.4 frame (EV_ZB)
struct Zb {
  uint8_t ch;
  int8_t rssi;
  uint8_t lqi;
  bool fcsOk;
  uint32_t timeUs;
  uint8_t n;
  uint8_t d[MAX_ZB_FRAME];
};
bool parseZb(const uint8_t* p, size_t n, Zb* out);
// (ZIGMon radio 1.1.0) an extended advertisement (EV_ADV_EXT)
struct AdvExt {
  uint8_t ch, primPhy, secPhy;
  int8_t rssi;
  uint8_t props;                 // bit 0 connectable, 1 scannable, 2 directed, 6 ended early, 7 cut
  uint8_t addrType;              // 0 public, 1 random, 0xFF anonymous
  uint8_t mac[6];
  uint16_t adi;                  // 0xFFFF none
  int8_t txPower;                // 127 none
  uint8_t n;
  uint8_t data[MAX_EXT_DATA];
};
bool parseAdvExt(const uint8_t* p, size_t n, AdvExt* out);
// (ZIGMon radio 1.1.0) the range test (EV_RANGE)
struct RangeEv {
  uint8_t kind;                  // 1 a probe heard, 2 an answer heard, 3 a probe sent, 4 the run ended
  uint16_t n;
  int8_t rssi;
  uint8_t lqi;
  int8_t rssiFar;                // 127 none
  uint8_t lqiFar;
  uint8_t id[4];
  int16_t txFar;                 // 0x7FFF none
};
bool parseRange(const uint8_t* p, size_t n, RangeEv* out);

// The events' seq counts up by one: how many were lost between `last` and `seq` (0 for the next one).
inline uint8_t lostBetween(uint8_t last, uint8_t seq) { return (uint8_t)(seq - last - 1); }

}  // namespace efr
}  // namespace gw
