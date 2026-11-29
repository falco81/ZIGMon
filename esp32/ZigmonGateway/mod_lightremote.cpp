// ZIGMon ESP32 Gateway - the Light remotes module (firmware 1.2.0, PROTOCOL.md 11.9).
//
// Lamps driven by 2.4 GHz wireless remotes, so that the lamp's own remote keeps working beside the
// gateway: the gateway either CLONES the remote (the same remote id: the lamp takes both, and what
// the original sends updates the state here) or PAIRS AN ID OF ITS OWN as one more remote.
//
// Backends (each optional; the module works with either one alone):
//   nrf24  an nRF24L01+ (or a compatible clone such as the Si24R1) on SPI: the Mi-Light family
//          (lr_proto.h) by protocol, any other 2.4 GHz remote by sniffing and raw learn & replay.
//          The SPI lines may be shared with the rf433 module's CC1101 (pin registry, shared lines).
//   ble    the ESP32's own radio: BLE-advertisement lamps (lr_ble.h) paired and driven directly, and
//          BLE remotes heard and learned raw. No extra hardware.
//   efr32  (EFR32) on a board with an EFR32 running ZIGMon radio (the efr32radio module): its raw GFSK
//          radio instead of the nRF24 (lr_radio.h: the same nRF24 terms; setting "radio24"), and its
//          BLE transmitter for the BLE lamps (the efr32radio setting ble_tx).
//
// Entities (only while the module is on; it is off by default, PROTOCOL.md 11.1):
//   lightremote.<remote>_<zone>  light  each zone of a remote (and "<remote>_all" when asked for):
//                                       on/off, brightness, colour temperature, colour, night/white
//                                       as the remote's family has them; the state is ASSUMED
//   lightremote.<key>            button a learned raw key (press sends it)
// Heard keys are lr_received events (PROTOCOL.md 11.9.4).
//
// Threading: the state is under the gateway lock; the nRF24 is driven from the loop task only (as
// rf433's CC1101: the two share SPI without racing); BLE adverts are heard on the BLE task through the
// shared scanner and sent as BLE jobs. NVS (namespace m_lightremote): "cfg", "r0".."r7" the remotes,
// "k0".."k39" the keys, "st" the assumed states and sequence numbers.
#include "gw_config.h"

#if GW_WITH_LIGHTREMOTE

#include "mod_lightremote.h"

#include <NimBLEDevice.h>
#include <Preferences.h>

#include <string>
#include <type_traits>
#include <utility>

#include "core_ble.h"
#include "core_blescan.h"
#include "core_board.h"
#include "core_crypto.h"
#include "core_events.h"
#include "core_jobs.h"
#include "core_json.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_net.h"
#include "core_nimble.h"
#include "core_pins.h"
#include "core_sys.h"
#include "core_util.h"
#include "irrf_codes.h"
#include "irrf_common.h"
#include "irrf_logic.h"
#include "led_logic.h"
#include "lr_ble.h"
#include "lr_diag.h"
#include "lr_diagjson.h"
#include "lr_model.h"
#include "lr_proto.h"
#include "lr_radio.h"
#include "lr_rf002.h"
#if GW_WITH_EFR32
#include "core_efr32.h"
#include "mod_efr32radio.h"
#endif

#include <WiFi.h>

#if GW_WITH_RF24
#include <SPI.h>
#endif

namespace gw {
namespace {

using namespace lr;
using irrf::attrOut;
using irrf::entityOut;
using irrf::fieldOut;
using irrf::jsonBool;
using irrf::jsonLong;
using irrf::optionOut;

const char* const MOD = "lightremote";
const char* const NVS = "m_lightremote";
const size_t QUEUE = 8;
const size_t N_HEARD = 12, N_SNIFF = 16, N_CAPT = 12, MAX_OPS = 4, N_BURST = 8;
const uint32_t DETECT_MS = 3UL * 60 * 1000;
const uint32_t DEDUP_MS = 1500;          // a remote sends one press dozens of times
const uint32_t PAIR_BLE_MS = 3000;       // a BLE lamp's pairing window is a few seconds after power-on
const uint16_t PAIR_REPEATS = 100;       // Mi-Light: the zone's ON, long
const uint8_t SNIFF_CHANNELS = 126;

// RM_ACTIVITY, RM_TARGET: the radio diagnostics (lr_diag.h): the RPD channel sweep, the sniff of chosen channels
enum RMode : uint8_t { RM_IDLE = 0, RM_DETECT, RM_SNIFF, RM_LISTEN, RM_ACTIVITY, RM_TARGET };
const char* rmodeName(int m) {
  return m == RM_DETECT ? "detect" : m == RM_SNIFF ? "sniff" : m == RM_LISTEN ? "listen" : m == RM_ACTIVITY ? "activity"
         : m == RM_TARGET ? "target" : "off";
}
const uint32_t BASE_MS = 6000;           // the diagnostics' baseline window (nothing pressed) before the pressing one
const uint16_t TARGET_DWELL_MS = 150;    // the targeted sniff: per channel, rate and variant
const uint32_t BUSY_US = 4000;           // sniffing: how long one loop() polls the radio at most
// (1.3.0) the SN-RF002 family (lr_rf002.h): why nothing is ever sent for it
const char* const RF002_NO_SEND =
    "receive only: this remote uses a rolling code with anti-replay - the gateway can follow it but cannot send";
const uint32_t RF002_LEARN_MS = 300000;  // "Name the keys" ends by itself after 5 min without a press

struct LastR {
  bool have, ok;
  char action[12];
  uint32_t at;
  char msg[48];
  void set(const char* a, bool good, const char* m) {
    have = true; ok = good; copyStr(action, sizeof action, a); at = nowUnix(); copyStr(msg, sizeof msg, m ? m : "");
  }
  void put(JsonObject st) const {
    if (!have) { st["last"] = nullptr; return; }
    JsonObject o = st["last"].to<JsonObject>();
    o["action"] = action; o["ok"] = ok; o["at"] = at; o["msg"] = msg;
  }
};

struct CfgRec {
  uint8_t ver;          // 1
  uint8_t enabled, nrf, ble;
  int8_t sck, miso, mosi, csn, ce, irq;
  uint8_t pa, repeats, report;
};

// What Detect heard: one row per remote (family + id)
struct Heard {
  uint32_t n, at;
  uint8_t backend, proto, variant;
  uint32_t rid;
  uint16_t zones;      // bit z: zone z heard
  uint32_t ops;        // bit op: key heard
  uint16_t count;
  int8_t rssi;
  uint8_t tlen;
  uint8_t tmpl[9];
  uint8_t lastOp, lastZone;
};
// What the sniffer heard: one row per channel, rate, kind and address
struct Sniff {
  uint32_t n, at;
  uint8_t ch, rate, kind, proto, aw;
  uint8_t addr[5];
  uint8_t len;
  uint16_t count;
  uint8_t np;            // distinct payloads kept (newest first)
  uint8_t pl[4][32];
  uint8_t plen[4];
  bool crcOk;
};
// A raw capture: a key as it would be saved
struct Capt {
  uint32_t n, at;
  RawKey k;
  uint16_t count;
  int8_t rssi;
  char match[NAME_LEN];
};
enum WKind : uint8_t { W_LIGHT = 0, W_KEY, W_CAPT };
struct Work {
  uint8_t kind;
  uint8_t ri, zone;
  uint8_t nops;
  uint8_t op[MAX_OPS];
  int16_t val[MAX_OPS];
  uint8_t ki;
  uint32_t capt;
  char job[12];
};
// (1.3.0) an SN-RF002 remote heard: its ID, the last key, where (never its rolling code)
const size_t N_RFSEEN = 6;
struct RfSeen {
  uint32_t n, at;           // at: Unix s
  uint8_t id[rf002::ID_BYTES];
  uint16_t cmd;
  uint8_t ch;
  uint16_t presses;
};
struct Burst {
  uint8_t mac[6];
  uint32_t t[5];
  uint8_t i;
};
struct Mem {
  Remote rem[MAX_REMOTES];
  RawKey keys[MAX_KEYS];
  Light lt[MAX_REMOTES][MAX_ZONES + 1];
  LastR last[MAX_REMOTES][MAX_ZONES + 1];
  LastR klast[MAX_KEYS];
  uint32_t kpress[MAX_KEYS];
  Heard heard[N_HEARD];
  Sniff sniff[N_SNIFF];
  Capt capt[N_CAPT];
  Burst burst[N_BURST];
  // (1.3.0) the SN-RF002 remotes (lr_rf002.h): presses per remote, the last one's word; what "Find" heard
  uint32_t rfCount[MAX_REMOTES];
  char rfLast[MAX_REMOTES][rf002::KEYNAME_LEN];
  uint32_t rfAt[MAX_REMOTES];
  RfSeen rfSeen[N_RFSEEN];
  // the radio diagnostics (lr_diag.h)
  dg::Activity act;
  dg::RawRing raw;
  dg::VarCounts vc;
  dg::BleBursts bb;
};

// ---- NimBLE advertising, 1.4 and 2.x ------------------------------------------------------------------
template <class A> auto advNonConn(A* a, int) -> decltype(a->setConnectableMode(uint8_t(0)), void()) { a->setConnectableMode(0); }
template <class A> auto advNonConn(A* a, long) -> decltype(a->setAdvertisementType(uint8_t(0)), void()) { a->setAdvertisementType(0); }
template <class A> auto advNoScanResp(A* a, int) -> decltype(a->enableScanResponse(false), void()) { a->enableScanResponse(false); }
template <class A> auto advNoScanResp(A* a, long) -> decltype(a->setScanResponse(false), void()) { a->setScanResponse(false); }
template <class D> auto advAdd(D& d, const uint8_t* p, size_t n, int) -> decltype(d.addData(p, n), void()) { d.addData(p, n); }
template <class D> auto advAdd(D& d, const uint8_t* p, size_t n, long) -> decltype(d.addData(std::string()), void()) {
  d.addData(std::string((const char*)p, n));
}

class Lr;
Lr* g_self = nullptr;

// One or more advertisements, each for `ms`, on the BLE task; then the work is finished.
class AdvJob : public ble::Job {
 public:
  uint8_t n = 0;
  uint8_t len[MAX_OPS] = {0};
  uint8_t adv[MAX_OPS][31];
  uint16_t ms = 400;
  Work w;
  void run() override;
  void dropped() override;
};
// (EFR32) a BLE job: on the EFR32 when the efr32radio module sends for us (one advertisement), else the
// ESP32's own radio (a BLE job). False: not taken (the caller finishes the work).
bool submitAdv(AdvJob* j);

// ---- the nRF24L01+ (loop task only) ------------------------------------------------------------------
// (1.3.0) Our own driver (lr_nrf24.h), modelled on one proven on the same board and wiring, instead of RF24:
// the SPI bus begun on our pins at every start (whoever began it before, on whatever pins), CE and CSN made
// GPIO outputs at every start, the chip's power-on reset waited for once, every register written with CE low,
// the RPD read as the chip latches it (after CE goes low).
#if GW_WITH_RF24
dg::ArduinoPort g_port;
dg::Nrf24Driver g_rf(g_port);
#endif

class Nrf24 : public lr::Radio24 {
 public:
  bool up = false, plus_ = false;
  char problem[112] = "";
  Settings hw;

  const char* kind() const override { return "nrf24"; }
  bool plus() const override { return plus_; }
  bool start(const Settings& s, char* why, size_t cap) override {
    bool ok = startNrf(s);
    if (cap) copyStr(why, cap, problem);
    return ok;
  }

  bool startNrf(const Settings& s) {
    hw = s;
    up = false;
    problem[0] = 0;
#if GW_WITH_RF24
    // the bus: ended and begun again on our pins (a bus begun by someone else, or on the core's default
    // pins, would leave ours unattached while SPI.bus() says it is up)
    if (SPI.bus()) SPI.end();
    SPI.begin(s.sck, s.miso, s.mosi, -1);
    g_port.spi = &SPI;
    g_port.csnPin = s.csn;
    g_port.cePin = s.ce;
    pinMode((uint8_t)s.csn, OUTPUT);
    digitalWrite((uint8_t)s.csn, HIGH);
    pinMode((uint8_t)s.ce, OUTPUT);
    digitalWrite((uint8_t)s.ce, LOW);
    if (!porDone_) {
      // the chip's power-on reset (100 ms at most) - only the first time since boot
      uint32_t ms = (uint32_t)millis();
      if (ms < nrf::T_POR_MS) delay(nrf::T_POR_MS - ms);
      delay(10);
      porDone_ = true;
    }
    g_rf.pa = s.pa;
    char why[60];
    if (!g_rf.begin(why, sizeof why)) {
      snprintf(problem, sizeof problem, "Nothing answers on SCK%d/MISO%d/MOSI%d CE%d CSN%d: %.48s", s.sck, s.miso, s.mosi, s.ce,
               s.csn, why);
      return false;
    }
    plus_ = g_rf.plus();
    if (s.irq >= 0) pinMode((uint8_t)s.irq, INPUT_PULLUP);
    up = true;
    return true;
#else
    copyStr(problem, sizeof problem, "built without the nRF24 (GW_WITH_RF24 0): BLE only");
    return false;
#endif
  }

  void stop() override {
#if GW_WITH_RF24
    if (up) {
      bus();
      g_rf.powerDown();
    }
    int8_t p[6];
    const char* r[6];
    bool in[6], sh[6];
    size_t n = settingsPins(hw, p, r, in, sh);
    for (size_t i = 3; i < n; i++)
      if (p[i] >= 0) pinMode((uint8_t)p[i], INPUT);   // its own lines; the shared bus stays as it is
#endif
    up = false;
  }

  // Listens: a channel, a rate, an address of aw bytes (register order), fixed payloads of len.
  void listen(uint8_t ch, uint8_t rate, uint8_t aw, const uint8_t* addr, uint8_t len) override {
    dg::Listen l;
    memset(&l, 0, sizeof l);
    l.ch = ch; l.rate = rate; l.aw = aw; l.len = len;
    memcpy(l.addr, addr, 5);
    listenL(l);
  }
  void listenL(const dg::Listen& l) {
#if GW_WITH_RF24
    if (!up) return;
    bus();
    dg::applyListen(g_rf, l);   // the register order the tests check (lr_diag.h)
#else
    (void)l;
#endif
  }
  // the listening's channel moved (the same set-up otherwise)
  void channel(uint8_t ch) {
#if GW_WITH_RF24
    if (!up) return;
    bus();
    g_rf.channel(ch);
#else
    (void)ch;
#endif
  }

  // (diagnostics) activity samples (RPD, or noise captures for an RPD-less clone) of the channels from
  // `from` on, dwellUs each, for up to budgetUs: how many
  size_t rpd(uint8_t from, uint16_t dwellUs, uint32_t budgetUs, bool* hits, size_t cap, uint8_t measure) {
#if GW_WITH_RF24
    if (!up) return 0;
    bus();
    uint32_t t0 = (uint32_t)micros();
    uint16_t each = measure == dg::MS_NOISE && dwellUs < 1000 ? 1000 : dwellUs;
    size_t n = 0;
    while (n < cap && (n == 0 || (uint32_t)micros() - t0 + each + 60 < budgetUs)) {
      hits[n] = dg::actSample(g_rf, measure, (uint8_t)((from + n) % dg::NCH), dwellUs);
      n++;
    }
    return n;
#else
    (void)from; (void)dwellUs; (void)budgetUs; (void)hits; (void)cap; (void)measure;
    return 0;
#endif
  }
  // "Test radio" past SPI (lr_diag.h): one packet sent with a CE pulse, then the receiver on the own
  // Wi-Fi's channels (t.wifi, t.wifiCh set by the caller), ~1.5 s on the loop task. The listening is set
  // up again by whoever comes next (cur = -1).
  void radioTest(dg::RadioTest& t) {
#if GW_WITH_RF24
    if (!up) return;
    bus();
    t.txCh = 100;   // 2500 MHz: above every Wi-Fi channel
    dg::txTest(g_rf, t.txCh, &t.tx);
    uint8_t from, to;
    dg::rxBand(t.wifi, t.wifiCh, &from, &to);
    uint32_t n = (uint32_t)(to - from + 1);
    uint32_t slot = 840000u / n;
    if (slot < 4000) slot = 4000;
    if (slot > 60000) slot = 60000;
    int fd = t.wifi ? dg::kickOpen() : -1;
    uint32_t last = 0;
    auto kick = [&](uint32_t) {
      uint32_t now = (uint32_t)micros();
      if (fd >= 0 && now - last >= 2000) { dg::kickSend(fd); last = now; }
    };
    dg::rxProbe(g_rf, from, to, 600, 1000, (uint16_t)slot, kick, &t.rx);
    dg::kickClose(fd);
    t.rxv = dg::rxVerdict(t.wifi, t.rx.rpdHits, t.rx.pkts);
#else
    (void)t;
#endif
  }
  // RPD now (after a packet: the power on the channel while it came, as latched when it was received)
  bool rpdNow() {
#if GW_WITH_RF24
    return up && (g_rf.reg(nrf::RPD) & 1);
#else
    return false;
#endif
  }
  // The registers read back after the set-up l, checked against it
  void regs(dg::RegDump& d, const dg::Listen& l) {
    memset(&d, 0, sizeof d);
#if GW_WITH_RF24
    if (!up) return;
    bus();
    for (uint8_t i = 0; i < 0x1E; i++)
      if (i != dg::R_RX_ADDR_P0 && i != dg::R_RX_ADDR_P1 && i != dg::R_TX_ADDR) d.v[i] = g_rf.reg(i);
    g_rf.regs(dg::R_RX_ADDR_P0, d.p0, 5);
    g_rf.regs(dg::R_RX_ADDR_P1, d.p1, 5);
    d.bad = dg::verifyListen(g_rf, l, d.why, sizeof d.why);
    d.have = true;
    d.var = l.var; d.ch = l.ch; d.rate = l.rate;
#else
    (void)l;
#endif
  }

  bool poll(uint8_t* buf, uint8_t len) override {
#if GW_WITH_RF24
    if (!up) return false;
    if (hw.irq >= 0 && digitalRead((uint8_t)hw.irq) == HIGH) return false;   // IRQ low = data ready
    bus();
    if (!g_rf.available()) return false;
    g_rf.read(buf, len);
    return true;
#else
    (void)buf; (void)len;
    return false;
#endif
  }

  // Sends data `repeats` times on each channel; the listening is set up again by the caller.
  void send(const uint8_t* chs, uint8_t nch, uint8_t rate, uint8_t aw, const uint8_t* addr, const uint8_t* data,
            uint8_t len, uint16_t repeats) override {
#if GW_WITH_RF24
    if (!up) return;
    bus();
    g_rf.txSetup(rate, aw, addr);
    for (uint16_t r = 0; r < repeats; r++)
      for (uint8_t c = 0; c < nch; c++) g_rf.txOnce(chs[c], data, len);
#else
    (void)chs; (void)nch; (void)rate; (void)aw; (void)addr; (void)data; (void)len; (void)repeats;
#endif
  }

 private:
  bool porDone_ = false;
  // The CC1101 driver (rf433) ends the SPI bus after each of its register accesses: begin it
  // again on our pins whenever it is down. Both modules run on the loop task: no race.
  void bus() {
#if GW_WITH_RF24
    if (!SPI.bus()) SPI.begin(hw.sck, hw.miso, hw.mosi, -1);
#endif
  }
};
Nrf24 g_nrf24;

// (EFR32) The module's 2.4 GHz radio: the nRF24 or the EFR32 (lr_radio.h), one at a time.
enum Radio24Kind : uint8_t { RK_NRF24 = 0, RK_EFR32 = 1 };
const char* radio24Name(int k) { return k == RK_EFR32 ? "efr32" : "nrf24"; }
#if GW_WITH_EFR32
lr::EfrRadio g_efr24(efr32::gfskLink());
const uint8_t RK_DEFAULT = RK_EFR32;   // this board has no free GPIO header for an nRF24 anyway
#else
const uint8_t RK_DEFAULT = RK_NRF24;
#endif

class RadioHost {
 public:
  bool up = false, plus = false;
  char problem[112] = "";
  int cur = -1;   // the listening slot set up now (-1: none)
  uint8_t kind = RK_DEFAULT;

  bool start(const Settings& s) {
    r_ = pick();
    up = false;
    problem[0] = 0;
#if GW_WITH_EFR32
    if (kind == RK_EFR32 && !efr32radioGfsk()) {
      copyStr(problem, sizeof problem, "the EFR32 radio module is off, or its \"2.4 GHz remotes\" setting is");
      return false;
    }
#endif
    up = r_ && r_->start(s, problem, sizeof problem);
    plus = up && r_->plus();
    cur = -1;
    return up;
  }
  void stop() {
    if (r_ && up) r_->stop();
    up = false;
  }
  void listen(uint8_t ch, uint8_t rate, uint8_t aw, const uint8_t* addr, uint8_t len) {
    if (up) r_->listen(ch, rate, aw, addr, len);
  }
  bool poll(uint8_t* buf, uint8_t len) { return up && r_->poll(buf, len); }
  void send(const uint8_t* chs, uint8_t nch, uint8_t rate, uint8_t aw, const uint8_t* addr, const uint8_t* data,
            uint8_t len, uint16_t repeats) {
    if (!up) return;
    r_->send(chs, nch, rate, aw, addr, data, len, repeats);
    cur = -1;
  }
  const char* name() const { return kind == RK_EFR32 ? "EFR32" : "nRF24"; }
  bool efr() const { return kind == RK_EFR32; }
  // the nRF24's diagnostics (lr_diag.h): with the EFR32, the listening only; no nRF24 registers, no RPD
  // (the EFR32's own 2.4 GHz energy scan is the efr32radio module's spectrum page)
  void listenL(const dg::Listen& l) {
    if (!up) return;
    if (efr()) r_->listen(l.ch, l.rate, l.aw, l.addr, l.len);
    else g_nrf24.listenL(l);
  }
  void regs(dg::RegDump& d, const dg::Listen& l) {
    if (up && !efr()) { g_nrf24.regs(d, l); return; }
    memset(&d, 0, sizeof d);
    if (efr()) copyStr(d.why, sizeof d.why, "the EFR32: no nRF24 registers");
  }
  size_t rpd(uint8_t from, uint16_t dwellUs, uint32_t budgetUs, bool* hits, size_t cap, uint8_t measure) {
    return up && !efr() ? g_nrf24.rpd(from, dwellUs, budgetUs, hits, cap, measure) : 0;
  }
  bool rpdNow() { return up && !efr() && g_nrf24.rpdNow(); }

 private:
  lr::Radio24* pick() {
#if GW_WITH_EFR32
    if (kind == RK_EFR32) return &g_efr24;
#endif
    return &g_nrf24;
  }
  lr::Radio24* r_ = nullptr;
};
RadioHost g_nrf;

// A slot the receiver cycles through.
struct Slot {
  uint8_t kind;          // 0 a Mi-Light radio, 1 a raw key's listening, 2 sniff (and the targeted sniff), 3 listen,
                         // 4 the SN-RF002 family (one channel of its hop set at a time)
  uint8_t idx;           // the radio / the key
  uint8_t var;           // kind 2: the variant (lr_diag.h Var)
  uint8_t ch, rate, aw, len;
  uint8_t addr[5];
  uint16_t dwell;        // ms
};
const size_t MAX_SLOTS = 24;

class Lr : public Module, public blescan::Listener {
 public:
  const char* id() const override { return MOD; }
  const char* name() const override { return "Light remotes"; }
  const char* version() const override { return "1.0.0"; }
  const char* icon() const override { return "bulb"; }
  bool enabled() const override { return set_.enabled; }
  bool ownsSwitch() const override { return true; }
  const char* description() const override {
    return "Lamps of 2.4 GHz remotes and BLE lamps: clones the remote or pairs its own ID (nRF24L01+ optional); "
           "follows SN-RF002 remotes (receive only)";
  }

  void begin() override {
    g_self = this;
    // (1.3.0) a board without a free GPIO header: BLE on, nRF24 off, no pins (lr::settingsDefaults(false))
    set_ = settingsDefaults(board::gpioProblem(false) == nullptr);
    // the default pins are the generic S3's: on a board whose profile holds one of them (an SLZB's W5500,
    // its radio), none until set
    {
      int8_t p[6];
      const char* r[6];
      bool in[6], sh[6];
      size_t n = settingsPins(set_, p, r, in, sh);
      char buf[96];
      bool clash = false;
      for (size_t i = 0; i < n; i++) clash = clash || pins::problem(p[i], in[i], MOD, buf, sizeof buf, sh[i] ? r[i] : nullptr) != nullptr;
      // a board without a free GPIO header (board::gpioProblem): no defaults at all
      if (clash || board::gpioProblem(false)) set_.sck = set_.miso = set_.mosi = set_.csn = set_.ce = set_.irq = -1;
    }
    loadCfg();
    loadRfSync();
    rfPress_.reset();
    rfPark_.reset((uint32_t)millis());
    rfLearn_.reset();
    if (set_.enabled) bringUp(false);
    LOGI(MOD, "%s; nRF24 %s, BLE %s", set_.enabled ? "on" : "off (the default)", set_.nrf ? "on" : "off", set_.ble ? "on" : "off");
  }

  void loop() override {
    uint32_t now = (uint32_t)millis();
#if GW_WITH_EFR32
    if (g_nrf.efr() && now - efrPoll_ >= 2000) {
      efrPoll_ = now;
      bool ready = efr32radioGfsk() && efr32::gfskLink()->ready();
      Guard g;
      if (set_.enabled && set_.nrf && ready != nrfUp_) hwDirty_ = true;   // up now, or gone
    }
#endif
    applyHw();
    radioTick(now);
    runWork();
    Guard g;
    if (!set_.enabled || !m_) return;
    if (deb_.due(now)) { saveStates(); deb_.saved(now); }
    if (rfFindUntil_ && (int32_t)(now - rfFindUntil_) >= 0) { rfFindUntil_ = 0; slotsDirty_ = true; }
    if (rfLearn_.active && now - rfLearnAt_ >= RF002_LEARN_MS) {
      rfLearn_.active = false;
      copyStr(rfLearnMsg_, sizeof rfLearnMsg_, "Stopped: no key pressed for 5 minutes.");
      slotsDirty_ = true;
    }
    if (mode_ != RM_IDLE && mode_ != RM_LISTEN && diagPhase_ == dg::PH_BASE && !phaseManual_ && now - diagStart_ >= BASE_MS)
      diagSetPhase(dg::PH_PRESS, now);
    if (mode_ != RM_IDLE && mode_ != RM_LISTEN && (int32_t)(now - modeUntil_) >= 0) setMode(RM_IDLE);
  }

  // ---- entities ---------------------------------------------------------------------------------------
  void describe(JsonArray out) override {
    if (!set_.enabled || !m_) return;
    char eid[48], nm[NAME_LEN + 8];
    for (size_t ri = 0; ri < nRem_; ri++) {
      const Remote& r = m_->rem[ri];
      for (uint8_t z = 0; z <= r.zones; z++) {
        if (!lightExists(ri, z)) continue;
        Feat f = featFor(ri, z);
        zoneName(r, z, nm, sizeof nm);
        JsonObject o = entityOut(out, lightEid(ri, z, eid), MOD, "light", nm);
        JsonArray a = o["actions"].to<JsonArray>();
        bool ro = r.proto == P_RF002;   // receive only: its state follows the remote, nothing to send
        if (ro) o["receive_only"] = true;
        if (ro) {
        } else if (f.onoff || f.toggle) { a.add("on"); a.add("off"); a.add("toggle"); }
        if (!ro && (f.bright || f.ct || f.color || f.sat)) { a.add("set"); a.add("step"); }
        if (!ro && f.night) a.add("night");
        if (!ro && f.white) a.add("white");
        if (!ro && f.full) a.add("full");
        if (!ro && f.half) a.add("half");
        if (!ro && f.modes) { a.add("mode"); a.add("speed_up"); a.add("speed_down"); }
        if (!ro && f.pair) { a.add("pair"); a.add("unpair"); }
        JsonArray at = o["attrs"].to<JsonArray>();
        if (f.bright || f.brightStep) numAttr(at, "brightness", "Brightness", "%", 0, 100, 1);
        if (f.ct || f.ctStep) numAttr(at, "color_temp", "Colour temperature", "mired", MIRED_MIN, MIRED_MAX, 1);
        if (f.color) numAttr(at, "hue", "Hue", "°", 0, 359, 1);
        if (f.sat) numAttr(at, "saturation", "Saturation", "%", 0, 100, 1);
        if (f.color) attrOut(at, "color", "Colour", "color", nullptr);
        if (f.night || f.color || f.white) {
          JsonObject md = at.add<JsonObject>();
          md["key"] = "mode"; md["label"] = "Mode"; md["type"] = "select";
          JsonArray mo = md["options"].to<JsonArray>();
          mo.add("white");
          if (f.color) mo.add("color");
          if (f.night) mo.add("night");
        }
        attrOut(at, "assumed", "Assumed", "bool", nullptr);
        JsonArray fe = o["features"].to<JsonArray>();
        const char* fn[] = {"onoff", "brightness", "brightness_step", "color_temp", "color_temp_step", "color", "saturation",
                            "night", "white", "full", "half", "modes", "pair"};
        bool fv[] = {f.onoff || f.toggle, f.bright, f.brightStep, f.ct, f.ctStep, f.color, f.sat, f.night, f.white, f.full,
                     f.half, f.modes, f.pair};
        for (size_t i = 0; i < sizeof fv; i++)
          if (fv[i]) fe.add(fn[i]);
        o["protocol"] = protoName(r.proto);
        if (r.proto == P_RF002) o["remote"] = r.id;
        else if (r.proto != P_RAW) { char t[12]; ridText(r.rid, t); o["remote"] = t; }
        o["zone"] = z;
        o["assumed"] = true;
        o["confirm"].to<JsonArray>();
      }
    }
    // (1.3.0, PROTOCOL.md 11.9.6) an SN-RF002 remote: a button pressed elsewhere (PROTOCOL.md 11.10), its
    // presses the names its keys were given ("Name the keys"), a key not named yet "key_<hex>"
    for (size_t ri = 0; ri < nRem_; ri++) {
      const Remote& r = m_->rem[ri];
      if (r.proto != P_RF002) continue;
      JsonObject o = entityOut(out, remoteEid(ri, eid), MOD, "button", r.name);
      o["actions"].to<JsonArray>();
      o["input"] = true;
      o["receive_only"] = true;
      o["protocol"] = protoName(r.proto);
      JsonArray pr = o["presses"].to<JsonArray>();
      for (size_t ki = 0; ki < nKeys_; ki++)
        if (m_->keys[ki].backend == B_RF002 && !strcmp(m_->keys[ki].remote, r.id) && pr.size() < 12) pr.add(m_->keys[ki].name);
      JsonArray at = o["attrs"].to<JsonArray>();
      attrOut(at, "press", "Last press", "string", nullptr);
      attrOut(at, "presses", "Presses", "number", nullptr);
      o["confirm"].to<JsonArray>();
    }
    for (size_t ki = 0; ki < nKeys_; ki++) {
      const RawKey& k = m_->keys[ki];
      if (k.backend == B_RF002) continue;   // a press of its remote's entity
      JsonObject o = entityOut(out, keyEid(ki, eid), MOD, "button", k.name);
      o["actions"].to<JsonArray>().add("press");
      JsonArray at = o["attrs"].to<JsonArray>();
      attrOut(at, "code", "Code", "string", nullptr);
      attrOut(at, "presses", "Presses", "number", nullptr);
      o["group"] = k.remote;
      o["func"] = opName(k.func);
      o["confirm"].to<JsonArray>();
    }
  }

  void state(JsonObject out) override {
    if (!set_.enabled || !m_) return;
    char eid[48];
    for (size_t ri = 0; ri < nRem_; ri++)
      for (uint8_t z = 0; z <= m_->rem[ri].zones; z++)
        if (lightExists(ri, z)) lightState(ri, z, out[lightEid(ri, z, eid)].to<JsonObject>());
    for (size_t ki = 0; ki < nKeys_; ki++)
      if (m_->keys[ki].backend != B_RF002) keyState(ki, out[keyEid(ki, eid)].to<JsonObject>());
    for (size_t ri = 0; ri < nRem_; ri++)
      if (m_->rem[ri].proto == P_RF002) remoteState(ri, out[remoteEid(ri, eid)].to<JsonObject>());
  }

  bool stateOf(const char* eid, JsonObject out) override {
    int ri, ki;
    uint8_t z;
    if (lightOf(eid, &ri, &z)) { lightState((size_t)ri, z, out); return true; }
    if ((ki = keyOf(eid)) >= 0 && m_->keys[ki].backend != B_RF002) { keyState((size_t)ki, out); return true; }
    if ((ri = rfRemoteOf(eid)) >= 0) { remoteState((size_t)ri, out); return true; }
    return false;
  }

  CommandResult command(const char* eid, const char* action, JsonObjectConst args) override {
    int ri, ki;
    uint8_t z;
    if (rfRemoteOf(eid) >= 0 || (lightOf(eid, &ri, &z) && m_->rem[ri].proto == P_RF002) ||
        ((ki = keyOf(eid)) >= 0 && m_->keys[ki].backend == B_RF002))
      return CommandResult::fail(409, RF002_NO_SEND);
    if ((ki = keyOf(eid)) >= 0) {
      if (strcmp(action, "press") != 0) return CommandResult::fail(400, "unknown action (press)");
      if (!canSendKey(m_->keys[ki])) return CommandResult::fail(409, "its radio is not up (lightremote settings)");
      Work w{};
      w.kind = W_KEY;
      w.ki = (uint8_t)ki;
      return queue(eid, "press", w);
    }
    if (!lightOf(eid, &ri, &z)) return CommandResult::fail(404, "unknown entity");
    Work w{};
    w.kind = W_LIGHT;
    w.ri = (uint8_t)ri;
    w.zone = z;
    String err;
    if (!opsFor((size_t)ri, z, action, args, w, err)) return CommandResult::fail(400, err.c_str());
    if (!canSendRemote(m_->rem[ri])) return CommandResult::fail(409, "its radio is not up (lightremote settings)");
    return queue(eid, action, w);
  }

  void overview(JsonObject out) override {
    if (!set_.enabled) { out["text"] = "Off"; out["level"] = "info"; return; }
    char t[96];
    size_t lights = 0;
    for (size_t ri = 0; m_ && ri < nRem_; ri++)
      for (uint8_t z = 0; z <= m_->rem[ri].zones; z++) lights += lightExists(ri, z) ? 1 : 0;
    const char* radio = set_.nrf ? (nrfUp_ ? (g_nrf.efr() ? "EFR32" : "nRF24") : (g_nrf.efr() ? "EFR32 down" : "nRF24 down")) : "BLE only";
    if (set_.nrf && set_.ble) radio = nrfUp_ ? (g_nrf.efr() ? "EFR32 + BLE" : "nRF24 + BLE") : (g_nrf.efr() ? "EFR32 down, BLE" : "nRF24 down, BLE");
    snprintf(t, sizeof t, "%s: %u remote%s, %u light%s%s", radio, (unsigned)nRem_, nRem_ == 1 ? "" : "s", (unsigned)lights,
             lights == 1 ? "" : "s", mode_ != RM_IDLE ? ", detecting" : "");
    out["text"] = t;
    out["level"] = set_.nrf && !nrfUp_ && nrfProblem_[0] ? "warn" : "ok";
  }

  // ---- settings ------------------------------------------------------------------------------------------
  void settingsSchema(JsonObject s) override {
    JsonArray f = s["settings"].to<JsonArray>();
    fieldOut(f, "enabled", "Enabled", "bool", "Off by default. Off: no radio, no pins, no entities.");
    fieldOut(f, "nrf24", "nRF24L01+", "bool",
             "An nRF24L01+ on SPI: Mi-Light remotes and other proprietary 2.4 GHz remotes (sniff, learn, replay). "
             "Not needed for BLE lamps.");
#if GW_WITH_EFR32
    JsonObject r24 = fieldOut(f, "radio24", "2.4 GHz radio", "select",
                              "The board's EFR32 (the efr32radio module, its \"2.4 GHz remotes\" on) or an nRF24L01+ on "
                              "soldered pads. Either is the Mi-Light / XN297 / sniffer radio.");
    JsonArray r24o = r24["options"].to<JsonArray>();
    optionOut(r24o, "efr32", "EFR32 (ZIGMon radio)");
    optionOut(r24o, "nrf24", "nRF24L01+");
#endif
    fieldOut(f, "ble", "BLE (the ESP32's own radio)", "bool",
             "BLE-advertisement lamps (LampSmart Pro / FanLamp Pro / ZhiJia style) paired and driven directly, BLE remotes "
             "heard and learned. No extra hardware.");
    pinField(f, "sck", "nRF24 SCK", "S3: 12 (may be the CC1101's SCK too)");
    pinField(f, "miso", "nRF24 MISO", "S3: 13 (may be shared with the CC1101)");
    pinField(f, "mosi", "nRF24 MOSI", "S3: 11 (may be shared with the CC1101)");
    pinField(f, "csn", "nRF24 CSN", "Its own GPIO (module pin 4). S3: 17 - not 10, the CC1101's CSN");
    pinField(f, "ce", "nRF24 CE", "Its own GPIO (module pin 3). S3: 16");
    pinField(f, "irq", "nRF24 IRQ", "Optional (module pin 8), -1 = not connected");
    JsonObject pa = fieldOut(f, "pa", "Transmit power", "select",
                             "High by default: Max can brown out a plain module on a weak 3.3 V; a PA+LNA module wants its "
                             "own 3.3 V regulator.");
    JsonArray po = pa["options"].to<JsonArray>();
    optionOut(po, "0", "Min"); optionOut(po, "1", "Low"); optionOut(po, "2", "High"); optionOut(po, "3", "Max");
    JsonObject rp = fieldOut(f, "repeats", "Repeats per command", "number", "Packets per command and channel (20 by default).");
    rp["min"] = 1; rp["max"] = 100;
    fieldOut(f, "report", "Report heard keys", "bool", "Each key heard from a remote: an lr_received event.");
    JsonObject sy = fieldOut(f, "rf002_sync", "SN-RF002 sync word", "text",
                             "The IKK / EYLM SN-RF002 remotes' 4-byte address as sent (41442954). Receive only: they use a "
                             "rolling code with anti-replay - the gateway follows them, it cannot send.");
    sy["max_len"] = 8;
    JsonObject rm = fieldOut(f, "remotes", "Remotes", "objects",
                             "Each remote's zones are lights. A remote with an empty remote_id gets an id of its own "
                             "(pair it with the lamp); a cloned remote keeps the original's id and protocol.");
    rm["item_label"] = "remote"; rm["max_items"] = (int)MAX_REMOTES; rm["can_add"] = true; rm["web"] = false;
    JsonArray it = rm["item_fields"].to<JsonArray>();
    itemField(it, "id", "ID", "text", true);
    JsonObject nmf = itemField(it, "name", "Name", "text", false);
    nmf["max_len"] = (int)NAME_LEN - 1;
    JsonObject pr = itemField(it, "protocol", "Protocol", "select", false);
    pr["default"] = "ble_lamp";
    JsonArray pro = pr["options"].to<JsonArray>();
    for (int p = 1; p < P_COUNT; p++) optionOut(pro, protoName(p), protoLabel(p));
    JsonObject ridf = itemField(it, "remote_id", "Remote ID", "text", false);
    ridf["max_len"] = 10;
    ridf["help"] = "Hex (0x1a2b; a BLE lamp 0x1a2b3c4d). Empty: a new id of our own. A cloned remote's cannot change.";
    JsonObject vf = itemField(it, "variant", "BLE variant", "select", false);
    JsonArray vo = vf["options"].to<JsonArray>();
    for (int v = 0; v < bl::N_VARIANTS; v++) optionOut(vo, bl::variant(v)->name, bl::variant(v)->label);
    vf["default"] = bl::variant(0)->name;
    vf["help"] = "BLE lamps only: the encoding (Pair tries it; Try next variant the next one)";
    JsonObject zf = itemField(it, "zones", "Zones", "number", false);
    zf["min"] = 1; zf["max"] = (int)MAX_ZONES; zf["default"] = 1;
    JsonObject zn = itemField(it, "zone_names", "Zone names", "list", false);
    zn["max_items"] = (int)MAX_ZONES; zn["max_len"] = (int)ZNAME_LEN - 1;
    itemField(it, "all", "An \"all zones\" light", "bool", false);
    JsonObject rr = itemField(it, "repeats", "Repeats", "number", false);
    rr["min"] = 0; rr["max"] = 100; rr["help"] = "0 = the module's";
    itemField(it, "cloned", "Cloned", "bool", true);
    JsonObject kf = fieldOut(f, "keys", "Learned keys", "objects",
                             "Raw keys learned on the gateway (Detect, Sniff, Listen): a button each, and what it does to "
                             "its remote's light (func).");
    kf["item_label"] = "key"; kf["max_items"] = (int)MAX_KEYS; kf["can_add"] = false; kf["web"] = false;
    it = kf["item_fields"].to<JsonArray>();
    itemField(it, "id", "ID", "text", true);
    JsonObject kn = itemField(it, "name", "Name", "text", false);
    kn["max_len"] = (int)NAME_LEN - 1;
    JsonObject kr = itemField(it, "remote", "Remote", "text", false);
    kr["max_len"] = (int)ID_LEN - 1;
    kr["help"] = "The id of a remote with the protocol raw";
    JsonObject kz = itemField(it, "zone", "Zone", "number", false);
    kz["min"] = 0; kz["max"] = (int)MAX_ZONES; kz["help"] = "0 = all zones";
    JsonObject kfn = itemField(it, "func", "Does", "select", false);
    JsonArray fo = kfn["options"].to<JsonArray>();
    for (int op = 0; op < OP_COUNT; op++)
      if (funcOk(op)) optionOut(fo, opName(op), op == OP_NONE ? "Nothing (a button)" : opName(op));
    JsonObject kc = itemField(it, "counter", "Counter byte", "number", false);
    kc["min"] = -1; kc["max"] = 31; kc["help"] = "The byte that counts up per press, -1 = none";
    itemField(it, "code", "Code", "text", true);
  }

  void settingsGet(JsonObject v) override {
    v["enabled"] = set_.enabled;
    v["nrf24"] = set_.nrf;
    v["radio24"] = radio24Name(g_nrf.kind);
    v["efr32_available"] = (bool)GW_WITH_EFR32;
    v["ble"] = set_.ble;
    v["sck"] = set_.sck; v["miso"] = set_.miso; v["mosi"] = set_.mosi;
    v["csn"] = set_.csn; v["ce"] = set_.ce; v["irq"] = set_.irq;
    char pa[2] = {(char)('0' + set_.pa), 0};
    v["pa"] = pa;
    v["repeats"] = set_.repeats;
    v["report"] = set_.report;
    {
      char t[9];
      rf002::syncText(rfSync_, t);
      v["rf002_sync"] = t;
    }
    withData([&](const Remote* rem, size_t nr, const RawKey* keys, size_t nk) {
      JsonArray ra = v["remotes"].to<JsonArray>();
      char t[12];
      for (size_t i = 0; i < nr; i++) {
        const Remote& r = rem[i];
        JsonObject o = ra.add<JsonObject>();
        o["id"] = r.id;
        o["name"] = r.name;
        o["protocol"] = protoName(r.proto);
        if (r.proto == P_RAW) o["remote_id"] = "";
        else if (r.proto == P_RF002) { char x[21]; rf002::idText(r.xid, x); o["remote_id"] = x; }
        else { ridText(r.rid, t); o["remote_id"] = t; }
        o["variant"] = bl::variant(r.variant) ? bl::variant(r.variant)->name : "";
        o["zones"] = r.zones;
        JsonArray zn = o["zone_names"].to<JsonArray>();
        for (uint8_t z = 0; z < r.zones; z++) zn.add(r.zname[z]);
        o["all"] = r.all;
        o["repeats"] = r.repeats;
        o["cloned"] = r.cloned;
      }
      JsonArray ka = v["keys"].to<JsonArray>();
      char code[80];
      for (size_t i = 0; i < nk; i++) {
        const RawKey& k = keys[i];
        JsonObject o = ka.add<JsonObject>();
        o["id"] = k.id; o["name"] = k.name; o["remote"] = k.remote; o["zone"] = k.zone; o["func"] = opName(k.func);
        o["counter"] = k.ctr;
        keyCode(k, code, sizeof code);
        o["code"] = code;
      }
    });
    v["radio_ok"] = set_.enabled && set_.nrf && nrfUp_;
    v["radio_problem"] = set_.enabled && set_.nrf ? nrfProblem_ : "";
    v["chip"] = !nrfUp_ ? "" : g_nrf.efr() ? "EFR32 (ZIGMon radio)" : nrfPlus_ ? "nRF24L01+ (or compatible)" : "nRF24L01 (not the + variant: no 250 kbps)";
#if GW_WITH_EFR32
    v["ble_via_efr32"] = set_.enabled && set_.ble && efr32radioBleTx();
#endif
    v["ble_ok"] = set_.enabled && set_.ble && ble::available();
    v["detect"] = rmodeName(mode_);
#if GW_WITH_RF24
    v["library"] = true;
#else
    v["library"] = false;
#endif
  }

  bool settingsSet(JsonObjectConst in, String& err) override {
    Settings s = set_;
    long x;
    bool bv;
    struct { const char* key; bool* dst; } bools[] = {{"enabled", &s.enabled}, {"nrf24", &s.nrf}, {"ble", &s.ble}, {"report", &s.report}};
    for (auto& b : bools) {
      if (in[b.key].isNull()) continue;
      if (!jsonBool(in[b.key], &bv)) { err = String(b.key) + ": true or false"; return false; }
      *b.dst = bv;
    }
    struct { const char* key; int8_t* dst; } pinKeys[] = {{"sck", &s.sck}, {"miso", &s.miso}, {"mosi", &s.mosi},
                                                          {"csn", &s.csn}, {"ce", &s.ce}, {"irq", &s.irq}};
    for (auto& k : pinKeys) {
      if (in[k.key].isNull()) continue;
      if (!jsonLong(in[k.key], &x) || x < -1 || x > 48) { err = String(k.key) + ": -1 to 48"; return false; }
      *k.dst = (int8_t)x;
    }
    if (!in["pa"].isNull()) {
      if (!jsonLong(in["pa"], &x) || x < 0 || x > 3) { err = "pa: 0 (min) to 3 (max)"; return false; }
      s.pa = (uint8_t)x;
    }
    if (!in["repeats"].isNull()) {
      if (!jsonLong(in["repeats"], &x) || x < 1 || x > 100) { err = "repeats: 1 to 100"; return false; }
      s.repeats = (uint8_t)x;
    }
    uint8_t kind = g_nrf.kind;
    if (!in["radio24"].isNull()) {
      const char* rk = in["radio24"].as<const char*>();
      if (rk && !strcmp(rk, "nrf24")) kind = RK_NRF24;
      else if (rk && !strcmp(rk, "efr32") && GW_WITH_EFR32) kind = RK_EFR32;
      else { err = GW_WITH_EFR32 ? "radio24: nrf24 or efr32" : "radio24: nrf24 (this board has no EFR32)"; return false; }
    }
    char buf[96];
    const char* why = checkSettings(s, buf, sizeof buf);
    if (why) { err = why; return false; }
    // (board profiles) the nRF24 needs free GPIOs; on a board without a header, only once its pins are set
    // (pads a wire was soldered to). BLE lamps need none.
    if (s.enabled && s.nrf && kind == RK_NRF24 && (!set_.enabled || !set_.nrf || g_nrf.kind != RK_NRF24) &&
        (why = board::gpioProblem(s.csn >= 0 && s.ce >= 0))) {
      err = String("nrf24: ") + why + " (BLE lamps need no pins: switch the nRF24 off)";
      return false;
    }
    if (s.enabled && s.nrf && kind == RK_NRF24 && !pinsFree(s, err)) return false;
    uint8_t sync[4];
    memcpy(sync, rfSync_, 4);
    if (!in["rf002_sync"].isNull() && !rf002::parseSync(in["rf002_sync"] | "", sync)) {
      err = "rf002_sync: 8 hex digits (41442954 by default)";
      return false;
    }
    if (memcmp(sync, rfSync_, 4)) {
      Guard g;
      memcpy(rfSync_, sync, 4);
      saveRfSync();
      slotsDirty_ = true;
      g_nrf.cur = -1;
    }
    if (!in["remotes"].isNull() && !remotesFromObjects(in["remotes"].as<JsonArrayConst>(), err)) return false;
    if (!in["keys"].isNull() && !keysFromObjects(in["keys"].as<JsonArrayConst>(), err)) return false;
    bool was = set_.enabled;
    bool hwChanged = memcmp(&s, &set_, sizeof s) != 0 || kind != g_nrf.kind;
    set_ = s;
    if (kind != g_nrf.kind) {   // the other radio: the old one down first, on the loop task (applyHw)
      Guard g;
      g_nrf.kind = kind;
    }
    saveCfg();
    if (s.enabled && !was) {
      bringUp(true);
      LOGI(MOD, "switched on");
    } else if (!s.enabled && was) {
      takeDown();
      LOGI(MOD, "switched off");
    } else if (s.enabled && hwChanged) {
      claimPins();
      hwDirty_ = true;
      bleWant();
      emitAll("state");
    }
    return true;
  }

  void itemsGet(JsonArray items) override {
    if (!m_) return;
    char eid[48], t[12], nm[NAME_LEN + 8], code[80];
    for (size_t ri = 0; ri < nRem_; ri++) {
      const Remote& r = m_->rem[ri];
      JsonObject o = items.add<JsonObject>();
      o["kind"] = "remote";
      o["id"] = r.id;
      o["name"] = r.name;
      o["protocol"] = protoName(r.proto);
      o["protocol_label"] = protoLabel(r.proto);
      if (r.proto == P_RF002) { char x[21]; rf002::idText(r.xid, x); o["remote_id"] = x; }
      else if (r.proto != P_RAW) { ridText(r.rid, t); o["remote_id"] = t; }
      if (r.proto == P_RF002) {
        o["receive_only"] = true;
        o["entity"] = remoteEid(ri, eid);
        o["presses"] = m_->rfCount[ri];
        if (m_->rfLast[ri][0]) o["last_press"] = m_->rfLast[ri];
      }
      if (r.proto == P_BLE) { o["variant"] = bl::variant(r.variant)->name; o["variant_label"] = bl::variant(r.variant)->label; }
      o["cloned"] = r.cloned;
      o["zones"] = r.zones;
      o["all"] = r.all;
      o["backend"] = r.proto == P_BLE ? "ble" : r.proto == P_RAW ? rawBackend(r.id) : r.proto == P_RF002 ? "rf002" : "nrf24";
      JsonArray ls = o["lights"].to<JsonArray>();
      for (uint8_t z = 0; z <= r.zones; z++) {
        if (!lightExists(ri, z)) continue;
        JsonObject l = ls.add<JsonObject>();
        l["entity"] = lightEid(ri, z, eid);
        l["zone"] = z;
        zoneName(r, z, nm, sizeof nm);
        l["name"] = nm;
      }
      JsonArray ks = o["keys"].to<JsonArray>();
      for (size_t ki = 0; ki < nKeys_; ki++) {
        const RawKey& k = m_->keys[ki];
        if (strcmp(k.remote, r.id) != 0) continue;
        JsonObject kk = ks.add<JsonObject>();
        kk["id"] = k.id; kk["name"] = k.name; kk["entity"] = keyEid(ki, eid); kk["zone"] = k.zone; kk["func"] = opName(k.func);
        kk["counter"] = k.ctr; kk["backend"] = backendName(k.backend);
        keyCode(k, code, sizeof code);
        kk["code"] = code;
      }
    }
  }

  // ---- web calls ---------------------------------------------------------------------------------------------
  // GET  x/pins, x/variants, x/detect, x/radio_test (the last test's words)
  // POST x/radio_test {}                       start the nRF24 again, test it end to end (SPI, CE + TX, RX)
  // POST x/detect {mode: detect|sniff|listen|off, sniff?: n, clear?}
  //      x/clone {heard, name?}                 a remote from what Detect heard (its id, protocol)
  //      x/remote {id?, name, protocol, remote_id?, variant?, zones, zone_names, all, repeats}
  //      x/remote_delete {id}
  //      x/pair {entity, unpair?, next?}        pair (unpair) an own-id remote's zone; next: the next BLE variant
  //      x/save_key {capture, name, remote?, remote_name?, zone, func, counter?}
  //      x/key {id, name?, zone?, func?, counter?}, x/key_delete {id}
  //      x/test {capture} | {key}               send it once
  // (diagnostics, PROTOCOL.md 11.9.5)
  // GET  x/diag, x/diag_dump (everything, for a bug report), x/layout {remote}
  // POST x/diag {mode?: activity|target|off, channels?: [ch], phase?: base|press, dwell_us?}
  //      x/diag_capture {group} | {burst}     a raw group / a BLE burst as a capture (then x/save_key)
  //      x/layout_clone {remote, name?, id?, id_from?, id_len?, check?, check_from?, check_at?}
  // (1.3.0, PROTOCOL.md 11.9.6) GET/POST x/rf002: the SN-RF002 family, receive only (rfCall)
  int webCall(const char* nm, bool post, JsonObjectConst in, JsonObject out, String& err) override {
    if (strcmp(nm, "pins") == 0) {
      JsonArray a = out["pins"].to<JsonArray>();
      for (size_t i = 0; i < pins::count(); i++) {
        int pin;
        const char *ow, *role;
        if (!pins::at(i, &pin, &ow, &role)) break;
        JsonObject o = a.add<JsonObject>();
        o["pin"] = pin; o["module"] = ow; o["role"] = role;
      }
      return 200;
    }
    if (strcmp(nm, "variants") == 0) {
      JsonArray a = out["variants"].to<JsonArray>();
      for (int v = 0; v < bl::N_VARIANTS; v++) {
        JsonObject o = a.add<JsonObject>();
        o["name"] = bl::variant(v)->name; o["label"] = bl::variant(v)->label;
      }
      JsonArray p = out["protocols"].to<JsonArray>();
      for (int i = 1; i < P_COUNT; i++) {
        JsonObject o = p.add<JsonObject>();
        o["name"] = protoName(i); o["label"] = protoLabel(i);
        o["backend"] = i == P_BLE ? "ble" : i == P_RAW ? "any" : i == P_RF002 ? "rf002" : "nrf24";
        if (i == P_RF002) o["receive_only"] = true;
        Caps c = capsOf(i);
        o["zones"] = c.zones;
      }
      return 200;
    }
    if (!set_.enabled || !m_) { err = "the module is off: switch it on first"; return 409; }
    if (strcmp(nm, "radio_test") == 0) {
      // the loop task starts the radio again (isChipConnected, the + variant) and says what it found
      if (post) {
        if (!set_.nrf) { err = "the nRF24L01+ is switched off in these settings"; return 409; }
        nrfTestAt_ = (uint32_t)millis() | 1u;
        nrfTest_[0] = 0;
        hwDirty_ = true;
      }
      out["running"] = nrfTestAt_ != 0;
      if (!nrfTestAt_ && test_.done) dg::testOut(test_, out);   // ok, text, steps, tx, rx, measure
      out["ok"] = nrfTestOk_;
      out["text"] = nrfTest_;
      return post ? 202 : 200;
    }
    if (strcmp(nm, "detect") == 0) {
      if (post) {
        const char* md = in["mode"] | "detect";
        int want = !strcmp(md, "detect") ? RM_DETECT : !strcmp(md, "sniff") ? RM_SNIFF : !strcmp(md, "listen") ? RM_LISTEN
                   : !strcmp(md, "off") ? RM_IDLE : -1;
        if (want < 0) { err = "mode: detect, sniff, listen or off"; return 400; }
        if ((want == RM_SNIFF || want == RM_LISTEN) && !set_.nrf && !set_.ble) { err = "no backend"; return 409; }
        if (want == RM_LISTEN) {
          const Sniff* sn = sniffOf(in["sniff"] | 0u);
          if (!sn) { err = "sniff: choose a row the sniffer heard"; return 404; }
          if (!nrfUp_) { err = "the nRF24L01+ is not up"; return 409; }
          setListen(*sn);
        }
        if (in["clear"] | false) clearFinds();
        setMode((uint8_t)want);
      }
      detectOut(out);
      return 200;
    }
    if (strcmp(nm, "diag") == 0) {
      if (post) {
        int st = diagCall(in, err);
        if (st) return st;
      }
      diagOut(out, false);
      return 200;
    }
    if (strcmp(nm, "diag_dump") == 0) { diagOut(out, true); return 200; }
    if (strcmp(nm, "layout") == 0) return layoutCall(in, out, err, false);
    if (strcmp(nm, "rf002") == 0) return rfCall(post, in, out, err);
    if (!post) { err = "POST"; return 405; }
    if (strcmp(nm, "diag_capture") == 0) return diagCapture(in, out, err);
    if (strcmp(nm, "layout_clone") == 0) return layoutCall(in, out, err, true);
    if (strcmp(nm, "clone") == 0) return cloneHeard(in, out, err);
    if (strcmp(nm, "remote") == 0) return remoteSave(in, out, err);
    if (strcmp(nm, "remote_delete") == 0) return remoteDelete(in["id"] | "", err);
    if (strcmp(nm, "pair") == 0) return pairCall(in, out, err);
    if (strcmp(nm, "save_key") == 0) return saveKey(in, out, err);
    if (strcmp(nm, "key") == 0) return keyEdit(in, err);
    if (strcmp(nm, "key_delete") == 0) return keyDelete(in["id"] | "", err);
    if (strcmp(nm, "test") == 0) {
      Work w{};
      CommandResult r = CommandResult::fail(400, "capture or key");
      if (!in["capture"].isNull()) {
        const Capt* c = captOf(in["capture"] | 0u);
        if (!c) { err = "no such capture"; return 404; }
        if (!canSendKey(c->k)) { err = "its radio is not up"; return 409; }
        w.kind = W_CAPT;
        w.capt = c->n;
        r = queue("lightremote.detect", "test", w);
      } else if (in["key"].is<const char*>()) {
        int ki = keyIndex(in["key"].as<const char*>());
        if (ki < 0) { err = "unknown key"; return 404; }
        char eid[48];
        r = command(keyEid((size_t)ki, eid), "press", JsonObjectConst());
      }
      if (r.status != 202) { err = r.error; return r.status; }
      out["job"] = r.job;
      return 202;
    }
    err = "not found";
    return 404;
  }

  // ---- CLI -----------------------------------------------------------------------------------------------------
  void cliHelp(Print& p) override {
    p.println("lightremote info                  on/off, radios, remotes, lights and keys");
    p.println("lightremote on|off                switch the module on or off (off is the default)");
    p.println("lightremote detect|sniff [stop]   listen for remotes (3 min); sniff: unknown 2.4 GHz too");
    p.println("lightremote pair <entity> [unpair]  pair the gateway's id with a lamp's zone");
    p.println("lightremote do <entity> <action> [attr value]  e.g. do lightremote.living_1 set brightness 40");
  }

  bool cliCommand(Print& p, int argc, char** argv) override {
    const char* sub = argc >= 2 ? argv[1] : "info";
    if (strcmp(sub, "info") == 0) {
      p.printf("lightremote: %s; nRF24 %s%s%s, BLE %s, repeats %u\n", set_.enabled ? "on" : "off",
               set_.nrf ? (nrfUp_ ? "up" : "down") : "off", nrfProblem_[0] && set_.nrf ? ": " : "", set_.nrf ? nrfProblem_ : "",
               set_.ble ? "on" : "off", set_.repeats);
      if (set_.nrf) p.printf("  SCK %d MISO %d MOSI %d CSN %d CE %d IRQ %d PA %u\n", set_.sck, set_.miso, set_.mosi, set_.csn, set_.ce, set_.irq, set_.pa);
      char eid[48], t[12], code[80];
      for (size_t ri = 0; m_ && ri < nRem_; ri++) {
        const Remote& r = m_->rem[ri];
        ridText(r.rid, t);
        p.printf("  %s \"%s\" %s %s%s, %u zone%s\n", r.id, r.name, protoName(r.proto), r.proto == P_RAW ? "" : t,
                 r.cloned ? " (cloned)" : "", r.zones, r.zones == 1 ? "" : "s");
        for (uint8_t z = 0; z <= r.zones; z++) {
          if (!lightExists(ri, z)) continue;
          const Light& l = m_->lt[ri][z];
          p.printf("    %s: %s %u%% %u K %s\n", lightEid(ri, z, eid), l.on ? "on" : "off", l.bright, kelvinOf(l.mired), modeName(l.mode));
        }
      }
      for (size_t ki = 0; m_ && ki < nKeys_; ki++) {
        keyCode(m_->keys[ki], code, sizeof code);
        p.printf("  key %s \"%s\" (%s, zone %u, %s): %s\n", m_->keys[ki].id, m_->keys[ki].name, m_->keys[ki].remote,
                 m_->keys[ki].zone, opName(m_->keys[ki].func), code);
      }
      return true;
    }
    if ((strcmp(sub, "on") == 0 || strcmp(sub, "off") == 0) && argc == 2) {
      JsonDocument d(jsonAlloc());
      d["enabled"] = strcmp(sub, "on") == 0;
      String err;
      if (!settingsSet(d.as<JsonObjectConst>(), err)) p.println(err);
      else cliCommand(p, 1, argv);
      return true;
    }
    if (strcmp(sub, "detect") == 0 || strcmp(sub, "sniff") == 0) {
      if (!set_.enabled || !m_) { p.println("switch it on first: lightremote on"); return true; }
      bool stop = argc == 3 && strcmp(argv[2], "stop") == 0;
      cliDetect_ = !stop;
      setMode(stop ? RM_IDLE : sub[0] == 'd' ? RM_DETECT : RM_SNIFF);
      p.println(stop ? "stopped" : "listening: press the keys of your remote (3 min); `lightremote info` after");
      return true;
    }
    if ((strcmp(sub, "pair") == 0 || strcmp(sub, "do") == 0) && argc >= 3) {
      if (!set_.enabled || !m_) { p.println("switch it on first: lightremote on"); return true; }
      JsonDocument d(jsonAlloc());
      const char* act = "pair";
      if (sub[0] == 'p') {
        if (argc == 4 && strcmp(argv[3], "unpair") == 0) act = "unpair";
      } else {
        if (argc < 4) return false;
        act = argv[3];
        if (argc >= 6) {
          d["attr"] = argv[4];
          char* end = nullptr;
          long v = strtol(argv[5], &end, 10);
          if (end && !*end) d["value"] = v;
          else d["value"] = argv[5];
        }
      }
      CommandResult r = command(argv[2], act, d.as<JsonObjectConst>());
      p.println(r.status == 202 ? (String("sent, job ") + r.job).c_str() : r.error.c_str());
      return true;
    }
    return false;
  }

  // ---- the BLE scanner's listener (BLE task, with the gateway lock) ---------------------------------------------
  void onAdvert(const bleadv::Advert& a, uint32_t now) override {
    if (!set_.enabled || !set_.ble || !m_) return;
    if (mode_ == RM_DETECT || mode_ == RM_SNIFF) {
      cnt_.bleAdv++;
      m_->bb.add(a.mac, a.addrType, a.rssi, a.data, a.len, now);
    }
    bl::Frame f;
    if (bl::parse(a.data, a.len, &f)) {
      if (mode_ != RM_IDLE) cnt_.bleLamp++;
      uint32_t key = f.id ^ ((uint32_t)f.seq << 24) ^ f.seed ^ ((uint32_t)f.cmd << 8);
      if (!rep_.fresh(key, now, DEDUP_MS)) return;
      Key ks[2];
      size_t nk = bl::keysOf(f, ks);
      if (mode_ != RM_IDLE) heardAdd(B_BLE, P_BLE, f.variant, f.id, nk ? ks[0].op : (uint8_t)OP_NONE, f.group, a.rssi, nullptr, 0);
      for (size_t ri = 0; ri < nRem_; ri++) {
        Remote& r = m_->rem[ri];
        if (r.proto != P_BLE || r.rid != f.id) continue;
        if (r.variant != f.variant) { r.variant = f.variant; saveRemotes(); }   // it told us its variant
        for (size_t i = 0; i < nk; i++) applyKey(ri, ks[i], SRC_HEARD);
        if (nk) report(ri, ks[0], nullptr, -1);
      }
      return;
    }
    // a learned BLE key
    for (size_t ki = 0; ki < nKeys_; ki++) {
      const RawKey& k = m_->keys[ki];
      if (k.backend != B_BLE || k.len != a.len) continue;
      RawKey h = k;
      memcpy(h.data, a.data, a.len);
      if (!sameKey(k, h)) continue;
      if (!rep_.fresh(0xB1E0000u ^ (uint32_t)ki, now, DEDUP_MS)) return;
      heardKey(ki);
      return;
    }
    // Detect / Sniff: what looks like a lamp remote (its family's header), or (sniff) a burst of adverts
    if (mode_ == RM_DETECT || mode_ == RM_SNIFF) {
      bool fam = bleFamily(a.data, a.len) != BF_NONE;
      if (fam || (mode_ == RM_SNIFF && bursty(a.mac, now))) {
        RawKey k;
        memset(&k, 0, sizeof k);
        k.backend = B_BLE;
        k.len = a.len > 31 ? 31 : a.len;
        memcpy(k.data, a.data, k.len);
        k.ctr = -1;
        captAdd(k, a.rssi);
      }
    }
  }

  // ---- the BLE job's end (BLE task) ------------------------------------------------------------------------------
  void advDone(const Work& w, bool ok, const char* msg) {
    Guard g;
    finishWork(w, ok, msg);
  }

 private:
  Settings set_;
  Mem* m_ = nullptr;
  size_t nRem_ = 0, nKeys_ = 0;
  Work q_[QUEUE];
  size_t qn_ = 0;
  uint8_t mode_ = RM_IDLE;
  uint32_t modeUntil_ = 0;
  bool cliDetect_ = false;
  Slot listen_;
  uint32_t findN_ = 0;
  bool hwDirty_ = true, slotsDirty_ = true;
  bool nrfUp_ = false, nrfPlus_ = false, bleSub_ = false;
  char nrfProblem_[112] = "";
  char nrfTest_[320] = "";     // the last "Test radio" (x/radio_test), its one line
  uint32_t nrfTestAt_ = 0;     // millis() it was asked; 0 = done
  uint32_t efrPoll_ = 0;       // (EFR32) when the EFR32's readiness was last looked at
  bool nrfTestOk_ = false;
  // (1.3.0) the SN-RF002 receiver (lr_rf002.h)
  uint8_t rfSync_[4] = {0x41, 0x44, 0x29, 0x54};
  rf002::Presses rfPress_{};
  rf002::Park rfPark_{};
  rf002::Learner rfLearn_{};
  char rfLearnRemote_[ID_LEN] = "";
  char rfLearnMsg_[120] = "";
  uint32_t rfLearnAt_ = 0, rfFindUntil_ = 0;
  uint32_t rfFrames_ = 0, rfBad_ = 0, rfPresses_ = 0, rfSeenN_ = 0;
  dg::RadioTest test_ = {};    // ... step by step (lr_diag.h)
  uint8_t measureSet_ = 0;     // channel activity's measure: 0 auto (by the last test), 1 RPD, 2 noise captures
  uint8_t measure() const { return measureSet_ ? (uint8_t)(measureSet_ - 1) : test_.done ? dg::measureFor(test_.rxv) : (uint8_t)dg::MS_RPD; }
  led::SaveDebounce deb_;
  irrf::Repeat rep_;
  irrf::Repeat repNrf_;
  // the loop task's own
  Slot slots_[MAX_SLOTS];
  size_t nSlots_ = 0, slotI_ = 0;
  uint32_t slotAt_ = 0, sweep_ = 0;
  uint8_t mode0_ = 0xFF;
  // the radio diagnostics (under the lock; lr_diag.h): what each radio heard, decoded or not
  struct Cnt {
    uint32_t rx[N_RADIOS], ok[N_RADIOS];   // Detect: per Mi-Light radio, packets at its sync word / decoded
    uint32_t sniffRx, sniffKnown;          // Sniff / targeted: captures / recognised
    uint32_t bleAdv, bleLamp;              // adverts seen while detecting / of a known lamp family
  };
  Cnt cnt_{};
  uint8_t diagPhase_ = dg::PH_BASE;        // the baseline window (nothing pressed), then the pressing one
  bool phaseManual_ = false;
  uint32_t diagStart_ = 0;
  uint8_t tch_[4] = {0};                   // the targeted sniff's channels
  uint8_t tn_ = 0;
  uint16_t dwellUs_ = 1000;                // the RPD sweep's dwell per channel
  bool rpd_ = false;                       // RPD as the packet being handled came
  dg::RegDump regs_{};                     // the nRF24's registers, read back after a set-up
  uint32_t regsAt_ = 0;

  // ---- ids ------------------------------------------------------------------------------------------------------
  const char* lightEid(size_t ri, uint8_t z, char out[48]) const {
    char part[ID_LEN + 8];
    lightId(m_->rem[ri], z, part, sizeof part);
    snprintf(out, 48, "lightremote.%s", part);
    return out;
  }
  const char* keyEid(size_t ki, char out[48]) const {
    snprintf(out, 48, "lightremote.%s", m_->keys[ki].id);
    return out;
  }
  bool lightOf(const char* eid, int* ri, uint8_t* z) const {
    if (!set_.enabled || !m_ || !eid || strncmp(eid, "lightremote.", 12) != 0) return false;
    char e[48];
    for (size_t i = 0; i < nRem_; i++)
      for (uint8_t k = 0; k <= m_->rem[i].zones; k++)
        if (lightExists(i, k) && strcmp(lightEid(i, k, e), eid) == 0) { *ri = (int)i; *z = k; return true; }
    return false;
  }
  int keyOf(const char* eid) const {
    if (!set_.enabled || !m_ || !eid || strncmp(eid, "lightremote.", 12) != 0) return -1;
    return keyIndex(eid + 12);
  }
  int keyIndex(const char* id) const {
    for (size_t i = 0; m_ && id && i < nKeys_; i++)
      if (strcmp(m_->keys[i].id, id) == 0) return (int)i;
    return -1;
  }
  int remoteIndex(const char* id) const {
    for (size_t i = 0; m_ && id && i < nRem_; i++)
      if (strcmp(m_->rem[i].id, id) == 0) return (int)i;
    return -1;
  }
  // An id part not taken by a remote's light or a key.
  bool idTaken(const char* id, int exceptRemote, int exceptKey) const {
    for (size_t i = 0; m_ && i < nRem_; i++) {
      if ((int)i == exceptRemote) continue;
      if (strcmp(m_->rem[i].id, id) == 0) return true;
      size_t l = strlen(m_->rem[i].id);
      if (!strncmp(id, m_->rem[i].id, l) && id[l] == '_') return true;   // looks like one of its lights
    }
    for (size_t i = 0; m_ && i < nKeys_; i++)
      if ((int)i != exceptKey && strcmp(m_->keys[i].id, id) == 0) return true;
    return false;
  }
  void uniqueId(char* id, int exceptRemote, int exceptKey) const {
    char base[ID_LEN];
    copyStr(base, sizeof base, id);
    for (int k = 2; idTaken(id, exceptRemote, exceptKey) && k < 100; k++) {
      char tmp[ID_LEN];
      snprintf(tmp, sizeof tmp, "%.11s_%d", base, k);
      copyStr(id, ID_LEN, tmp);
    }
  }

  // ---- features ---------------------------------------------------------------------------------------------------
  Feat featFor(size_t ri, uint8_t z) const {
    const Remote& r = m_->rem[ri];
    if (r.proto == P_RAW || r.proto == P_RF002) return featRaw(m_->keys, nKeys_, r.id, z);
    Feat f = featOf(r.proto);
    if (z == 0) f.pair = false;   // a lamp pairs with a zone
    return f;
  }
  bool lightExists(size_t ri, uint8_t z) const {
    const Remote& r = m_->rem[ri];
    if (z == 0 && !r.all) return false;
    if (r.proto != P_RAW && r.proto != P_RF002) return true;
    Feat f = featRaw(m_->keys, nKeys_, r.id, z);
    return f.onoff || f.toggle || f.bright || f.brightStep || f.ct || f.ctStep || f.night || f.full || f.half;
  }
  const char* rawBackend(const char* rid) const {
    bool n = false, b = false;
    for (size_t i = 0; i < nKeys_; i++)
      if (!strcmp(m_->keys[i].remote, rid)) (m_->keys[i].backend == B_BLE ? b : n) = true;
    return n && b ? "both" : b ? "ble" : n ? "nrf24" : "none";
  }
  bool canSendRemote(const Remote& r) const {
    if (r.proto == P_BLE) return set_.ble && ble::available();
    if (r.proto == P_RAW) return true;   // checked per key
    if (r.proto == P_RF002) return false;   // receive only
    return set_.nrf && nrfUp_;
  }
  bool canSendKey(const RawKey& k) const {
    if (k.backend == B_RF002) return false;   // receive only (a rolling code with anti-replay)
    return k.backend == B_BLE ? set_.ble && ble::available() : set_.nrf && nrfUp_;
  }

  static void numAttr(JsonArray at, const char* key, const char* label, const char* unit, int mn, int mx, int step) {
    JsonObject o = at.add<JsonObject>();
    o["key"] = key; o["label"] = label; o["type"] = "number"; o["unit"] = unit; o["min"] = mn; o["max"] = mx; o["step"] = step;
  }
  static JsonObject itemField(JsonArray it, const char* key, const char* label, const char* type, bool ro) {
    JsonObject x = it.add<JsonObject>();
    x["key"] = key; x["label"] = label; x["type"] = type;
    if (ro) x["readonly"] = true;
    return x;
  }
  static void pinField(JsonArray f, const char* key, const char* label, const char* help) {
    JsonObject o = fieldOut(f, key, label, "number", help);
    o["min"] = -1; o["max"] = 48;
  }

  void lightState(size_t ri, uint8_t z, JsonObject st) {
    const Remote& r = m_->rem[ri];
    const Light& l = m_->lt[ri][z];
    Feat f = featFor(ri, z);
    bool avail = r.proto == P_BLE ? set_.ble : r.proto == P_RAW || r.proto == P_RF002 ? true : set_.nrf && nrfUp_;
    if (r.proto == P_RAW) {
      int k = rawKeyFor(m_->keys, nKeys_, r.id, z, OP_ON);
      if (k < 0) k = rawKeyFor(m_->keys, nKeys_, r.id, z, OP_TOGGLE);
      if (k >= 0) avail = canSendKey(m_->keys[k]);
    }
    st["available"] = avail;
    st["value"] = l.on ? "on" : "off";
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (f.bright || f.brightStep) a["brightness"] = l.bright;
    if (f.ct || f.ctStep) { a["color_temp"] = l.mired; a["kelvin"] = kelvinOf(l.mired); }
    if (f.color) {
      a["hue"] = l.hue;
      char hx[8];
      colorHex(l.hue, f.sat ? l.sat : 100, hx);
      a["color"] = hx;
    }
    if (f.sat) a["saturation"] = l.sat;
    if (f.night || f.color || f.white) a["mode"] = modeName(l.mode);
    a["night"] = l.mode == LM_NIGHT && l.on;
    a["assumed"] = true;
    if (l.heard) a["heard"] = l.heard; else a["heard"] = nullptr;
    a["source"] = l.source == SRC_HEARD ? "heard" : l.source == SRC_SENT ? "sent" : "none";
    if (r.proto == P_BLE) a["variant"] = bl::variant(r.variant)->name;
    m_->last[ri][z].put(st);
  }

  void keyState(size_t ki, JsonObject st) {
    const RawKey& k = m_->keys[ki];
    st["available"] = canSendKey(k);
    st["value"] = nullptr;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    char code[80];
    keyCode(k, code, sizeof code);
    a["code"] = code;
    a["presses"] = m_->kpress[ki];
    m_->klast[ki].put(st);
  }

  static void colorHex(int hue, int sat, char out[8]) {
    // HSV with V = 1
    float h = (float)(hue % 360) / 60.0f, s = (float)sat / 100.0f;
    int i = (int)h;
    float f = h - (float)i, p = 1 - s, q = 1 - s * f, t = 1 - s * (1 - f);
    float r = 1, g = 1, b = 1;
    switch (i) {
      case 0: r = 1; g = t; b = p; break;
      case 1: r = q; g = 1; b = p; break;
      case 2: r = p; g = 1; b = t; break;
      case 3: r = p; g = q; b = 1; break;
      case 4: r = t; g = p; b = 1; break;
      default: r = 1; g = p; b = q; break;
    }
    snprintf(out, 8, "#%02x%02x%02x", (int)(r * 255 + 0.5f), (int)(g * 255 + 0.5f), (int)(b * 255 + 0.5f));
  }
  static bool parseColor(const char* s, int* hue, int* sat) {
    uint8_t rgb[3];
    size_t n = 0;
    if (!s || s[0] != '#' || strlen(s) != 7 || !hexIn(s + 1, rgb, 3, &n) || n != 3) return false;
    int mx = rgb[0] > rgb[1] ? (rgb[0] > rgb[2] ? rgb[0] : rgb[2]) : (rgb[1] > rgb[2] ? rgb[1] : rgb[2]);
    int mn = rgb[0] < rgb[1] ? (rgb[0] < rgb[2] ? rgb[0] : rgb[2]) : (rgb[1] < rgb[2] ? rgb[1] : rgb[2]);
    int d = mx - mn;
    float h = 0;
    if (d) {
      if (mx == rgb[0]) h = 60.0f * (float)(rgb[1] - rgb[2]) / (float)d;
      else if (mx == rgb[1]) h = 60.0f * (2.0f + (float)(rgb[2] - rgb[0]) / (float)d);
      else h = 60.0f * (4.0f + (float)(rgb[0] - rgb[1]) / (float)d);
    }
    if (h < 0) h += 360;
    *hue = (int)(h + 0.5f) % 360;
    *sat = mx ? d * 100 / mx : 0;
    return true;
  }

  // ---- commands into ops --------------------------------------------------------------------------------------------
  bool opsFor(size_t ri, uint8_t z, const char* action, JsonObjectConst args, Work& w, String& err) {
    Feat f = featFor(ri, z);
    const Light& l = m_->lt[ri][z];
    auto add = [&](uint8_t op, int v) -> bool {
      if (w.nops >= MAX_OPS) { err = "at most 4 values at once"; return false; }
      w.op[w.nops] = op; w.val[w.nops] = (int16_t)v; w.nops++;
      return true;
    };
    struct { const char* a; uint8_t op; bool ok; } simple[] = {
        {"on", OP_ON, f.onoff || f.toggle}, {"off", OP_OFF, f.onoff || f.toggle}, {"night", OP_NIGHT, f.night},
        {"white", OP_WHITE, f.white}, {"full", OP_FULL, f.full}, {"half", OP_HALF, f.half}, {"mode", OP_MODE, f.modes},
        {"speed_up", OP_SPEED_UP, f.modes}, {"speed_down", OP_SPEED_DOWN, f.modes}, {"pair", OP_PAIR, f.pair},
        {"unpair", OP_UNPAIR, f.pair}};
    if (strcmp(action, "toggle") == 0) {
      if (!(f.onoff || f.toggle)) { err = "it has no on/off"; return false; }
      return add(l.on ? OP_OFF : OP_ON, 0);
    }
    for (auto& s : simple)
      if (strcmp(action, s.a) == 0) {
        if (!s.ok) { err = String("it has no ") + action; return false; }
        return add(s.op, args["value"] | 0);
      }
    bool step = strcmp(action, "step") == 0;
    if (!step && strcmp(action, "set") != 0) { err = "unknown action"; return false; }
    auto one = [&](const char* attr, JsonVariantConst v) -> bool {
      long x = 0;
      bool num = jsonLong(v, &x);
      if (step) {
        if (!num) { err = String(attr) + ": a number to step by"; return false; }
        if (!strcmp(attr, "brightness")) { x += l.bright; if (x < 1) x = 1; if (x > 100) x = 100; }
        else if (!strcmp(attr, "color_temp")) { x += l.mired; if (x < MIRED_MIN) x = MIRED_MIN; if (x > MIRED_MAX) x = MIRED_MAX; }
        else if (!strcmp(attr, "hue")) x = ((x + l.hue) % 360 + 360) % 360;
        else if (!strcmp(attr, "saturation")) { x += l.sat; if (x < 0) x = 0; if (x > 100) x = 100; }
        else { err = String(attr) + ": cannot be stepped"; return false; }
      }
      if (!strcmp(attr, "brightness")) {
        if (!(f.bright || f.brightStep)) { err = "brightness: it has none"; return false; }
        if (!num || x < 0 || x > 100) { err = "brightness: 0 to 100"; return false; }
        if (!f.bright) { err = "brightness: only up/down keys are learned"; return false; }
        return add(x == 0 ? OP_OFF : OP_BRIGHT, (int)x);
      }
      if (!strcmp(attr, "color_temp") || !strcmp(attr, "kelvin")) {
        if (!(f.ct || f.ctStep)) { err = "color_temp: it has none"; return false; }
        if (!num) { err = String(attr) + ": a number"; return false; }
        if (attr[0] == 'k') x = x ? miredOf((uint16_t)(x > 65000 ? 65000 : x)) : 0;
        if (x < MIRED_MIN || x > MIRED_MAX) { err = "color_temp: 153 to 370 mired (6500-2700 K)"; return false; }
        if (!f.ct) { err = "color_temp: only warmer/cooler keys are learned"; return false; }
        return add(OP_CT, (int)x);
      }
      if (!strcmp(attr, "hue")) {
        if (!f.color) { err = "hue: it has no colour"; return false; }
        if (!num || x < 0 || x > 359) { err = "hue: 0 to 359"; return false; }
        return add(OP_HUE, (int)x);
      }
      if (!strcmp(attr, "saturation")) {
        if (!f.sat) { err = "saturation: it has none"; return false; }
        if (!num || x < 0 || x > 100) { err = "saturation: 0 to 100"; return false; }
        return add(OP_SAT, (int)x);
      }
      if (!strcmp(attr, "color")) {
        int h, s;
        if (!f.color) { err = "color: it has no colour"; return false; }
        if (!parseColor(v.as<const char*>(), &h, &s)) { err = "color: #rrggbb"; return false; }
        if (!add(OP_HUE, h)) return false;
        return !f.sat || add(OP_SAT, s);
      }
      if (!strcmp(attr, "mode")) {
        const char* m = v.as<const char*>();
        if (m && !strcmp(m, "white") && (f.white || f.ct || f.night)) return add(f.white ? OP_WHITE : OP_CT, l.mired);
        if (m && !strcmp(m, "night") && f.night) return add(OP_NIGHT, 0);
        if (m && !strcmp(m, "color") && f.color) return add(OP_HUE, l.hue);
        err = "mode: white, color or night (as it has them)";
        return false;
      }
      if (!strcmp(attr, "on") || !strcmp(attr, "state")) {
        bool b = v.is<bool>() ? v.as<bool>() : num ? x != 0 : (v.as<const char*>() && !strcasecmp(v.as<const char*>(), "on"));
        return add(b ? OP_ON : OP_OFF, 0);
      }
      err = String(attr) + ": unknown";
      return false;
    };
    if (args["values"].is<JsonObjectConst>()) {
      for (JsonPairConst kv : args["values"].as<JsonObjectConst>())
        if (!one(kv.key().c_str(), kv.value())) return false;
    } else {
      const char* attr = args["attr"] | "brightness";
      JsonVariantConst v = step && !args["delta"].isNull() ? args["delta"] : args["value"];
      if (v.isNull()) { err = "value: missing"; return false; }
      if (!one(attr, v)) return false;
    }
    if (!w.nops) { err = "nothing to set"; return false; }
    return true;
  }

  CommandResult queue(const char* eid, const char* action, Work& w) {
    if (qn_ >= QUEUE) return CommandResult::fail(409, "busy: commands are waiting to be sent");
    jobs::create(eid, action, w.job);
    q_[qn_++] = w;
    return CommandResult::accepted(w.job);
  }

  void emitAll(const char* what) {
    if (!m_) return;
    char eid[48];
    for (size_t ri = 0; ri < nRem_; ri++)
      for (uint8_t z = 0; z <= m_->rem[ri].zones; z++)
        if (lightExists(ri, z)) events::emitEntity(lightEid(ri, z, eid), what);
    for (size_t ki = 0; ki < nKeys_; ki++)
      if (m_->keys[ki].backend != B_RF002) events::emitEntity(keyEid(ki, eid), what);
    for (size_t ri = 0; ri < nRem_; ri++)
      if (m_->rem[ri].proto == P_RF002) events::emitEntity(remoteEid(ri, eid), what);
  }

  // ---- the assumed state ------------------------------------------------------------------------------------------------
  // Under the lock. Zone 0 is every zone of the remote (and its "all" light).
  void applyKey(size_t ri, const Key& k, uint8_t src) {
    const Remote& r = m_->rem[ri];
    char eid[48];
    for (uint8_t z = 0; z <= r.zones; z++) {
      if (k.zone != 0 && z != k.zone) continue;
      Light& l = m_->lt[ri][z];
      bool ch = apply(&l, k);
      if (src == SRC_HEARD) l.heard = nowUnix();
      if (l.source != src) { l.source = src; ch = true; }
      if (ch && lightExists(ri, z)) {
        deb_.changed();
        events::emitEntity(lightEid(ri, z, eid), "state");
      }
    }
  }

  void report(size_t ri, const Key& k, const char* keyName, int ki) {
    if (!set_.report) return;
    const Remote& r = m_->rem[ri];
    JsonDocument d(jsonAlloc());
    d["module"] = MOD;
    JsonObject co = d["code"].to<JsonObject>();
    co["protocol"] = protoName(r.proto);
    char t[12], eid[48];
    if (r.proto == P_RAW || r.proto == P_RF002) co["remote"] = r.id;
    else { ridText(r.rid, t); co["remote"] = t; }
    co["zone"] = k.zone;
    co["key"] = opName(k.op);
    if (k.op == OP_BRIGHT || k.op == OP_CT || k.op == OP_HUE || k.op == OP_SAT) co["value"] = k.value;
    if (keyName) co["name"] = keyName;
    if (lightExists(ri, k.zone)) d["light"] = lightEid(ri, k.zone, eid);
    if (ki >= 0) d["button"] = keyEid((size_t)ki, eid);
    String json;
    serializeJson(d, json);
    events::emitGateway("lr_received", json.c_str());
  }

  void reportUnknown(int proto, uint32_t rid, const Key& k) {
    if (!set_.report) return;
    JsonDocument d(jsonAlloc());
    d["module"] = MOD;
    JsonObject co = d["code"].to<JsonObject>();
    char t[12];
    ridText(rid, t);
    co["protocol"] = protoName(proto);
    co["remote"] = t;
    co["zone"] = k.zone;
    co["key"] = opName(k.op);
    String json;
    serializeJson(d, json);
    events::emitGateway("lr_received", json.c_str());
  }

  // A learned key heard (its remote's original pressed): its light's state, an event.
  void heardKey(size_t ki) {
    RawKey& k = m_->keys[ki];
    int ri = remoteIndex(k.remote);
    m_->kpress[ki]++;
    Key key{k.func, k.zone, 0};
    if (ri >= 0) {
      if (k.func == OP_TOGGLE) key.op = m_->lt[ri][k.zone].on ? OP_OFF : OP_ON;
      if (key.op != OP_NONE) applyKey((size_t)ri, key, SRC_HEARD);
      report((size_t)ri, key, k.name, (int)ki);
    }
    char eid[48];
    events::emitEntity(keyEid(ki, eid), "state");
  }

  void onMilight(const Msg& m, int8_t rssi, const uint8_t* plain, size_t plen) {
    uint32_t now = (uint32_t)millis();
    uint32_t dk = ((uint32_t)m.id << 8) ^ m.seq ^ ((uint32_t)m.cmd << 24) ^ ((uint32_t)m.proto << 4) ^ m.arg;
    if (!repNrf_.fresh(dk, now, DEDUP_MS)) return;
    Key k;
    bool known = interpret(m, &k);
    if (mode_ != RM_IDLE) heardAdd(B_NRF24, m.proto, 0, m.id, known ? k.op : (uint8_t)OP_NONE, known ? k.zone : m.zone, rssi, plain, plen);
    bool mine = false;
    for (size_t ri = 0; ri < nRem_; ri++) {
      Remote& r = m_->rem[ri];
      if (r.proto != m.proto || r.rid != m.id) continue;
      mine = true;
      if (r.cloned && plen && plen <= 9) { memcpy(r.tmpl, plain, plen); r.tlen = (uint8_t)plen; }
      if (!known) continue;
      applyKey(ri, k, SRC_HEARD);
      report(ri, k, nullptr, -1);
    }
    if (!mine && known && mode_ != RM_IDLE) reportUnknown(m.proto, m.id, k);
  }

  // ---- (1.3.0) the SN-RF002 remotes: receive only (lr_rf002.h, PROTOCOL.md 11.9.6) ------------------------------------
  const char* remoteEid(size_t ri, char out[48]) const {
    snprintf(out, 48, "lightremote.%s", m_->rem[ri].id);
    return out;
  }
  // the remote of an SN-RF002 input button entity, -1 for anything else
  int rfRemoteOf(const char* eid) const {
    if (!set_.enabled || !m_ || !eid || strncmp(eid, "lightremote.", 12) != 0) return -1;
    int ri = remoteIndex(eid + 12);
    return ri >= 0 && m_->rem[ri].proto == P_RF002 ? ri : -1;
  }
  void remoteState(size_t ri, JsonObject st) {
    st["available"] = set_.nrf && nrfUp_;
    st["value"] = m_->rfLast[ri][0] ? (const char*)m_->rfLast[ri] : nullptr;
    st["busy"] = false;
    JsonObject a = st["attrs"].to<JsonObject>();
    if (m_->rfLast[ri][0]) a["press"] = (const char*)m_->rfLast[ri];
    else a["press"] = nullptr;
    a["presses"] = m_->rfCount[ri];
    if (m_->rfAt[ri]) a["at"] = m_->rfAt[ri];
    st["last"] = nullptr;
  }
  // something to listen for: a remote of the family, Find, or naming its keys
  bool rfWanted() const {
    if (rfFindUntil_ || rfLearn_.active) return true;
    for (size_t i = 0; m_ && i < nRem_; i++)
      if (m_->rem[i].proto == P_RF002) return true;
    return false;
  }
  int rfKeyOf(size_t ri, uint16_t cmd) const {
    for (size_t ki = 0; ki < nKeys_; ki++) {
      const RawKey& k = m_->keys[ki];
      if (k.backend == B_RF002 && !strcmp(k.remote, m_->rem[ri].id) && (uint16_t)(k.data[0] << 8 | k.data[1]) == cmd) return (int)ki;
    }
    return -1;
  }

  // Under the lock: a frame of the family heard (s: the slot it came on).
  void onRf002(const Slot& s, const uint8_t* buf) {
    rf002::Frame f;
    if (!rf002::parse(buf, s.len, &f)) { rfBad_++; return; }
    rfFrames_++;
    uint32_t now = (uint32_t)millis();
    rfPark_.heard(now);
    if (!rfPress_.fresh(f, now)) return;   // a repeat of the press (the same rolling code)
    rfPresses_++;
    int ri = -1;
    for (size_t i = 0; i < nRem_; i++)
      if (m_->rem[i].proto == P_RF002 && !memcmp(m_->rem[i].xid, f.id, rf002::ID_BYTES)) ri = (int)i;
    rfSeenAdd(f, s.ch);
    if (ri < 0) return;
    if (rfLearn_.active && !strcmp(rfLearnRemote_, m_->rem[ri].id)) rfLearnPress((size_t)ri, f.cmd);
    rfPressed((size_t)ri, f.cmd);
  }

  void rfSeenAdd(const rf002::Frame& f, uint8_t ch) {
    RfSeen* x = nullptr;
    for (RfSeen& y : m_->rfSeen)
      if (y.n && !memcmp(y.id, f.id, rf002::ID_BYTES)) { x = &y; break; }
    if (!x) {
      x = &m_->rfSeen[0];
      for (RfSeen& y : m_->rfSeen) {
        if (!y.n) { x = &y; break; }
        if (y.at < x->at) x = &y;
      }
      memset(x, 0, sizeof *x);
      memcpy(x->id, f.id, rf002::ID_BYTES);
      x->n = ++rfSeenN_;
    }
    x->at = nowUnix();
    x->cmd = f.cmd;
    x->ch = ch;
    if (x->presses < 0xFFFF) x->presses++;
  }

  // A press of a known remote: its word (the key's name, else key_<hex>), the press event, its light's state.
  void rfPressed(size_t ri, uint16_t cmd) {
    int ki = rfKeyOf(ri, cmd);
    char word[rf002::KEYNAME_LEN];
    if (ki >= 0) copyStr(word, sizeof word, m_->keys[ki].name);
    else rf002::unnamed(cmd, word);
    copyStr(m_->rfLast[ri], sizeof m_->rfLast[ri], word);
    m_->rfCount[ri]++;
    m_->rfAt[ri] = nowUnix();
    Key key{OP_NONE, 0, 0};
    if (ki >= 0) {
      const RawKey& k = m_->keys[ki];
      key.op = k.func;
      key.zone = k.zone;
      m_->kpress[ki]++;
      if (k.func == OP_TOGGLE) key.op = m_->lt[ri][k.zone].on ? OP_OFF : OP_ON;
      if (key.op != OP_NONE) applyKey(ri, key, SRC_HEARD);
    }
    char eid[48], extra[48];
    snprintf(extra, sizeof extra, "{\"press\":\"%s\"}", word);
    events::emitEntityWith(remoteEid(ri, eid), "press", extra);
    char nm[NAME_LEN + rf002::KEYNAME_LEN + 2];
    snprintf(nm, sizeof nm, "%s %s", m_->rem[ri].name, word);
    report(ri, key, nm, -1);
  }

  // "Name the keys": the press of the key asked for
  void rfLearnPress(size_t ri, uint16_t cmd) {
    char name[rf002::KEYNAME_LEN];
    copyStr(name, sizeof name, rfLearn_.current() ? rfLearn_.current() : "");
    uint8_t r = rfLearn_.press(cmd);
    if (r == rf002::LR_TAKEN) {
      snprintf(rfLearnMsg_, sizeof rfLearnMsg_, "That key is \"%s\" already. Press the key for \"%s\".", rfLearn_.taken, name);
      return;
    }
    if (r != rf002::LR_NAMED && r != rf002::LR_DONE) return;
    rfNameKey(ri, cmd, name);
    if (r == rf002::LR_DONE) snprintf(rfLearnMsg_, sizeof rfLearnMsg_, "\"%s\" named. All keys named.", name);
    else snprintf(rfLearnMsg_, sizeof rfLearnMsg_, "\"%s\" named. Now press \"%s\".", name, rfLearn_.current());
    rfLearnAt_ = (uint32_t)millis();
  }

  // The key cmd of remote ri is called name now (one key per name, one name per key), its function by the name.
  void rfNameKey(size_t ri, uint16_t cmd, const char* name) {
    Remote& r = m_->rem[ri];
    for (size_t ki = nKeys_; ki-- > 0;) {
      const RawKey& k = m_->keys[ki];
      if (k.backend == B_RF002 && !strcmp(k.remote, r.id) && !strcmp(k.name, name) && (uint16_t)(k.data[0] << 8 | k.data[1]) != cmd)
        dropKey(ki);
    }
    emitRemote(ri, "removed");
    int ki = rfKeyOf(ri, cmd);
    if (ki < 0) {
      if (nKeys_ >= MAX_KEYS) { copyStr(rfLearnMsg_, sizeof rfLearnMsg_, "At most 40 keys: delete some first."); return; }
      RawKey k;
      memset(&k, 0, sizeof k);
      k.backend = B_RF002;
      k.len = 2;
      k.data[0] = (uint8_t)(cmd >> 8);
      k.data[1] = (uint8_t)cmd;
      k.ctr = -1;
      copyStr(k.remote, sizeof k.remote, r.id);
      char c[5];
      rf002::cmdText(cmd, c);
      snprintf(k.id, sizeof k.id, "%.10s_%s", r.id, c);
      uniqueId(k.id, -1, -1);
      ki = (int)nKeys_;
      m_->keys[nKeys_] = k;
      m_->kpress[nKeys_] = 0;
      memset(&m_->klast[nKeys_], 0, sizeof(LastR));
      nKeys_++;
    }
    RawKey& k = m_->keys[ki];
    copyStr(k.name, sizeof k.name, name);
    uint8_t op, zone;
    rf002::funcOf(name, &op, &zone);
    k.func = op;
    k.zone = zone;
    if (zone > r.zones) { r.zones = zone; saveRemotes(); }
    String err;
    saveKeys(err);
    emitRemote(ri, "added");
  }

  // GET x/rf002: the family's receiver, what it heard, the naming
  // POST x/rf002 {op: find|add|learn|skip|stop|sync, ...}
  //   find {seconds?}                 listen for any remote of the family (2 min): x/rf002 heard[] lists them
  //   add {heard, name, zones?}       the remote heard as a remote of the gateway (its lights, its presses)
  //   learn {remote, names?: [..]}    name its keys: press each key once as its name is asked for (KEY_SET)
  //   skip / stop                     the current name left unnamed / the naming ended
  //   sync {sync: "41442954"}         the family's sync word (a setting)
  int rfCall(bool post, JsonObjectConst in, JsonObject out, String& err) {
    if (post) {
      const char* op = in["op"] | "";
      uint32_t now = (uint32_t)millis();
      if (!strcmp(op, "find")) {
        if (!set_.nrf) { err = "the nRF24L01+ is switched off in these settings"; return 409; }
        long sec = 120;
        if (!in["seconds"].isNull() && (!jsonLong(in["seconds"], &sec) || sec < 0 || sec > 600)) { err = "seconds: 0 to 600"; return 400; }
        rfFindUntil_ = sec ? (now + (uint32_t)sec * 1000u) | 1u : 0;
        slotsDirty_ = true;
      } else if (!strcmp(op, "add")) {
        const RfSeen* x = nullptr;
        uint32_t n = in["heard"] | 0u;
        for (const RfSeen& y : m_->rfSeen)
          if (y.n && y.n == n) x = &y;
        if (!x) { err = "heard: a remote Find heard"; return 404; }
        for (size_t i = 0; i < nRem_; i++)
          if (m_->rem[i].proto == P_RF002 && !memcmp(m_->rem[i].xid, x->id, rf002::ID_BYTES)) {
            err = String("this remote is ") + m_->rem[i].name + " already";
            return 409;
          }
        Remote r = remoteDefaults();
        r.proto = P_RF002;
        memcpy(r.xid, x->id, rf002::ID_BYTES);
        r.rid = rf002::idHash(r.xid);
        copyStr(r.name, sizeof r.name, in["name"] | "Light remote");
        if (!r.name[0] || !isCleanText(r.name, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
        long z = 1;
        if (!in["zones"].isNull() && (!jsonLong(in["zones"], &z) || z < 1 || z > 4)) { err = "zones: 1 to 4"; return 400; }
        r.zones = (uint8_t)z;
        irrf::makeId(r.name, r.id);
        uniqueId(r.id, -1, -1);
        int st = addRemote(r, out, err);
        if (st != 200) return st;
        slotsDirty_ = true;
      } else if (!strcmp(op, "learn")) {
        int ri = remoteIndex(in["remote"] | "");
        if (ri < 0 || m_->rem[ri].proto != P_RF002) { err = "remote: an SN-RF002 remote of the gateway"; return 404; }
        const char* nm[rf002::MAX_LEARN];
        size_t n = 0;
        JsonArrayConst a = in["names"].as<JsonArrayConst>();
        if (!a.isNull()) {
          for (JsonVariantConst v : a) {
            const char* s = v.as<const char*>();
            if (!s || !rf002::keyNameOk(s)) { err = "names: each a-z, 0-9 and _ (24 at most), starting with a letter"; return 400; }
            if (n < rf002::MAX_LEARN) nm[n++] = s;
          }
        } else {
          for (size_t i = 0; i < rf002::N_KEY_SET; i++) nm[n++] = rf002::KEY_SET[i];
        }
        if (!rfLearn_.begin(nm, n)) { err = "names: none to ask for"; return 400; }
        copyStr(rfLearnRemote_, sizeof rfLearnRemote_, m_->rem[ri].id);
        snprintf(rfLearnMsg_, sizeof rfLearnMsg_, "Press \"%s\" on the remote.", rfLearn_.current());
        rfLearnAt_ = now;
        slotsDirty_ = true;
      } else if (!strcmp(op, "skip")) {
        if (!rfLearn_.active) { err = "not naming keys"; return 409; }
        char was[rf002::KEYNAME_LEN];
        copyStr(was, sizeof was, rfLearn_.current());
        rfLearn_.skip();
        rfLearnAt_ = now;
        if (rfLearn_.active) snprintf(rfLearnMsg_, sizeof rfLearnMsg_, "\"%s\" skipped. Now press \"%s\".", was, rfLearn_.current());
        else snprintf(rfLearnMsg_, sizeof rfLearnMsg_, "\"%s\" skipped. Done.", was);
      } else if (!strcmp(op, "stop")) {
        rfLearn_.active = false;
        rfFindUntil_ = 0;
        copyStr(rfLearnMsg_, sizeof rfLearnMsg_, "Stopped.");
        slotsDirty_ = true;
      } else if (!strcmp(op, "sync")) {
        uint8_t sy[4];
        if (!rf002::parseSync(in["sync"] | "", sy)) { err = "sync: 8 hex digits (41442954 by default)"; return 400; }
        memcpy(rfSync_, sy, 4);
        saveRfSync();
        slotsDirty_ = true;
        g_nrf.cur = -1;
      } else {
        err = "op: find, add, learn, skip, stop or sync";
        return 400;
      }
    }
    rfOut(out);
    return 200;
  }

  void rfOut(JsonObject out) {
    uint32_t now = (uint32_t)millis();
    char t[24];
    rf002::syncText(rfSync_, t);
    out["sync"] = t;
    out["sync_default"] = "41442954";
    JsonArray ch = out["channels"].to<JsonArray>();
    for (uint8_t i = 0; i < rf002::N_HOP; i++) ch.add(rf002::hopChannel(i));
    out["receive_only"] = true;
    out["why"] = RF002_NO_SEND;
    bool on = set_.nrf && nrfUp_ && rfWanted() && (mode_ == RM_IDLE || mode_ == RM_DETECT);
    out["listening"] = on;
    if (on) out["channel"] = rfPark_.channel(now);
    if (!(set_.nrf && nrfUp_)) out["problem"] = set_.nrf ? (nrfProblem_[0] ? nrfProblem_ : "the nRF24L01+ is not up") : "the nRF24L01+ is switched off";
    else if (mode_ != RM_IDLE && mode_ != RM_DETECT) out["problem"] = "the radio diagnostics have the receiver now";
    out["finding"] = rfFindUntil_ != 0;
    if (rfFindUntil_) out["find_left_s"] = (int32_t)(rfFindUntil_ - now) > 0 ? (rfFindUntil_ - now) / 1000 : 0;
    out["frames"] = rfFrames_;
    out["presses"] = rfPresses_;
    out["bad"] = rfBad_;
    JsonArray h = out["heard"].to<JsonArray>();
    for (const RfSeen& x : m_->rfSeen) {
      if (!x.n) continue;
      JsonObject o = h.add<JsonObject>();
      o["n"] = x.n;
      char id[21];
      rf002::idText(x.id, id);
      o["id"] = id;
      rf002::cmdText(x.cmd, t);
      o["key"] = t;
      o["ch"] = x.ch;
      o["at"] = x.at;
      o["presses"] = x.presses;
      for (size_t i = 0; i < nRem_; i++)
        if (m_->rem[i].proto == P_RF002 && !memcmp(m_->rem[i].xid, x.id, rf002::ID_BYTES)) { o["remote"] = m_->rem[i].id; o["name"] = m_->rem[i].name; }
    }
    JsonObject l = out["learn"].to<JsonObject>();
    l["active"] = rfLearn_.active;
    l["remote"] = rfLearnRemote_;
    l["message"] = rfLearnMsg_;
    if (rfLearn_.current()) l["asking"] = rfLearn_.current();
    l["index"] = rfLearn_.i;
    JsonArray nm = l["names"].to<JsonArray>();
    for (uint8_t i = 0; i < rfLearn_.n; i++) {
      JsonObject o = nm.add<JsonObject>();
      o["name"] = rfLearn_.names[i];
      if (rfLearn_.have[i]) { rf002::cmdText(rfLearn_.cmd[i], t); o["key"] = t; }
      o["state"] = rfLearn_.have[i] ? "named" : i < rfLearn_.i ? "skipped" : i == rfLearn_.i && rfLearn_.active ? "asking" : "waiting";
    }
    JsonArray ks = out["key_set"].to<JsonArray>();
    for (size_t i = 0; i < rf002::N_KEY_SET; i++) ks.add(rf002::KEY_SET[i]);
  }

  void loadRfSync() {
    Preferences p;
    if (!p.begin(NVS, true)) return;
    uint8_t b[4];
    if (p.getBytesLength("rfsync") == 4 && p.getBytes("rfsync", b, 4) == 4) memcpy(rfSync_, b, 4);
    p.end();
  }
  void saveRfSync() {
    Preferences p;
    if (!p.begin(NVS, false)) return;
    p.putBytes("rfsync", rfSync_, 4);
    p.end();
  }

  // ---- Detect, Sniff, Listen -------------------------------------------------------------------------------------------
  void setMode(uint8_t m) {
    uint32_t now = (uint32_t)millis();
    mode_ = m;
    modeUntil_ = now + DETECT_MS;
    slotsDirty_ = true;
    if (m == RM_IDLE) cliDetect_ = false;
    if (m != RM_IDLE && m != RM_LISTEN && m_) diagBegin(m, now);
    bleWant();
  }
  // A new run: its baseline window first; what it collects starts empty (the activity stays for the
  // targeted sniff, and the other way round)
  void diagBegin(uint8_t m, uint32_t now) {
    diagPhase_ = dg::PH_BASE;
    phaseManual_ = false;
    diagStart_ = now;
    sweep_ = 0;
    if (m == RM_ACTIVITY) m_->act.reset();
    if (m == RM_SNIFF || m == RM_TARGET) { m_->raw.reset(); m_->vc.reset(); }
    if (m == RM_DETECT || m == RM_SNIFF) { m_->bb.reset(now); memset(&cnt_, 0, sizeof cnt_); }
    if (m == RM_TARGET) memset(&cnt_, 0, sizeof cnt_);
  }
  void diagSetPhase(uint8_t p, uint32_t now) {
    diagPhase_ = p;
    if (p == dg::PH_BASE) diagStart_ = now;
    if (mode_ == RM_ACTIVITY) m_->act.setPhase(p);
    if (mode_ == RM_DETECT || mode_ == RM_SNIFF) m_->bb.setPhase(p, now);
    if (p == dg::PH_BASE && (mode_ == RM_SNIFF || mode_ == RM_TARGET)) m_->vc.reset();
  }
  // a capture already in the ring (the same variant, rate and first bytes): a packet that repeats
  bool rawSeen(const Slot& s, const uint8_t* buf) const {
    for (const auto& x : m_->raw.r)
      if (x.n && x.var == s.var && x.rate == s.rate && x.len >= dg::PREFIX && !memcmp(x.d, buf, dg::PREFIX)) return true;
    return false;
  }
  void setListen(const Sniff& s) {
    memset(&listen_, 0, sizeof listen_);
    listen_.kind = 3;
    listen_.ch = s.ch; listen_.rate = s.rate;
    listen_.aw = s.kind == K_NOISE ? 2 : s.aw;
    for (int i = 0; i < listen_.aw && i < 5; i++) listen_.addr[i] = s.addr[listen_.aw - 1 - i];   // on the air -> register
    listen_.len = s.kind == K_PL1167 ? (uint8_t)plFrameLen(*radioOf(s.proto ? (int)s.proto : (int)P_RGB_CCT)) : 32;
    if (s.kind == K_ESB) listen_.len = (uint8_t)(s.len + 4 > 32 ? 32 : s.len + 4);   // control field, payload, CRC
    listen_.dwell = 0xFFFF;
  }
  void clearFinds() {
    memset(m_->heard, 0, sizeof m_->heard);
    memset(m_->sniff, 0, sizeof m_->sniff);
    memset(m_->capt, 0, sizeof m_->capt);
  }
  void heardAdd(uint8_t backend, uint8_t proto, uint8_t variant, uint32_t rid, uint8_t op, uint8_t zone, int8_t rssi,
                const uint8_t* plain, size_t plen) {
    Heard* h = nullptr;
    for (auto& x : m_->heard)
      if (x.n && x.proto == proto && x.rid == rid) { h = &x; break; }
    if (!h) {
      memmove(m_->heard + 1, m_->heard, sizeof(Heard) * (N_HEARD - 1));
      h = &m_->heard[0];
      memset(h, 0, sizeof *h);
      h->n = ++findN_;
      h->backend = backend; h->proto = proto; h->rid = rid;
    }
    h->variant = variant;
    h->at = nowUnix();
    h->count++;
    h->rssi = rssi;
    h->zones |= (uint16_t)(1u << (zone & 15));
    if (op < 32) h->ops |= 1u << op;
    h->lastOp = op;
    h->lastZone = zone;
    if (plain && plen <= 9) { memcpy(h->tmpl, plain, plen); h->tlen = (uint8_t)plen; }
    if (cliDetect_) {
      char t[12];
      ridText(rid, t);
      Serial.printf("heard %s %s zone %u: %s\n", protoName(proto), t, zone, opName(op));
    }
  }
  void sniffAdd(uint8_t ch, uint8_t rate, const Guess& g) {
    Sniff* s = nullptr;
    for (auto& x : m_->sniff)
      if (x.n && x.ch == ch && x.rate == rate && x.kind == g.kind && memcmp(x.addr, g.addr, 5) == 0) { s = &x; break; }
    if (!s) {
      memmove(m_->sniff + 1, m_->sniff, sizeof(Sniff) * (N_SNIFF - 1));
      s = &m_->sniff[0];
      memset(s, 0, sizeof *s);
      s->n = ++findN_;
      s->ch = ch; s->rate = rate; s->kind = g.kind; s->proto = g.proto; s->aw = g.aw;
      memcpy(s->addr, g.addr, 5);
    }
    s->at = nowUnix();
    s->count++;
    s->len = g.len;
    s->crcOk = g.crcOk;
    for (uint8_t i = 0; i < s->np; i++)
      if (s->plen[i] == g.len && memcmp(s->pl[i], g.payload, g.len) == 0) return;   // seen
    memmove(s->pl + 1, s->pl, sizeof s->pl[0] * 3);
    memmove(s->plen + 1, s->plen, 3);
    memcpy(s->pl[0], g.payload, g.len);
    s->plen[0] = g.len;
    if (s->np < 4) s->np++;
  }
  void captAdd(const RawKey& k, int8_t rssi) {
    Capt& c0 = m_->capt[0];
    if (c0.n && c0.k.backend == k.backend && c0.k.len == k.len && memcmp(c0.k.data, k.data, k.len) == 0) {
      c0.count++;
      c0.at = nowUnix();
      return;
    }
    // the same key as the one before but one byte up by 1-4: that byte counts
    int ctr = -1;
    uint8_t step = 0;
    if (c0.n && c0.k.backend == k.backend && c0.k.len == k.len) {
      int diff = -1, nd = 0;
      for (uint8_t i = 0; i < k.len; i++)
        if (c0.k.data[i] != k.data[i]) { diff = i; nd++; }
      uint8_t d = nd == 1 ? (uint8_t)(k.data[diff] - c0.k.data[diff]) : 0;
      if (nd == 1 && d >= 1 && d <= 4) { ctr = diff; step = d; }
    }
    memmove(m_->capt + 1, m_->capt, sizeof(Capt) * (N_CAPT - 1));
    Capt& c = m_->capt[0];
    memset(&c, 0, sizeof c);
    c.n = ++findN_;
    c.at = nowUnix();
    c.k = k;
    c.k.ctr = (int8_t)ctr;
    c.k.ctrStep = step;
    c.count = 1;
    c.rssi = rssi;
    if (ctr >= 0 && m_->capt[1].n) { m_->capt[1].k.ctr = (int8_t)ctr; m_->capt[1].k.ctrStep = step; }
    for (size_t ki = 0; ki < nKeys_; ki++)
      if (sameKey(m_->keys[ki], c.k)) copyStr(c.match, sizeof c.match, m_->keys[ki].name);
  }
  bool bursty(const uint8_t mac[6], uint32_t now) {
    Burst* b = nullptr;
    for (auto& x : m_->burst)
      if (memcmp(x.mac, mac, 6) == 0) { b = &x; break; }
    if (!b) {
      memmove(m_->burst + 1, m_->burst, sizeof(Burst) * (N_BURST - 1));
      b = &m_->burst[0];
      memset(b, 0, sizeof *b);
      memcpy(b->mac, mac, 6);
    }
    b->t[b->i % 5] = now;
    b->i++;
    if (b->i < 5) return false;
    uint32_t oldest = b->t[b->i % 5];
    return now - oldest < 400;   // five adverts within 400 ms: a key held, not a phone
  }
  const Sniff* sniffOf(uint32_t n) const {
    for (const auto& s : m_->sniff)
      if (n && s.n == n) return &s;
    return nullptr;
  }
  const Capt* captOf(uint32_t n) const {
    for (const auto& c : m_->capt)
      if (n && c.n == n) return &c;
    return nullptr;
  }
  const Heard* heardOf(uint32_t n) const {
    for (const auto& h : m_->heard)
      if (n && h.n == n) return &h;
    return nullptr;
  }

  void detectOut(JsonObject out) {
    uint32_t now = (uint32_t)millis();
    out["mode"] = rmodeName(mode_);
    out["left_s"] = mode_ == RM_IDLE || mode_ == RM_LISTEN ? 0 : (uint32_t)(modeUntil_ - now) / 1000;
    out["nrf24"] = set_.nrf && nrfUp_;
    out["ble"] = set_.ble && ble::available();
    out["plus"] = nrfPlus_;
    char t[12], hx[80];
    JsonArray ha = out["heard"].to<JsonArray>();
    for (const auto& h : m_->heard) {
      if (!h.n) continue;
      JsonObject o = ha.add<JsonObject>();
      o["n"] = h.n; o["at"] = h.at; o["backend"] = backendName(h.backend); o["protocol"] = protoName(h.proto);
      o["protocol_label"] = h.proto == P_BLE ? bl::variant(h.variant)->label : protoLabel(h.proto);
      if (h.proto == P_BLE) o["variant"] = bl::variant(h.variant)->name;
      ridText(h.rid, t);
      o["remote"] = t;
      o["count"] = h.count;
      o["rssi"] = h.rssi;
      JsonArray zs = o["zones"].to<JsonArray>();
      for (int z = 0; z <= 8; z++)
        if (h.zones & (1u << z)) zs.add(z);
      JsonArray ks = o["keys"].to<JsonArray>();
      for (int op = 1; op < OP_COUNT && op < 32; op++)
        if (h.ops & (1u << op)) ks.add(opName(op));
      o["last"] = opName(h.lastOp);
      o["last_zone"] = h.lastZone;
      if (h.tlen) { hexOut(h.tmpl, h.tlen, hx); o["packet"] = hx; }
      int known = -1;
      for (size_t ri = 0; ri < nRem_; ri++)
        if (m_->rem[ri].proto == h.proto && m_->rem[ri].rid == h.rid) known = (int)ri;
      if (known >= 0) o["known"] = m_->rem[known].id;
    }
    JsonArray sa = out["sniff"].to<JsonArray>();
    for (const auto& s : m_->sniff) {
      if (!s.n) continue;
      JsonObject o = sa.add<JsonObject>();
      o["n"] = s.n; o["at"] = s.at; o["ch"] = s.ch; o["mhz"] = 2400 + s.ch; o["rate"] = rateName(s.rate);
      o["kind"] = kindName(s.kind);
      if (s.kind == K_PL1167) o["protocol"] = protoName(s.proto);
      hexOut(s.addr, s.aw, hx);
      o["addr"] = hx; o["aw"] = s.aw; o["len"] = s.len; o["count"] = s.count; o["crc_ok"] = s.crcOk;
      JsonArray pl = o["payloads"].to<JsonArray>();
      for (uint8_t i = 0; i < s.np; i++) { hexOut(s.pl[i], s.plen[i], hx); pl.add(hx); }
      // the byte that counts, if the payloads show one
      if (s.np >= 3) {
        const uint8_t* ps[4] = {s.pl[3], s.pl[2], s.pl[1], s.pl[0]};
        const uint8_t ls[4] = {s.plen[3], s.plen[2], s.plen[1], s.plen[0]};
        uint8_t step = 0;
        int c = findCounter(ps + (4 - s.np), ls + (4 - s.np), s.np, &step);
        if (c >= 0) o["counter"] = c;
      }
    }
    JsonArray ca = out["captures"].to<JsonArray>();
    for (const auto& c : m_->capt)
      if (c.n) captureOut(c, ca.add<JsonObject>());
    detectMore(out, now);
  }

  void captureOut(const Capt& c, JsonObject o) {
    char code[80], hx[80];
    {
      o["n"] = c.n; o["at"] = c.at; o["backend"] = backendName(c.k.backend);
      keyCode(c.k, code, sizeof code);
      o["code"] = code;
      hexOut(c.k.data, c.k.len, hx);
      o["data"] = hx;
      o["len"] = c.k.len; o["count"] = c.count; o["rssi"] = c.rssi; o["counter"] = c.k.ctr;
      if (c.k.backend == B_BLE) {
        BleFam fam = bleFamily(c.k.data, c.k.len);
        if (fam != BF_NONE) o["family"] = bleFamLabel(fam);
      }
      if (c.match[0]) o["match"] = c.match;
    }
  }

  // ---- the radio diagnostics (PROTOCOL.md 11.9.5) -------------------------------------------------------------------------
  // What Detect / Sniff listen on, with which settings, and what each radio heard (decoded or not):
  // "nothing happens" and "heard something it could not decode" look different.
  void detectMore(JsonObject out, uint32_t now) {
    out["phase"] = diagPhase_ == dg::PH_PRESS ? "press" : "base";
    out["base_left_s"] = diagPhase_ == dg::PH_BASE && !phaseManual_ && mode_ != RM_IDLE && mode_ != RM_LISTEN && now - diagStart_ < BASE_MS
                             ? (BASE_MS - (now - diagStart_) + 999) / 1000 : 0;
    JsonArray ls = out["listening"].to<JsonArray>();
    char t[200];
    bool nrf = set_.nrf && nrfUp_;
    if (nrf && mode_ == RM_SNIFF) {
      uint8_t rates = nrfPlus_ ? 3 : 2;
      snprintf(t, sizeof t, "nRF24L01+: every channel 0-125 (2400-2525 MHz) at %s, promiscuous (address 00 AA / 00 55, 2 bytes) and the "
               "XN297 preamble, CRC off, 32-byte payloads, 8 ms each (a round: %u s)", nrfPlus_ ? "1M, 2M and 250k" : "1M and 2M",
               (unsigned)(SNIFF_CHANNELS * rates * 3 * 8 / 1000 + 1));
      ls.add(t);
    } else if (nrf && mode_ == RM_DETECT) {
      size_t o = (size_t)snprintf(t, sizeof t, "nRF24L01+: the Mi-Light PL1167 sync words at 1M, 4-byte address, CRC off, on ch");
      for (int i = 0; i < N_RADIOS && o < sizeof t; i++)
        o += (size_t)snprintf(t + o, sizeof t - o, " %u/%u/%u", dg::plToNrf(radioAt(i)->ch[0]), dg::plToNrf(radioAt(i)->ch[1]),
                              dg::plToNrf(radioAt(i)->ch[2]));
      if (o < sizeof t) snprintf(t + o, sizeof t - o, ", 20 ms each");
      ls.add(t);
    } else if (set_.nrf && !nrfUp_) {
      ls.add("nRF24L01+: not up (Test radio)");
    }
    if (set_.ble && (mode_ == RM_DETECT || mode_ == RM_SNIFF))
      ls.add("BLE: passive scan of every advertiser; the lamp families' headers decoded, any device that bursts while you press listed");
    JsonObject c = out["counters"].to<JsonObject>();
    uint32_t rx = 0, ok = 0;
    for (int i = 0; i < N_RADIOS; i++) { rx += cnt_.rx[i]; ok += cnt_.ok[i]; }
    c["nrf24_rx"] = rx;
    c["nrf24_decoded"] = ok;
    c["sniff_rx"] = cnt_.sniffRx;
    c["sniff_known"] = cnt_.sniffKnown;
    c["ble_adverts"] = cnt_.bleAdv;
    c["ble_lamp"] = cnt_.bleLamp;
    uint32_t devs = 0, bursts = 0;
    for (const auto& d : m_->bb.d)
      if (d.n) { devs++; if (dg::isBurst(m_->bb, d, now)) bursts++; }
    c["ble_devices"] = devs;
    c["ble_bursts"] = bursts;
    dg::burstsOut(m_->bb, out["bursts"].to<JsonArray>(), now, false);
    if (mode_ == RM_SNIFF || cnt_.sniffRx) {
      JsonObject r = out["raw"].to<JsonObject>();
      dg::rawOut(m_->raw, r, now, 0);
      dg::countsOut(m_->vc, r["counts"].to<JsonArray>(), nrfPlus_);
    }
  }

  int diagCall(JsonObjectConst in, String& err) {
    uint32_t now = (uint32_t)millis();
    long x;
    if (!in["dwell_us"].isNull()) {
      if (!jsonLong(in["dwell_us"], &x) || x < 200 || x > 5000) { err = "dwell_us: 200 to 5000"; return 400; }
      dwellUs_ = (uint16_t)x;
    }
    const char* ms = in["measure"] | "";
    if (*ms) {
      int m = !strcmp(ms, "auto") ? 0 : !strcmp(ms, "rpd") ? 1 : !strcmp(ms, "noise") ? 2 : -1;
      if (m < 0) { err = "measure: auto, rpd or noise"; return 400; }
      uint8_t was = measure();
      measureSet_ = (uint8_t)m;
      if (measure() != was && m_) m_->act.reset();   // the counts of one measure are not the other's
    }
    const char* md = in["mode"] | "";
    if (*md) {
      int want = !strcmp(md, "activity") ? RM_ACTIVITY : !strcmp(md, "target") ? RM_TARGET : !strcmp(md, "off") ? RM_IDLE : -1;
      if (want < 0) { err = "mode: activity, target or off"; return 400; }
      if (want != RM_IDLE && !(set_.nrf && nrfUp_)) { err = "the nRF24L01+ is not up: Test radio first"; return 409; }
      if (want == RM_TARGET) {
        uint8_t ch[4], n = 0;
        for (JsonVariantConst v : in["channels"].as<JsonArrayConst>()) {
          if (!jsonLong(v, &x) || x < 0 || x >= dg::NCH) { err = "channels: 0 to 125"; return 400; }
          if (n >= 4) { err = "channels: at most 4"; return 400; }
          bool dup = false;
          for (uint8_t i = 0; i < n; i++) dup = dup || ch[i] == x;
          if (!dup) ch[n++] = (uint8_t)x;
        }
        if (!n) { err = "channels: one to four (the channel activity shows them)"; return 400; }
        memcpy(tch_, ch, n);
        tn_ = n;
      }
      if (want != RM_IDLE || mode_ == RM_ACTIVITY || mode_ == RM_TARGET) setMode((uint8_t)want);
    }
    const char* ph = in["phase"] | "";
    if (*ph) {
      if (strcmp(ph, "base") != 0 && strcmp(ph, "press") != 0) { err = "phase: base or press"; return 400; }
      phaseManual_ = true;
      diagSetPhase(ph[0] == 'p' ? dg::PH_PRESS : dg::PH_BASE, now);
    }
    return 0;
  }

  void diagOut(JsonObject out, bool dump) {
    uint32_t now = (uint32_t)millis();
    out["mode"] = rmodeName(mode_);
    out["left_s"] = mode_ == RM_IDLE || mode_ == RM_LISTEN ? 0 : (uint32_t)(modeUntil_ - now) / 1000;
    out["nrf24"] = set_.nrf && nrfUp_;
    out["plus"] = nrfPlus_;
    out["ble"] = set_.ble && ble::available();
    int own = (int)WiFi.channel();
    if (own < 1 || own > 14) own = 0;
    out["wifi_channel"] = own;
    dg::regsOut(regs_, out["radio"].to<JsonObject>());
    dg::activityOut(m_->act, out["activity"].to<JsonObject>(), own, dwellUs_, measure());
    out["measure"] = measureSet_ ? dg::measureName(measureSet_ - 1) : "auto";
    JsonObject rt = out["radio_test"].to<JsonObject>();
    dg::testOut(test_, rt);
    JsonObject t = out["target"].to<JsonObject>();
    JsonArray tc = t["channels"].to<JsonArray>();
    for (uint8_t i = 0; i < tn_; i++) tc.add(tch_[i]);
    t["dwell_ms"] = TARGET_DWELL_MS;
    JsonArray lm = t["listen_ms"].to<JsonArray>();
    lm.add(m_->vc.ms[0]); lm.add(m_->vc.ms[1]);
    t["rx"] = cnt_.sniffRx;
    t["known"] = cnt_.sniffKnown;
    dg::countsOut(m_->vc, t["counts"].to<JsonArray>(), nrfPlus_);
    dg::rawOut(m_->raw, t, now, dump ? dg::N_RAW : 24);
    detectMore(out, now);
    if (!dump) return;
    // the bug report: what it runs, its settings (no secrets: pins and radio settings only), every list
    out["firmware"] = GW_FW_VERSION;
    out["board"] = board::current().key;
    out["uptime_s"] = now / 1000;
    JsonObject st = out["settings"].to<JsonObject>();
    st["nrf24"] = set_.nrf; st["ble"] = set_.ble;
    st["sck"] = set_.sck; st["miso"] = set_.miso; st["mosi"] = set_.mosi; st["csn"] = set_.csn; st["ce"] = set_.ce; st["irq"] = set_.irq;
    st["pa"] = set_.pa; st["repeats"] = set_.repeats;
    out["nrf24_problem"] = nrfProblem_;
    dg::burstsOut(m_->bb, out["ble_all"].to<JsonArray>(), now, true);
    JsonObject d = out["detect"].to<JsonObject>();
    detectOut(d);
    JsonArray ks = out["keys"].to<JsonArray>();
    char code[80], hx[80];
    for (size_t ki = 0; ki < nKeys_; ki++) {
      JsonObject o = ks.add<JsonObject>();
      keyCode(m_->keys[ki], code, sizeof code);
      hexOut(m_->keys[ki].data, m_->keys[ki].len, hx);
      o["remote"] = m_->keys[ki].remote; o["func"] = opName(m_->keys[ki].func); o["code"] = code; o["data"] = hx;
    }
  }

  // A raw group of the targeted sniff, or a BLE burst, as a capture (to test it and save it as a key)
  int diagCapture(JsonObjectConst in, JsonObject out, String& err) {
    RawKey k;
    memset(&k, 0, sizeof k);
    k.ctr = -1;
    if (!in["group"].isNull()) {
      uint32_t n = in["group"] | 0u;
      dg::Group gs[dg::N_GROUP];
      size_t m = dg::groupRaw(m_->raw, gs, dg::N_GROUP);
      const dg::Group* g = nullptr;
      for (size_t i = 0; i < m; i++)
        if (gs[i].n == n) g = &gs[i];
      if (!g) { err = "no such group (newer captures took its place)"; return 404; }
      dg::Listen l;
      dg::listenFor(g->var, 0, g->rate, &l);
      k.backend = B_NRF24;
      k.rate = g->rate;
      k.aw = l.aw;
      memcpy(k.addr, l.addr, 5);
      for (uint8_t c = 0; c < dg::NCH && k.nch < 3; c++)
        if (g->chMask[c >> 3] & (1u << (c & 7))) k.ch[k.nch++] = c;
      // its captures agree up to the packet's end: what follows is noise
      k.len = g->count >= 2 && g->stable >= dg::PREFIX ? g->stable : g->len;
      memcpy(k.data, g->d, k.len);
      captAdd(k, 0);
    } else if (!in["burst"].isNull()) {
      const dg::BleDev* d = dg::bleDev(m_->bb, in["burst"] | 0u);
      if (!d || !d->len) { err = "no such BLE device"; return 404; }
      k.backend = B_BLE;
      k.len = d->len;
      memcpy(k.data, d->data, d->len);
      captAdd(k, d->rssi);
    } else {
      err = "group or burst";
      return 400;
    }
    captureOut(m_->capt[0], out["capture"].to<JsonObject>());
    return 200;
  }

  // A remote of learned keys: its layout (id, command, counter, checksum); clone: a remote of the same
  // layout with a new id (its keys copied, the id bytes replaced, the checksum recomputed), to pair as
  // one more remote.
  int layoutCall(JsonObjectConst in, JsonObject out, String& err, bool clone) {
    int ri = remoteIndex(in["remote"] | "");
    if (ri >= 0 && m_->rem[ri].proto == P_RF002) { err = String("no layout, no clone, no ID of its own: ") + RF002_NO_SEND; return 409; }
    if (ri < 0 || m_->rem[ri].proto != P_RAW) { err = "remote: a remote of learned keys"; return 404; }
    const Remote& src = m_->rem[ri];
    // its keys of the most common length and backend
    uint8_t lens[MAX_KEYS], best = 0;
    size_t bestN = 0;
    for (size_t ki = 0; ki < nKeys_; ki++) lens[ki] = strcmp(m_->keys[ki].remote, src.id) ? 0 : m_->keys[ki].len;
    for (size_t ki = 0; ki < nKeys_; ki++) {
      size_t c = 0;
      for (size_t kj = 0; kj < nKeys_; kj++) c += lens[ki] && lens[kj] == lens[ki];
      if (c > bestN) { bestN = c; best = lens[ki]; }
    }
    const uint8_t* ps[MAX_KEYS];
    int8_t ctr[MAX_KEYS];
    size_t idx[MAX_KEYS], n = 0;
    for (size_t ki = 0; ki < nKeys_; ki++)
      if (best && lens[ki] == best) { idx[n] = ki; ps[n] = m_->keys[ki].data; ctr[n] = m_->keys[ki].ctr; n++; }
    dg::Layout l;
    if (n < 2 || !dg::analyseLayout(ps, ctr, n, best, &l)) { err = "learn at least two different keys of this remote first"; return 409; }
    if (!clone) {
      dg::layoutOut(l, out["layout"].to<JsonObject>());
      JsonArray ks = out["keys"].to<JsonArray>();
      char hx[80];
      for (size_t i = 0; i < n; i++) {
        JsonObject o = ks.add<JsonObject>();
        o["id"] = m_->keys[idx[i]].id; o["name"] = m_->keys[idx[i]].name;
        hexOut(m_->keys[idx[i]].data, best, hx);
        o["data"] = hx;
      }
      return 200;
    }
    // the user's corrections of the suggestion
    long x;
    if (!in["id_from"].isNull()) {
      if (!jsonLong(in["id_from"], &x) || x < 0 || x >= best) { err = "id_from: a byte of the packet"; return 400; }
      l.idFrom = (uint8_t)x;
    }
    if (!in["id_len"].isNull()) {
      if (!jsonLong(in["id_len"], &x) || x < 1 || x > 6 || l.idFrom + x > best) { err = "id_len: 1 to 6 bytes inside the packet"; return 400; }
      l.idLen = (uint8_t)x;
    }
    if (!l.idLen) { err = "id_len: no id found: say which bytes it is"; return 400; }
    if (in["check"].is<const char*>()) {
      int c = dg::parseCheck(in["check"]);
      if (c < 0) { err = "check: none, sum8, xor8, negsum8, crc8, crc16, crc16le"; return 400; }
      l.check = (uint8_t)c;
      if (c) {
        if (!jsonLong(in["check_from"], &x) || x < 0) { err = "check_from: a byte of the packet"; return 400; }
        l.checkFrom = (uint8_t)x;
        if (!jsonLong(in["check_at"], &x) || x <= l.checkFrom || x + dg::checkBytes(c) > best) { err = "check_at: after check_from, inside the packet"; return 400; }
        l.checkAt = (uint8_t)x;
      }
    }
    uint8_t id[6];
    if (in["id"].is<const char*>()) {
      size_t got = 0;
      if (!hexIn(in["id"], id, sizeof id, &got) || got != l.idLen) { err = "id: as many hex bytes as id_len"; return 400; }
    } else {
      crypto::randomBytes(id, sizeof id);
    }
    if (nRem_ >= MAX_REMOTES) { err = "at most 8 remotes"; return 409; }
    if (nKeys_ + n > MAX_KEYS) { err = "at most 40 keys"; return 409; }
    Remote r = remoteDefaults();
    r.proto = P_RAW;
    r.zones = src.zones;
    r.all = src.all;
    const char* nm = in["name"] | "";
    if (*nm) copyStr(r.name, sizeof r.name, nm);
    else snprintf(r.name, sizeof r.name, "%.27s new", src.name);
    if (!r.name[0] || !isCleanText(r.name, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
    irrf::makeId(r.name, r.id);
    uniqueId(r.id, -1, -1);
    JsonDocument tmp(jsonAlloc());
    int st = addRemote(r, tmp.to<JsonObject>(), err);
    if (st != 200) return st;
    size_t nr = nRem_ - 1;
    size_t k0 = nKeys_;
    for (size_t i = 0; i < n; i++) {
      RawKey k = m_->keys[idx[i]];
      dg::withId(l, m_->keys[idx[i]].data, id, k.data);
      k.ck = l.check; k.ckFrom = l.checkFrom; k.ckAt = l.checkAt;
      copyStr(k.remote, sizeof k.remote, m_->rem[nr].id);
      irrf::makeId(k.name, k.id);
      uniqueId(k.id, -1, -1);
      m_->keys[nKeys_] = k;
      m_->kpress[nKeys_] = 0;
      memset(&m_->klast[nKeys_], 0, sizeof(LastR));
      nKeys_++;
    }
    if (!saveKeys(err)) { nKeys_ = k0; return 409; }
    char eid[48], hx[16];
    JsonArray es = out["keys"].to<JsonArray>();
    for (size_t ki = k0; ki < nKeys_; ki++) { events::emitEntity(keyEid(ki, eid), "added"); es.add(eid); }
    emitRemote(nr, "added");
    out["id"] = m_->rem[nr].id;
    hexOut(id, l.idLen, hx);
    out["remote_id"] = hx;
    dg::layoutOut(l, out["layout"].to<JsonObject>());
    slotsDirty_ = true;
    bleWant();
    return 200;
  }

  // ---- web calls: remotes ------------------------------------------------------------------------------------------------
  int cloneHeard(JsonObjectConst in, JsonObject out, String& err) {
    const Heard* h = heardOf(in["heard"] | 0u);
    if (!h) { err = "no such remote heard"; return 404; }
    if (nRem_ >= MAX_REMOTES) { err = "at most 8 remotes"; return 409; }
    for (size_t i = 0; i < nRem_; i++)
      if (m_->rem[i].proto == h->proto && m_->rem[i].rid == h->rid) { err = String("already a remote: ") + m_->rem[i].name; return 409; }
    Remote r = remoteDefaults();
    r.proto = h->proto;
    r.rid = h->rid;
    r.variant = h->variant;
    r.cloned = true;
    Caps c = capsOf(r.proto);
    uint8_t top = 1;
    for (uint8_t z = 1; z <= 8; z++)
      if (h->zones & (1u << z)) top = z;
    r.zones = (uint8_t)(top > c.zones ? c.zones : top);
    if (r.proto != P_BLE && r.proto != P_RGB) r.zones = c.zones > 4 ? (top > 4 ? c.zones : 4) : c.zones;
    r.all = c.zones > 1;
    if (h->tlen) { memcpy(r.tmpl, h->tmpl, h->tlen); r.tlen = h->tlen; }
    const char* nm = in["name"] | "";
    char t[12];
    ridText(r.rid, t);
    if (*nm) copyStr(r.name, sizeof r.name, nm);
    else snprintf(r.name, sizeof r.name, "Remote %s", t);
    if (!isCleanText(r.name, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
    irrf::makeId(r.name, r.id);
    uniqueId(r.id, -1, -1);
    return addRemote(r, out, err);
  }

  int addRemote(Remote& r, JsonObject out, String& err) {
    const char* why = checkRemote(r);
    if (why) { err = why; return 400; }
    if (nRem_ >= MAX_REMOTES) { err = "at most 8 remotes"; return 409; }
    m_->rem[nRem_] = r;
    for (uint8_t z = 0; z <= MAX_ZONES; z++) { m_->lt[nRem_][z] = lightDefaults(); memset(&m_->last[nRem_][z], 0, sizeof(LastR)); }
    m_->rfCount[nRem_] = 0;
    m_->rfAt[nRem_] = 0;
    m_->rfLast[nRem_][0] = 0;
    nRem_++;
    if (!saveRemotes()) { nRem_--; err = "NVS full: not saved"; return 409; }
    char eid[48], t[21];
    for (uint8_t z = 0; z <= r.zones; z++)
      if (lightExists(nRem_ - 1, z)) events::emitEntity(lightEid(nRem_ - 1, z, eid), "added");
    out["id"] = r.id;
    if (r.proto == P_RF002) rf002::idText(r.xid, t);
    else ridText(r.rid, t);
    out["remote_id"] = t;
    JsonArray es = out["entities"].to<JsonArray>();
    if (r.proto == P_RF002) {
      events::emitEntity(remoteEid(nRem_ - 1, eid), "added");
      es.add(eid);
    }
    for (uint8_t z = 0; z <= r.zones; z++)
      if (lightExists(nRem_ - 1, z)) es.add(lightEid(nRem_ - 1, z, eid));
    slotsDirty_ = true;
    bleWant();
    return 200;
  }

  // From the web UI's remote form: a new remote (no id) or an edit.
  bool remoteFrom(JsonObjectConst in, Remote& r, bool isNew, String& err) {
    if (in["name"].is<const char*>()) {
      const char* nm = in["name"];
      if (!*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) { err = "name: 1-32 characters"; return false; }
      copyStr(r.name, sizeof r.name, nm);
    } else if (isNew) { err = "name: 1-32 characters"; return false; }
    if (in["protocol"].is<const char*>()) {
      int p = parseProto(in["protocol"]);
      if (p < 0) { err = "protocol: unknown"; return false; }
      if (!isNew && r.cloned && p != r.proto) { err = "protocol: a cloned remote keeps the original's"; return false; }
      if (!isNew && p != r.proto) r.rid = 0;
      r.proto = (uint8_t)p;
    }
    if (in["variant"].is<const char*>() && *(in["variant"].as<const char*>())) {
      int v = bl::parseVariant(in["variant"]);
      if (v < 0) { err = "variant: unknown"; return false; }
      r.variant = (uint8_t)v;
    }
    if (r.proto == P_RF002 && !in["remote_id"].isNull()) {
      // (1.3.0) the SN-RF002's 10-byte ID as heard (20 hex digits)
      const char* s = in["remote_id"].as<const char*>();
      uint8_t xid[rf002::ID_BYTES];
      if (s && *s) {
        if (!rf002::parseId(s, xid)) { err = "remote_id: the remote's ID, 20 hex digits (Find the remote)"; return false; }
        memcpy(r.xid, xid, sizeof xid);
      }
    } else if (!in["remote_id"].isNull()) {
      const char* s = in["remote_id"].as<const char*>();
      uint32_t rid = 0;
      if (s && *s) {
        if (!parseRid(s, &rid) || !ridOk(r.proto, rid)) { err = "remote_id: hex, 0x0001-0xfffe (a BLE lamp up to 0xfffffffe)"; return false; }
        if (!isNew && r.cloned && rid != r.rid) { err = "remote_id: a cloned remote keeps the original's id"; return false; }
        r.rid = rid;
      }
    }
    if (r.proto == P_RF002) {
      bool none = true;
      for (uint8_t b : r.xid) none = none && b == 0;
      if (none) { err = "remote_id: the remote's ID, 20 hex digits (Find the remote: press a key of it)"; return false; }
      r.rid = rf002::idHash(r.xid);
      r.cloned = false;
    } else if (r.proto != P_RAW && !ridOk(r.proto, r.rid)) {
      uint32_t rnd;
      crypto::randomBytes(&rnd, sizeof rnd);
      r.rid = newRid(r.proto, rnd);
    }
    if (r.proto == P_RAW) r.rid = 0;
    long x;
    Caps c = capsOf(r.proto);
    if (!in["zones"].isNull()) {
      if (!jsonLong(in["zones"], &x) || x < 1 || x > c.zones) { err = String("zones: 1 to ") + c.zones; return false; }
      r.zones = (uint8_t)x;
    } else if (isNew) {
      r.zones = r.proto == P_BLE || r.proto == P_RAW || r.proto == P_RF002 ? 1 : c.zones;
    }
    if (r.zones > c.zones) r.zones = c.zones;
    if (!in["zone_names"].isNull()) {
      JsonArrayConst zn = in["zone_names"].as<JsonArrayConst>();
      if (zn.isNull() || zn.size() > MAX_ZONES) { err = "zone_names: at most 8 names"; return false; }
      memset(r.zname, 0, sizeof r.zname);
      size_t i = 0;
      for (JsonVariantConst v : zn) {
        const char* s = v.as<const char*>();
        if (!s) s = "";
        if (strlen(s) >= ZNAME_LEN || !isCleanText(s, ZNAME_LEN - 1)) { err = "zone_names: at most 24 characters each"; return false; }
        copyStr(r.zname[i++], ZNAME_LEN, s);
      }
    }
    bool bv;
    if (!in["all"].isNull()) {
      if (!jsonBool(in["all"], &bv)) { err = "all: true or false"; return false; }
      r.all = bv;
    }
    if (!in["repeats"].isNull()) {
      if (!jsonLong(in["repeats"], &x) || x < 0 || x > 100) { err = "repeats: 0 to 100"; return false; }
      r.repeats = (uint8_t)x;
    }
    const char* why = checkRemote(r);
    if (why && !(isNew && !r.id[0])) { err = why; return false; }
    return true;
  }

  int remoteSave(JsonObjectConst in, JsonObject out, String& err) {
    const char* id = in["id"] | "";
    if (!*id) {
      Remote r = remoteDefaults();
      r.proto = P_BLE;
      r.zones = 0;
      if (!remoteFrom(in, r, true, err)) return 400;
      irrf::makeId(r.name, r.id);
      uniqueId(r.id, -1, -1);
      return addRemote(r, out, err);
    }
    int ri = remoteIndex(id);
    if (ri < 0) { err = "unknown remote"; return 404; }
    Remote r = m_->rem[ri];
    if (!remoteFrom(in, r, false, err)) return 400;
    emitRemote((size_t)ri, "removed");
    Remote keep = m_->rem[ri];
    m_->rem[ri] = r;
    if (!saveRemotes()) { m_->rem[ri] = keep; err = "NVS full"; return 409; }
    emitRemote((size_t)ri, "added");
    slotsDirty_ = true;
    bleWant();
    out["id"] = r.id;
    return 200;
  }

  void emitRemote(size_t ri, const char* what) {
    char eid[48];
    if (m_->rem[ri].proto == P_RF002) events::emitEntity(remoteEid(ri, eid), what);
    for (uint8_t z = 0; z <= m_->rem[ri].zones; z++)
      if (lightExists(ri, z)) events::emitEntity(lightEid(ri, z, eid), what);
  }

  int remoteDelete(const char* id, String& err) {
    int ri = remoteIndex(id);
    if (ri < 0) { err = "unknown remote"; return 404; }
    emitRemote((size_t)ri, "removed");
    // its keys go with it
    for (size_t ki = nKeys_; ki-- > 0;)
      if (strcmp(m_->keys[ki].remote, id) == 0) dropKey(ki);
    for (size_t k = (size_t)ri; k + 1 < nRem_; k++) {
      m_->rem[k] = m_->rem[k + 1];
      memcpy(m_->lt[k], m_->lt[k + 1], sizeof m_->lt[0]);
      memcpy(m_->last[k], m_->last[k + 1], sizeof m_->last[0]);
      m_->rfCount[k] = m_->rfCount[k + 1];
      m_->rfAt[k] = m_->rfAt[k + 1];
      memcpy(m_->rfLast[k], m_->rfLast[k + 1], sizeof m_->rfLast[0]);
    }
    nRem_--;
    qn_ = 0;
    saveRemotes();
    saveKeys(err);
    deb_.changed();
    slotsDirty_ = true;
    bleWant();
    return 200;
  }

  int pairCall(JsonObjectConst in, JsonObject out, String& err) {
    int ri;
    uint8_t z;
    if (!lightOf(in["entity"] | "", &ri, &z)) { err = "unknown light"; return 404; }
    if (m_->rem[ri].proto == P_RF002) { err = String("no pairing: ") + RF002_NO_SEND; return 409; }
    Remote& r = m_->rem[ri];
    if (!featFor((size_t)ri, z).pair) { err = "this light has no pairing (pair a zone, not \"all\")"; return 400; }
    if (r.cloned) { err = "a cloned remote is already the lamp's own: nothing to pair"; return 409; }
    if (in["next"] | false) {
      if (r.proto != P_BLE) { err = "next: only BLE lamps have variants"; return 400; }
      r.variant = (uint8_t)((r.variant + 1) % bl::N_VARIANTS);
      saveRemotes();
    }
    char eid[48];
    bool un = in["unpair"] | false;
    CommandResult res = command(lightEid((size_t)ri, z, eid), un ? "unpair" : "pair", JsonObjectConst());
    if (res.status != 202) { err = res.error; return res.status; }
    out["job"] = res.job;
    if (r.proto == P_BLE) { out["variant"] = bl::variant(r.variant)->name; out["variant_label"] = bl::variant(r.variant)->label; }
    out["variants"] = r.proto == P_BLE ? bl::N_VARIANTS : 1;
    out["window_s"] = 3;
    return 202;
  }

  // ---- web calls: keys --------------------------------------------------------------------------------------------------
  int saveKey(JsonObjectConst in, JsonObject out, String& err) {
    const Capt* c = captOf(in["capture"] | 0u);
    if (!c) { err = "no such capture"; return 404; }
    if (nKeys_ >= MAX_KEYS) { err = "at most 40 keys"; return 409; }
    RawKey k = c->k;
    const char* nm = in["name"] | "";
    if (!*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
    copyStr(k.name, sizeof k.name, nm);
    int f = parseOp(in["func"] | "none");
    if (f < 0 || !funcOk(f)) { err = "func: none, on, off, toggle, bright_up, bright_down, warmer, cooler, night, white, full, half, mode"; return 400; }
    k.func = (uint8_t)f;
    long x;
    if (!in["zone"].isNull()) {
      if (!jsonLong(in["zone"], &x) || x < 0 || x > (long)MAX_ZONES) { err = "zone: 0 to 8"; return 400; }
      k.zone = (uint8_t)x;
    } else k.zone = 1;
    if (!in["counter"].isNull()) {
      if (!jsonLong(in["counter"], &x) || x < -1 || x >= k.len) { err = "counter: -1 or a byte of the key"; return 400; }
      k.ctr = (int8_t)x;
      if (!k.ctrStep) k.ctrStep = 1;
    }
    // its remote: an existing raw one, or a new one by name
    const char* rid = in["remote"] | "";
    int ri = remoteIndex(rid);
    if (ri >= 0 && m_->rem[ri].proto != P_RAW) { err = "remote: not a remote of learned keys"; return 400; }
    if (ri < 0) {
      const char* rn = in["remote_name"] | (*rid ? rid : "Remote");
      Remote r = remoteDefaults();
      r.proto = P_RAW;
      r.zones = (uint8_t)(k.zone ? k.zone : 1);
      copyStr(r.name, sizeof r.name, rn);
      if (!r.name[0] || !isCleanText(r.name, NAME_LEN - 1)) { err = "remote_name: 1-32 characters"; return 400; }
      irrf::makeId(r.name, r.id);
      uniqueId(r.id, -1, -1);
      JsonDocument tmp(jsonAlloc());
      int s = addRemote(r, tmp.to<JsonObject>(), err);
      if (s != 200) return s;
      ri = (int)nRem_ - 1;
    }
    Remote& r = m_->rem[ri];
    if (k.zone > r.zones) { emitRemote((size_t)ri, "removed"); r.zones = k.zone; saveRemotes(); }
    copyStr(k.remote, sizeof k.remote, r.id);
    irrf::makeId(nm, k.id);
    uniqueId(k.id, -1, -1);
    for (size_t i = 0; i < nKeys_; i++)
      if (sameKey(m_->keys[i], k)) { err = String("this key is already learned as ") + m_->keys[i].name; return 409; }
    emitRemote((size_t)ri, "removed");
    m_->keys[nKeys_] = k;
    m_->kpress[nKeys_] = 0;
    memset(&m_->klast[nKeys_], 0, sizeof(LastR));
    nKeys_++;
    if (!saveKeys(err)) { nKeys_--; return 409; }
    char eid[48];
    events::emitEntity(keyEid(nKeys_ - 1, eid), "added");
    emitRemote((size_t)ri, "added");
    out["id"] = k.id;
    out["entity"] = eid;
    out["remote"] = r.id;
    slotsDirty_ = true;
    bleWant();
    return 200;
  }

  int keyEdit(JsonObjectConst in, String& err) {
    int ki = keyIndex(in["id"] | "");
    if (ki < 0) { err = "unknown key"; return 404; }
    RawKey k = m_->keys[ki];
    if (in["name"].is<const char*>()) {
      const char* nm = in["name"];
      if (!*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) { err = "name: 1-32 characters"; return 400; }
      // an SN-RF002 key's name is its press as the rules see it
      if (k.backend == B_RF002 && !rf002::keyNameOk(nm)) { err = "name: a-z, 0-9 and _ (24 at most), starting with a letter"; return 400; }
      copyStr(k.name, sizeof k.name, nm);
    }
    if (!applyKeyFields(in, k, err)) return 400;
    int ri = remoteIndex(k.remote);
    if (ri >= 0) emitRemote((size_t)ri, "removed");
    RawKey keep = m_->keys[ki];
    m_->keys[ki] = k;
    if (!saveKeys(err)) { m_->keys[ki] = keep; return 409; }
    char eid[48];
    events::emitEntity(keyEid((size_t)ki, eid), "added");
    if (ri >= 0) emitRemote((size_t)ri, "added");
    return 200;
  }

  bool applyKeyFields(JsonVariantConst in, RawKey& k, String& err) {
    long x;
    if (!in["zone"].isNull()) {
      if (!jsonLong(in["zone"], &x) || x < 0 || x > (long)MAX_ZONES) { err = "zone: 0 to 8"; return false; }
      k.zone = (uint8_t)x;
    }
    if (!in["func"].isNull()) {
      int f = parseOp(in["func"].as<const char*>());
      if (f < 0 || !funcOk(f)) { err = "func: unknown"; return false; }
      k.func = (uint8_t)f;
    }
    if (!in["counter"].isNull()) {
      if (!jsonLong(in["counter"], &x) || x < -1 || x >= k.len) { err = "counter: -1 or a byte of the key"; return false; }
      k.ctr = (int8_t)x;
      if (!k.ctrStep) k.ctrStep = 1;
    }
    if (in["remote"].is<const char*>()) {
      int ri = remoteIndex(in["remote"]);
      if (ri < 0 || m_->rem[ri].proto != P_RAW) { err = "remote: the id of a remote of learned keys"; return false; }
      copyStr(k.remote, sizeof k.remote, m_->rem[ri].id);
      if (k.zone > m_->rem[ri].zones) { err = "zone: more than its remote's zones"; return false; }
    }
    return true;
  }

  void dropKey(size_t ki) {
    char eid[48];
    if (m_->keys[ki].backend != B_RF002) events::emitEntity(keyEid(ki, eid), "removed");
    for (size_t k = ki; k + 1 < nKeys_; k++) {
      m_->keys[k] = m_->keys[k + 1];
      m_->klast[k] = m_->klast[k + 1];
      m_->kpress[k] = m_->kpress[k + 1];
    }
    nKeys_--;
  }

  int keyDelete(const char* id, String& err) {
    int ki = keyIndex(id);
    if (ki < 0) { err = "unknown key"; return 404; }
    int ri = remoteIndex(m_->keys[ki].remote);
    if (ri >= 0) emitRemote((size_t)ri, "removed");
    dropKey((size_t)ki);
    qn_ = 0;
    saveKeys(err);
    if (ri >= 0) emitRemote((size_t)ri, "added");
    slotsDirty_ = true;
    bleWant();
    return 200;
  }

  // ---- /config objects -------------------------------------------------------------------------------------------------
  bool remotesFromObjects(JsonArrayConst items, String& err) {
    if (items.isNull()) { err = "remotes: a list of objects"; return false; }
    if (items.size() > MAX_REMOTES) { err = "remotes: at most 8"; return false; }
    Remote* cur = (Remote*)bigAlloc(sizeof(Remote) * MAX_REMOTES);
    Remote* ne = (Remote*)bigAlloc(sizeof(Remote) * MAX_REMOTES);
    if (!cur || !ne) { bigFree(cur); bigFree(ne); err = "no memory"; return false; }
    size_t nc = (set_.enabled && m_) ? nRem_ : loadRemotes(cur), n = 0;
    if (set_.enabled && m_) memcpy(cur, m_->rem, sizeof(Remote) * nRem_);
    bool ok = true;
    for (JsonVariantConst v : items) {
      String pre = String("remotes: item ") + (unsigned)(n + 1) + ": ";
      if (!v.is<JsonObjectConst>()) { err = pre + "an object"; ok = false; break; }
      const char* id = v["id"] | "";
      size_t k = 0;
      while (*id && k < nc && strcmp(cur[k].id, id) != 0) k++;
      if (*id && k == nc) { err = pre + "unknown id (a new remote has none)"; ok = false; break; }
      Remote r;
      bool isNew = !*id;
      if (isNew) { r = remoteDefaults(); r.proto = P_BLE; r.zones = 0; }
      else r = cur[k];
      String e2;
      if (!remoteFrom(v.as<JsonObjectConst>(), r, isNew, e2)) { err = pre + e2; ok = false; break; }
      if (isNew) {
        irrf::makeId(r.name, r.id);
        for (int s = 2; s < 100; s++) {
          bool clash = false;
          for (size_t i = 0; i < n; i++) clash = clash || !strcmp(ne[i].id, r.id);
          for (size_t i = 0; i < nc; i++) clash = clash || !strcmp(cur[i].id, r.id);
          if (!clash) break;
          char base[ID_LEN];
          irrf::makeId(r.name, base);
          snprintf(r.id, ID_LEN, "%.11s_%d", base, s);
        }
      }
      for (size_t i = 0; i < n; i++)
        if (!strcmp(ne[i].id, r.id)) { err = pre + "the same remote twice"; ok = false; }
      if (!ok) break;
      const char* why = checkRemote(r);
      if (why) { err = pre + why; ok = false; break; }
      ne[n++] = r;
    }
    if (ok) {
      if (set_.enabled && m_) {
        emitAll("removed");
        // keep each light's state by the remote id; drop the keys of remotes that went
        Light lt[MAX_REMOTES][MAX_ZONES + 1];
        for (size_t i = 0; i < n; i++) {
          int o = remoteIndex(ne[i].id);
          for (uint8_t z = 0; z <= MAX_ZONES; z++) lt[i][z] = o >= 0 ? m_->lt[o][z] : lightDefaults();
        }
        memcpy(m_->rem, ne, sizeof(Remote) * n);
        memcpy(m_->lt, lt, sizeof lt);
        memset(m_->last, 0, sizeof m_->last);
        nRem_ = n;
        for (size_t ki = nKeys_; ki-- > 0;)
          if (remoteIndex(m_->keys[ki].remote) < 0) dropKey(ki);
        String e3;
        saveKeys(e3);
        ok = saveRemotes();
        qn_ = 0;
        emitAll("added");
        slotsDirty_ = true;
        bleWant();
        deb_.changed();
      } else {
        ok = saveRemotesArr(ne, n);
      }
      if (!ok) err = "remotes: NVS full";
    }
    bigFree(cur);
    bigFree(ne);
    return ok;
  }

  bool keysFromObjects(JsonArrayConst items, String& err) {
    if (items.isNull()) { err = "keys: a list of objects"; return false; }
    if (items.size() > MAX_KEYS) { err = "keys: at most 40"; return false; }
    if (!set_.enabled || !m_) { err = "keys: switch the module on to edit its keys"; return false; }
    RawKey* ne = (RawKey*)bigAlloc(sizeof(RawKey) * MAX_KEYS);
    if (!ne) { err = "no memory"; return false; }
    size_t n = 0;
    bool ok = true;
    for (JsonVariantConst v : items) {
      String pre = String("keys: item ") + (unsigned)(n + 1) + ": ";
      int ki = keyIndex(v["id"] | "");
      if (!v.is<JsonObjectConst>() || ki < 0) { err = pre + "not a learned key (new ones come from learning)"; ok = false; break; }
      for (size_t i = 0; ok && i < n; i++)
        if (!strcmp(ne[i].id, m_->keys[ki].id)) { err = pre + "the same key twice"; ok = false; }
      if (!ok) break;
      ne[n] = m_->keys[ki];
      if (!v["name"].isNull()) {
        const char* nm = v["name"].as<const char*>();
        if (!v["name"].is<const char*>() || !*nm || strlen(nm) >= NAME_LEN || !isCleanText(nm, NAME_LEN - 1)) {
          err = pre + "name: 1-32 characters"; ok = false; break;
        }
        copyStr(ne[n].name, sizeof ne[n].name, nm);
      }
      String e2;
      if (!applyKeyFields(v, ne[n], e2)) { err = pre + e2; ok = false; break; }
      n++;
    }
    if (ok) {
      emitAll("removed");
      memcpy(m_->keys, ne, sizeof(RawKey) * n);
      memset(m_->klast, 0, sizeof m_->klast);
      memset(m_->kpress, 0, sizeof m_->kpress);
      nKeys_ = n;
      ok = saveKeys(err);
      qn_ = 0;
      emitAll("added");
      slotsDirty_ = true;
      bleWant();
    }
    bigFree(ne);
    return ok;
  }

  // ---- on / off ------------------------------------------------------------------------------------------------------------
  void bringUp(bool announce) {
    m_ = (Mem*)bigAlloc(sizeof(Mem));
    if (!m_) {
      LOGE(MOD, "no memory");
      set_.enabled = false;
      return;
    }
    nRem_ = loadRemotes(m_->rem);
    nKeys_ = loadKeys(m_->keys);
    for (size_t r = 0; r < MAX_REMOTES; r++)
      for (size_t z = 0; z <= MAX_ZONES; z++) m_->lt[r][z] = lightDefaults();
    loadStates();
    claimPins();
    hwDirty_ = true;
    slotsDirty_ = true;
    mode_ = RM_IDLE;
    if (set_.ble) ble::begin();
    bleWant();
    if (announce) emitAll("added");
  }

  void takeDown() {
    emitAll("removed");
    saveStates();
    pins::clear(MOD);
    if (bleSub_) { blescan::unsubscribe(this); bleSub_ = false; }
    qn_ = 0;
    mode_ = RM_IDLE;
    bigFree(m_);
    m_ = nullptr;
    nRem_ = nKeys_ = 0;
    hwDirty_ = true;
  }

  // The BLE scan: while there is something to hear (a BLE lamp, a BLE key) or Detect runs.
  void bleWant() {
    bool want = set_.enabled && set_.ble && m_ && (mode_ != RM_IDLE || [&] {
                  for (size_t i = 0; i < nRem_; i++)
                    if (m_->rem[i].proto == P_BLE) return true;
                  for (size_t i = 0; i < nKeys_; i++)
                    if (m_->keys[i].backend == B_BLE) return true;
                  return false;
                }());
    if (want && !bleSub_) bleSub_ = blescan::subscribe(this, 1, 1);
    else if (!want && bleSub_) { blescan::unsubscribe(this); bleSub_ = false; }
  }

  bool pinsFree(const Settings& s, String& err) {
    int8_t p[6];
    const char* r[6];
    bool in[6], sh[6];
    size_t n = settingsPins(s, p, r, in, sh);
    char buf[96];
    for (size_t i = 0; i < n; i++) {
      const char* why = pins::problem(p[i], in[i], MOD, buf, sizeof buf, sh[i] ? r[i] : nullptr);
      static const char* const KEYS[6] = {"sck", "miso", "mosi", "csn", "ce", "irq"};
      if (why) { err = String(KEYS[i]) + ": " + why; return false; }
    }
    return true;
  }

  void claimPins() {
    int8_t p[6];
    const char* r[6];
    bool in[6], sh[6];
    size_t n = set_.enabled && !g_nrf.efr() ? settingsPins(set_, p, r, in, sh) : 0;
    pins::Claim c[6];
    for (size_t i = 0; i < n; i++) c[i] = pins::Claim{p[i], in[i], r[i], sh[i]};
    pins::set(MOD, c, n);
  }

  // ---- the radio (loop task) -------------------------------------------------------------------------------------------------
  void applyHw() {
    Settings want;
    {
      Guard g;
      if (!hwDirty_) return;
      hwDirty_ = false;
      want = set_;
    }
    if (g_nrf.up) g_nrf.stop();
    bool up = false;
    char problem[112] = "", found[112] = "";
    bool testing;
    {
      Guard g;
      testing = nrfTestAt_ != 0;
    }
    dg::RadioTest t;
    memset(&t, 0, sizeof t);
    if (want.enabled && want.nrf) {
      up = g_nrf.start(want);
      copyStr(problem, sizeof problem, g_nrf.problem);
      if (up && g_nrf.efr())
        copyStr(found, sizeof found, "the EFR32 (ZIGMon radio's GFSK) is the 2.4 GHz radio");
      else if (up)
        snprintf(found, sizeof found, "%s found on SCK%d/MISO%d/MOSI%d CE%d CSN%d", g_nrf.plus ? "nRF24L01+ (or compatible)"
                 : "nRF24L01 (not the + variant)", want.sck, want.miso, want.mosi, want.ce, want.csn);
      LOGI(MOD, "%s: %s", g_nrf.name(), up ? found : problem);
      if (testing && !g_nrf.efr()) {
        // "Test radio" past SPI: CE and the transmitter, the receiver on the own Wi-Fi (lr_diag.h; the nRF24 only)
        t.spi = up;
        t.plus = up && g_nrf.plus;
        t.ce = want.ce;
        copyStr(t.spiText, sizeof t.spiText, up ? found : problem);
        int ch = (int)WiFi.channel();
        t.wifi = !net::wifiOff() && net::wifiConnected() && ch >= 1 && ch <= 14;
        t.wifiCh = t.wifi ? (uint8_t)ch : 0;
        if (up) g_nrf24.radioTest(t);
        g_nrf.cur = -1;   // the listening is set up again
        t.done = true;
        char line[320];
        bool ok = dg::testSummary(t, line, sizeof line);
        LOGI(MOD, "Test radio: %s (TX %s, RX %s: %u RPD hits, %lu noise)", ok ? "ok" : "FAILED", dg::txName(t.tx.res), dg::rxvName(t.rxv),
             t.rx.rpdHits, (unsigned long)t.rx.pkts);
      }
    }
    Guard g;
    nrfUp_ = up;
    nrfPlus_ = up && g_nrf.plus;
    copyStr(nrfProblem_, sizeof nrfProblem_, problem);
    if (nrfTestAt_) {
      nrfTestAt_ = 0;
      if (t.done) {
        test_ = t;
        nrfTestOk_ = dg::testSummary(t, nrfTest_, sizeof nrfTest_);
      } else {
        memset(&test_, 0, sizeof test_);   // off, or the EFR32: what it found
        nrfTestOk_ = up;
        copyStr(nrfTest_, sizeof nrfTest_, up ? found : problem[0] ? problem : "the nRF24L01+ is switched off");
      }
    }
    slotsDirty_ = true;
    if (set_.enabled && m_) emitAll("state");
  }

  // Under the lock: the slots the receiver cycles through now.
  void buildSlots() {
    nSlots_ = 0;
    slotI_ = 0;
    auto add = [&](uint8_t kind, uint8_t idx, uint8_t ch, uint8_t rate, uint8_t aw, const uint8_t* addr, uint8_t len, uint16_t dwell) {
      if (nSlots_ >= MAX_SLOTS) return;
      Slot& s = slots_[nSlots_++];
      s.kind = kind; s.idx = idx; s.ch = ch; s.rate = rate; s.aw = aw; s.len = len; s.dwell = dwell;
      memcpy(s.addr, addr, 5);
    };
    if (mode_ == RM_LISTEN) {
      slots_[0] = listen_;
      nSlots_ = 1;
      return;
    }
    if (mode_ == RM_SNIFF || mode_ == RM_TARGET || mode_ == RM_ACTIVITY) return;   // computed as it sweeps
    bool want[N_RADIOS] = {false};
    if (mode_ == RM_DETECT) for (int i = 0; i < N_RADIOS; i++) want[i] = true;
    for (size_t ri = 0; ri < nRem_; ri++)
      for (int i = 0; i < N_RADIOS; i++)
        if (radioOf(m_->rem[ri].proto) == radioAt(i)) want[i] = true;
    for (int i = 0; i < N_RADIOS; i++) {
      if (!want[i]) continue;
      uint8_t a[5];
      plAddress(*radioAt(i), a);
      for (int c = 0; c < 3; c++)
        add(0, (uint8_t)i, dg::plToNrf(radioAt(i)->ch[c]), RATE_1M, PL_AW, a, (uint8_t)plFrameLen(*radioAt(i)), mode_ == RM_DETECT ? 20 : 30);
    }
    for (size_t ki = 0; ki < nKeys_; ki++) {
      const RawKey& k = m_->keys[ki];
      if (k.backend != B_NRF24) continue;
      bool dup = false;
      for (size_t s = 0; s < nSlots_; s++)
        dup = dup || (slots_[s].kind == 1 && slots_[s].ch == k.ch[0] && slots_[s].aw == k.aw && !memcmp(slots_[s].addr, k.addr, 5) &&
                      slots_[s].len == k.len);
      if (!dup) add(1, (uint8_t)ki, k.ch[0], k.rate, k.aw, k.addr, k.len, 40);
    }
    if (rfWanted()) {
      // (1.3.0) the SN-RF002 family: its sync word, 18 bytes, parked on a channel of its hop set
      uint8_t a[5];
      rf002::address(rfSync_, a);
      add(4, 0, rfPark_.channel((uint32_t)millis()), RATE_1M, rf002::AW, a, rf002::FRAME_LEN, (uint16_t)rf002::PARK_MS);
    }
  }

  void radioTick(uint32_t now) {
    if (!g_nrf.up) return;
    uint8_t mode;
    {
      Guard g;
      if (!set_.enabled || !m_) return;
      mode = mode_;
    }
    if (mode == RM_ACTIVITY) { activityTick(); return; }
    // sniffing: poll for a few ms per loop() (the loop task sleeps 5 ms between its rounds, and the RX FIFO
    // holds only 3 payloads), hopping as the dwell says
    uint32_t t0 = (uint32_t)micros();
    bool busy = mode == RM_SNIFF || mode == RM_TARGET;
    (void)now;
    do {
      if (!radioStep((uint32_t)millis())) break;
    } while (busy && (uint32_t)micros() - t0 < BUSY_US);
  }

  // The listening of the n-th slot of a sweep: Sniff (every channel, rate and promiscuous / XN297 variant)
  // or the targeted sniff (the chosen channels, every rate and variant, PL1167 sync words on their own channels).
  void sweepSlot(uint32_t i, Slot& s) {
    uint8_t rates = nrfPlus_ ? 3 : 2;
    memset(&s, 0, sizeof s);
    s.kind = 2;
    uint8_t var, ch, rate;
    if (mode_ == RM_SNIFF) {
      ch = (uint8_t)(i % SNIFF_CHANNELS);
      rate = (uint8_t)((i / SNIFF_CHANNELS) % rates);
      var = (uint8_t)((i / (SNIFF_CHANNELS * rates)) % 3);   // 00 AA, 00 55, XN297
      s.dwell = 8;
      for (const auto& x : m_->sniff)
        if (x.n && x.ch == ch && x.rate == rate && x.kind != K_NOISE && nowUnix() - x.at < 30) s.dwell = 60;
    } else {
      // the combinations: per channel, per rate, the variants that apply there
      uint8_t list[4 * 3 * dg::V_COUNT][3];
      size_t n = 0;
      for (uint8_t c = 0; c < tn_; c++)
        for (uint8_t r = 0; r < rates; r++)
          for (uint8_t v = 0; v < dg::V_COUNT; v++) {
            uint8_t chs[3];
            if (dg::varChannels(v, chs) && (r != RATE_1M || (chs[0] != tch_[c] && chs[1] != tch_[c] && chs[2] != tch_[c]))) continue;
            list[n][0] = tch_[c]; list[n][1] = r; list[n][2] = v;
            n++;
          }
      if (!n) { list[0][0] = 0; list[0][1] = RATE_1M; list[0][2] = dg::V_AA; n = 1; }
      ch = list[i % n][0]; rate = list[i % n][1]; var = list[i % n][2];
      s.dwell = TARGET_DWELL_MS;
    }
    dg::Listen l;
    dg::listenFor(var, ch, rate, &l);
    s.var = var; s.ch = ch; s.rate = rate; s.aw = l.aw; s.len = l.len;
    memcpy(s.addr, l.addr, 5);
  }

  // One step of the receiver; false when there is nothing to do.
  bool radioStep(uint32_t now) {
    Slot cur;
    bool readRegs = false;
    {
      Guard g;
      if (!set_.enabled || !m_) return false;
      if (slotsDirty_ || mode_ != mode0_) { buildSlots(); slotsDirty_ = false; mode0_ = mode_; g_nrf.cur = -1; slotAt_ = now; }
      uint8_t mode = mode_;
      if (mode == RM_ACTIVITY) return false;
      if (mode == RM_SNIFF || mode == RM_TARGET) {
        if (g_nrf.cur < 0 || now - slotAt_ >= slots_[0].dwell) {
          if (g_nrf.cur >= 0) m_->vc.ms[diagPhase_] += now - slotAt_;
          sweepSlot(sweep_++, slots_[0]);
          nSlots_ = 1;
          slotI_ = 0;
          g_nrf.cur = -1;
          readRegs = now - regsAt_ >= 2000 || !regs_.have;
        }
      } else if (!nSlots_) {
        return false;
      } else if (g_nrf.cur >= 0 && nSlots_ > 1 && now - slotAt_ >= slots_[slotI_].dwell) {
        slotI_ = (slotI_ + 1) % nSlots_;
        g_nrf.cur = -1;
      }
      cur = slots_[slotI_];
      if (cur.kind == 4) {
        // the SN-RF002 receiver moves on through the hop set by itself (or stays where the remote is heard)
        uint8_t pc = rfPark_.channel(now);
        if (pc != cur.ch) { slots_[slotI_].ch = pc; cur.ch = pc; g_nrf.cur = -1; }
      }
    }
    if (g_nrf.cur < 0) {
      dg::Listen l;
      memset(&l, 0, sizeof l);
      l.var = cur.var; l.ch = cur.ch; l.rate = cur.rate; l.aw = cur.aw; l.len = cur.len;
      memcpy(l.addr, cur.addr, 5);
      g_nrf.listenL(l);
      g_nrf.cur = (int)slotI_;
      slotAt_ = now;
      if (readRegs) {
        dg::RegDump rd;
        g_nrf.regs(rd, l);
        Guard g;
        regs_ = rd;
        regsAt_ = now;
      }
    }
    uint8_t buf[32];
    for (int n = 0; n < 3 && g_nrf.poll(buf, cur.len); n++) {
      bool rpd = cur.kind == 2 && g_nrf.rpdNow();
      Guard g;
      if (!set_.enabled || !m_) return false;
      rpd_ = rpd;
      onPacket(cur, buf);
    }
    return true;
  }

  // The channel activity sweep: RPD per channel, a few ms per loop()
  void activityTick() {
    {
      Guard g;
      if (!m_) return;
      if (slotsDirty_ || mode_ != mode0_) { buildSlots(); slotsDirty_ = false; mode0_ = mode_; g_nrf.cur = -1; }
    }
    if (g_nrf.cur < 0) {
      // listening (promiscuous, 1 Mbps: RPD needs RX mode; its bandwidth follows the data rate)
      dg::Listen l;
      dg::listenFor(dg::V_AA, 0, RATE_1M, &l);
      g_nrf.listenL(l);
      dg::RegDump rd;
      g_nrf.regs(rd, l);
      g_nrf.cur = 0;
      Guard g;
      regs_ = rd;
      regsAt_ = (uint32_t)millis();
    }
    uint8_t from;
    uint16_t dwell;
    {
      Guard g;
      if (!m_) return;
      from = m_->act.next;
      dwell = dwellUs_;
    }
    bool hits[dg::NCH];
    uint8_t ms;
    {
      Guard g;
      ms = measure();
    }
    size_t n = g_nrf.rpd(from, dwell, 5000, hits, (size_t)(dg::NCH - from), ms);
    Guard g;
    if (!m_ || mode_ != RM_ACTIVITY) return;
    for (size_t i = 0; i < n; i++) m_->act.sample((uint8_t)(from + i), hits[i]);
  }

  // Under the lock.
  void onPacket(const Slot& s, const uint8_t* buf) {
    if (s.kind == 4) { onRf002(s, buf); return; }
    if (s.kind == 0) {
      const Radio& r = *radioAt(s.idx);
      uint8_t pkt[9];
      Msg m;
      if (s.idx < N_RADIOS) cnt_.rx[s.idx]++;   // heard, decoded or not (Detect's counters)
      if (plUnwrap(r, buf, s.len, pkt) && decode(pkt, r.len, &m)) {
        if (s.idx < N_RADIOS) cnt_.ok[s.idx]++;
        uint8_t plain[9];
        memcpy(plain, pkt, r.len);
        if (r.len == 9) v2Decode(plain);
        onMilight(m, 0, plain, r.len);
      }
      return;
    }
    if (s.kind == 1) {
      for (size_t ki = 0; ki < nKeys_; ki++) {
        const RawKey& k = m_->keys[ki];
        if (k.backend != B_NRF24 || k.len != s.len || k.aw != s.aw || memcmp(k.addr, s.addr, 5)) continue;
        RawKey h = k;
        memcpy(h.data, buf, s.len);
        if (!sameKey(k, h)) continue;
        if (repNrf_.fresh(0x5A0000u ^ (uint32_t)ki, (uint32_t)millis(), DEDUP_MS)) heardKey(ki);
        return;
      }
      return;
    }
    if (s.kind == 2) {
      // every capture is kept raw (noise too: a real packet shows as the same bytes again and again)
      uint8_t ph = diagPhase_;
      cnt_.sniffRx++;
      if (s.var < dg::V_COUNT && s.rate < 3) m_->vc.n[ph][s.var][s.rate]++;
      bool again = rawSeen(s, buf);
      m_->raw.add((uint32_t)millis(), s.ch, s.rate, s.var, ph, rpd_, buf, s.len);
      Guess g;
      if (s.var >= dg::V_PL0) {
        // aligned at a Mi-Light sync word: the frame follows directly
        const Radio& r = *radioAt(s.var - dg::V_PL0);
        uint8_t pkt[9];
        Msg m;
        if (plUnwrap(r, buf, plFrameLen(r), pkt) && decode(pkt, r.len, &m)) {
          cnt_.sniffKnown++;
          uint8_t plain[9];
          memcpy(plain, pkt, r.len);
          if (r.len == 9) v2Decode(plain);
          onMilight(m, 0, plain, r.len);
        }
        return;
      }
      if (s.var == dg::V_XN297) {
        // aligned after the XN297's preamble: its (scrambled) address and payload; a row once it repeats
        if (!again) return;
        memset(&g, 0, sizeof g);
        g.kind = K_XN297;
        g.aw = 5;
        uint8_t d[32];
        dg::xn297Descramble(buf, 32, 5, d);
        memcpy(g.addr, d, 5);
        g.len = 27;
        memcpy(g.payload, d + 5, 27);
        cnt_.sniffKnown++;
        sniffAdd(s.ch, s.rate, g);
        return;
      }
      if (!classify(buf, 32, &g)) return;
      cnt_.sniffKnown++;
      sniffAdd(s.ch, s.rate, g);
      Msg m;
      if (g.kind == K_PL1167 && g.crcOk && decode(g.payload, g.len, &m)) {
        uint8_t plain[9];
        memcpy(plain, g.payload, g.len);
        if (g.len == 9) v2Decode(plain);
        onMilight(m, 0, plain, g.len);
      }
      return;
    }
    // listen: a raw capture at the sniffed address
    RawKey k;
    memset(&k, 0, sizeof k);
    k.backend = B_NRF24;
    k.nch = 1;
    k.ch[0] = s.ch;
    // the other channels the sniffer heard this address on
    for (const auto& x : m_->sniff)
      if (x.n && k.nch < 3 && x.ch != s.ch && x.aw == s.aw) {
        uint8_t reg[5];
        for (int i = 0; i < x.aw && i < 5; i++) reg[i] = x.addr[x.aw - 1 - i];
        if (!memcmp(reg, s.addr, s.aw)) k.ch[k.nch++] = x.ch;
      }
    k.rate = s.rate;
    k.aw = s.aw;
    memcpy(k.addr, s.addr, 5);
    k.len = s.len;
    memcpy(k.data, buf, s.len);
    k.ctr = -1;
    captAdd(k, 0);
  }

  // ---- sending ---------------------------------------------------------------------------------------------------------
  void runWork() {
    Work w;
    {
      Guard g;
      if (!qn_ || !set_.enabled || !m_) return;
      w = q_[0];
      memmove(q_, q_ + 1, sizeof(Work) * (qn_ - 1));
      qn_--;
      jobs::started(w.job);
    }
    char msg[48] = "";
    bool ok = false;
    if (w.kind == W_CAPT || w.kind == W_KEY) {
      RawKey k;
      uint32_t presses = 0;
      {
        Guard g;
        if (w.kind == W_CAPT) {
          const Capt* c = captOf(w.capt);
          if (!c) { jobs::finish(w.job, false, "the capture is gone"); return; }
          k = c->k;
        } else {
          if (w.ki >= nKeys_) { jobs::finish(w.job, false, "the key is gone"); return; }
          k = m_->keys[w.ki];
          presses = ++m_->kpress[w.ki];
        }
      }
      if (k.backend == B_BLE) {
        AdvJob* j = new AdvJob();
        keyData(k, presses, j->adv[0]);
        j->len[0] = k.len;
        j->n = 1;
        j->ms = (uint16_t)(20 * (k.repeats ? k.repeats : set_.repeats) + 200);
        j->w = w;
        if (!submitAdv(j)) { Guard g; finishWork(w, false, "busy: too many BLE jobs waiting"); }
        return;
      }
      uint8_t d[32];
      keyData(k, presses, d);
      g_nrf.send(k.ch, k.nch, k.rate, k.aw, k.addr, d, k.len, k.repeats ? k.repeats : set_.repeats);
      ok = g_nrf.up;
      snprintf(msg, sizeof msg, ok ? "sent x%u" : "the nRF24 is not up", k.repeats ? k.repeats : set_.repeats);
      Guard g;
      finishWork(w, ok, msg);
      return;
    }
    // a light
    Remote r;
    Light l;
    RawKey keys[MAX_OPS * 10];
    uint8_t nkeys = 0;
    uint32_t kpBase[MAX_OPS * 10];
    {
      Guard g;
      if (w.ri >= nRem_) { jobs::finish(w.job, false, "the remote is gone"); return; }
      r = m_->rem[w.ri];
      l = m_->lt[w.ri][w.zone];
      if (r.proto == P_RAW) {
        // each op as presses of the remote's learned keys
        Light s = l;
        for (uint8_t i = 0; i < w.nops; i++) {
          uint8_t op = w.op[i];
          int presses = 1;
          int k = rawKeyFor(m_->keys, nKeys_, r.id, w.zone, op);
          if ((op == OP_ON || op == OP_OFF) && k < 0) {
            k = rawKeyFor(m_->keys, nKeys_, r.id, w.zone, OP_TOGGLE);
            if (k >= 0 && s.on == (op == OP_ON)) k = -2;   // already so
          }
          if (op == OP_BRIGHT) {
            int steps = ((int)w.val[i] - (int)s.bright) / BRIGHT_STEP;
            k = rawKeyFor(m_->keys, nKeys_, r.id, w.zone, steps >= 0 ? OP_BRIGHT_UP : OP_BRIGHT_DOWN);
            presses = steps < 0 ? -steps : steps;
            if (!presses) k = -2;
          }
          if (op == OP_CT) {
            int steps = ((int)w.val[i] - (int)s.mired) / ctStep();
            k = rawKeyFor(m_->keys, nKeys_, r.id, w.zone, steps >= 0 ? OP_WARMER : OP_COOLER);
            presses = steps < 0 ? -steps : steps;
            if (!presses) k = -2;
          }
          if (k == -2) continue;
          if (k < 0) { jobs::finish(w.job, false, "no learned key for it"); return; }
          for (int p = 0; p < presses && nkeys < MAX_OPS * 10; p++) {
            keys[nkeys] = m_->keys[k];
            kpBase[nkeys] = ++m_->kpress[k];
            nkeys++;
          }
          Key kk{op, w.zone, w.val[i]};
          apply(&s, kk);
        }
      }
    }
    uint16_t reps = r.repeats ? r.repeats : set_.repeats;
    if (r.proto == P_RAW) {
      AdvJob* j = nullptr;
      int sent = 0;
      for (uint8_t i = 0; i < nkeys; i++) {
        uint8_t d[32];
        keyData(keys[i], kpBase[i], d);
        if (keys[i].backend == B_BLE) {
          if (!j) { j = new AdvJob(); j->w = w; j->ms = (uint16_t)(20 * reps + 200); }
          if (j->n < MAX_OPS) { memcpy(j->adv[j->n], d, keys[i].len); j->len[j->n++] = keys[i].len; }
        } else if (g_nrf.up) {
          g_nrf.send(keys[i].ch, keys[i].nch, keys[i].rate, keys[i].aw, keys[i].addr, d, keys[i].len, keys[i].repeats ? keys[i].repeats : reps);
          sent++;
        }
      }
      snprintf(msg, sizeof msg, "%u key press%s sent", (unsigned)nkeys, nkeys == 1 ? "" : "es");
      if (j) {
        if (!submitAdv(j)) { Guard g; finishWork(w, false, "busy: too many BLE jobs waiting"); }
        return;
      }
      Guard g;
      finishWork(w, nkeys == 0 || sent > 0, msg);
      return;
    }
    if (r.proto == P_BLE) {
      AdvJob* j = new AdvJob();
      j->w = w;
      bool pair = false;
      Light s = l;
      Remote* live;
      {
        Guard g;
        live = w.ri < nRem_ ? &m_->rem[w.ri] : nullptr;
        for (uint8_t i = 0; i < w.nops && j->n < MAX_OPS; i++) {
          bl::Frame f{};
          f.variant = r.variant;
          f.id = r.rid;
          f.group = w.zone;
          if (!bl::frameFor(w.op[i], w.val[i], s, &f)) continue;
          f.seq = live ? live->seq++ : 0;
          uint32_t rnd;
          crypto::randomBytes(&rnd, sizeof rnd);
          f.seed = (uint16_t)rnd;
          j->len[j->n] = (uint8_t)bl::build(f, j->adv[j->n], sizeof j->adv[0]);
          if (j->len[j->n]) j->n++;
          pair = pair || w.op[i] == OP_PAIR || w.op[i] == OP_UNPAIR;
          Key kk{w.op[i], w.zone, w.val[i]};
          apply(&s, kk);
        }
        deb_.changed();
      }
      j->ms = pair ? (uint16_t)PAIR_BLE_MS : (uint16_t)(20 * reps + 200);
      if (!j->n) { delete j; Guard g; finishWork(w, false, "nothing to send"); return; }
      if (!submitAdv(j)) { Guard g; finishWork(w, false, "busy: too many BLE jobs waiting"); }
      return;
    }
    // Mi-Light over the nRF24
    if (!g_nrf.up) { Guard g; finishWork(w, false, nrfProblem_[0] ? nrfProblem_ : "the nRF24 is not up"); return; }
    const Radio& rad = *radioOf(r.proto);
    uint8_t addr[5], chs[3];
    plAddress(rad, addr);
    for (int c = 0; c < 3; c++) chs[c] = dg::plToNrf(rad.ch[c]);   // PL1167 channel n is 2402 + n MHz
    int sent = 0;
    Light s = l;
    for (uint8_t i = 0; i < w.nops; i++) {
      Msg ms[24];
      uint8_t seq;
      {
        Guard g;
        seq = w.ri < nRem_ ? m_->rem[w.ri].seq : 0;
      }
      int from = w.op[i] == OP_CT || w.op[i] == OP_WARMER || w.op[i] == OP_COOLER ? (int)s.mired : (int)s.bright;
      if (s.source == SRC_NONE) from = -1;
      size_t n = plan(r.proto, (uint16_t)r.rid, w.zone, w.op[i], w.val[i], from, &seq, ms, 24);
      uint16_t each = w.op[i] == OP_PAIR ? PAIR_REPEATS : n > 2 ? (uint16_t)(reps / 2 > 4 ? reps / 2 : 4) : reps;
      for (size_t k = 0; k < n; k++) {
        uint8_t pkt[9], fr[32];
        size_t pl = encodeLike(ms[k], r.tlen ? r.tmpl : nullptr, r.tlen, pkt, sizeof pkt);
        size_t fl = plWrap(rad, pkt, fr, sizeof fr);
        if (pl && fl) { g_nrf.send(chs, 3, RATE_1M, PL_AW, addr, fr, (uint8_t)fl, each); sent++; }
      }
      {
        Guard g;
        if (w.ri < nRem_) m_->rem[w.ri].seq = seq;
        deb_.changed();
      }
      Key kk{w.op[i], w.zone, w.val[i]};
      apply(&s, kk);
    }
    snprintf(msg, sizeof msg, "%d packet%s x%u on 3 channels", sent, sent == 1 ? "" : "s", reps);
    Guard g;
    finishWork(w, sent > 0, msg);
  }

 public:
  // Under the lock: a work's end - the assumed state follows what was sent.
  void finishWork(const Work& w, bool ok, const char* msg) {
    if (!m_) { jobs::finish(w.job, ok, msg); return; }
    char eid[48];
    if (w.kind == W_KEY && w.ki < nKeys_) {
      m_->klast[w.ki].set("press", ok, msg);
      const RawKey& k = m_->keys[w.ki];
      int ri = remoteIndex(k.remote);
      if (ok && ri >= 0 && k.func != OP_NONE) {
        Key kk{k.func, k.zone, 0};
        if (k.func == OP_TOGGLE) kk.op = m_->lt[ri][k.zone].on ? OP_OFF : OP_ON;
        applyKey((size_t)ri, kk, SRC_SENT);
      }
      events::emitEntity(keyEid(w.ki, eid), "state");
    } else if (w.kind == W_LIGHT && w.ri < nRem_) {
      const char* act = w.nops ? opName(w.op[0]) : "set";
      if (w.nops > 1 || (w.nops && (w.op[0] == OP_BRIGHT || w.op[0] == OP_CT || w.op[0] == OP_HUE || w.op[0] == OP_SAT))) act = "set";
      if (w.nops && w.op[0] == OP_PAIR) act = "pair";
      if (ok)
        for (uint8_t i = 0; i < w.nops; i++) {
          Key kk{w.op[i], w.zone, w.val[i]};
          if (kk.op == OP_PAIR || kk.op == OP_UNPAIR) continue;
          applyKey(w.ri, kk, SRC_SENT);
        }
      if (w.zone <= MAX_ZONES) m_->last[w.ri][w.zone].set(act, ok, msg);
      if (lightExists(w.ri, w.zone)) events::emitEntity(lightEid(w.ri, w.zone, eid), "state");
    }
    jobs::finish(w.job, ok, msg);
  }

 private:
  // ---- NVS --------------------------------------------------------------------------------------------------------------
  void loadCfg() {
    Preferences p;
    if (!p.begin(NVS, true)) return;
    CfgRec r;
    if (p.getBytesLength("cfg") == sizeof r && p.getBytes("cfg", &r, sizeof r) == sizeof r && r.ver == 1) {
      Settings s{r.enabled == 1, r.nrf == 1, r.ble == 1, r.sck, r.miso, r.mosi, r.csn, r.ce, r.irq, r.pa, r.repeats, r.report == 1};
      char buf[96];
      if (!checkSettings(s, buf, sizeof buf)) set_ = s;
    }
    g_nrf.kind = p.getUChar("r24", RK_DEFAULT) == RK_EFR32 ? RK_EFR32 : RK_NRF24;
#if !GW_WITH_EFR32
    g_nrf.kind = RK_NRF24;
#endif
    p.end();
    String err;
    if (set_.enabled && set_.nrf && !g_nrf.efr() && !pinsFree(set_, err)) {
      LOGW(MOD, "not started: %s", err.c_str());
      set_.enabled = false;
    }
  }

  void saveCfg() {
    CfgRec r{1, (uint8_t)set_.enabled, (uint8_t)set_.nrf, (uint8_t)set_.ble, set_.sck, set_.miso, set_.mosi, set_.csn, set_.ce,
             set_.irq, set_.pa, set_.repeats, (uint8_t)set_.report};
    Preferences p;
    if (!p.begin(NVS, false)) { LOGE(MOD, "NVS open failed"); return; }
    p.putBytes("cfg", &r, sizeof r);
    p.putUChar("r24", g_nrf.kind);
    p.end();
  }

  static size_t loadRemotes(Remote* out) {
    size_t n = 0;
    Preferences p;
    if (!p.begin(NVS, true)) return 0;
    uint8_t buf[REMOTE_BYTES_MAX];
    for (size_t i = 0; i < MAX_REMOTES; i++) {
      char key[6];
      snprintf(key, sizeof key, "r%u", (unsigned)i);
      size_t len = p.getBytesLength(key);
      if (!len || len > sizeof buf) continue;
      if (p.getBytes(key, buf, len) == len && decodeRemote(buf, len, &out[n])) n++;
    }
    p.end();
    return n;
  }
  bool saveRemotes() { return m_ && saveRemotesArr(m_->rem, nRem_); }
  static bool saveRemotesArr(const Remote* r, size_t n) {
    Preferences p;
    if (!p.begin(NVS, false)) return false;
    bool ok = true;
    uint8_t buf[REMOTE_BYTES_MAX];
    for (size_t i = 0; i < MAX_REMOTES; i++) {
      char key[6];
      snprintf(key, sizeof key, "r%u", (unsigned)i);
      if (i < n) {
        size_t len = encodeRemote(r[i], buf, sizeof buf);
        if (!len || p.putBytes(key, buf, len) != len) ok = false;
      } else if (p.isKey(key)) {
        p.remove(key);
      }
    }
    p.end();
    return ok;
  }
  static size_t loadKeys(RawKey* out) {
    size_t n = 0;
    Preferences p;
    if (!p.begin(NVS, true)) return 0;
    uint8_t buf[KEY_BYTES_MAX];
    for (size_t i = 0; i < MAX_KEYS; i++) {
      char key[6];
      snprintf(key, sizeof key, "k%u", (unsigned)i);
      size_t len = p.getBytesLength(key);
      if (!len || len > sizeof buf) continue;
      if (p.getBytes(key, buf, len) == len && decodeKey(buf, len, &out[n])) n++;
    }
    p.end();
    return n;
  }
  bool saveKeys(String& err) {
    Preferences p;
    if (!p.begin(NVS, false)) { err = "NVS open failed"; return false; }
    bool ok = true;
    uint8_t buf[KEY_BYTES_MAX];
    for (size_t i = 0; i < MAX_KEYS; i++) {
      char key[6];
      snprintf(key, sizeof key, "k%u", (unsigned)i);
      if (i < nKeys_) {
        size_t len = encodeKey(m_->keys[i], buf, sizeof buf);
        if (!len || p.putBytes(key, buf, len) != len) ok = false;
      } else if (p.isKey(key)) {
        p.remove(key);
      }
    }
    p.end();
    if (!ok) err = "NVS full: not saved";
    return ok;
  }
  // The states and sequence numbers: [ver 2] then per remote [id 17][seq][Light x 9].
  void saveStates() {
    if (!m_) return;
    const size_t per = ID_LEN + 1 + sizeof(Light) * (MAX_ZONES + 1);
    uint8_t* buf = (uint8_t*)bigAlloc(1 + per * MAX_REMOTES);
    if (!buf) return;
    buf[0] = 2;
    for (size_t i = 0; i < nRem_; i++) {
      uint8_t* q = buf + 1 + per * i;
      memcpy(q, m_->rem[i].id, ID_LEN);
      q[ID_LEN] = m_->rem[i].seq;
      memcpy(q + ID_LEN + 1, m_->lt[i], sizeof(Light) * (MAX_ZONES + 1));
    }
    Preferences p;
    if (p.begin(NVS, false)) {
      p.putBytes("st", buf, 1 + per * nRem_);
      p.end();
    }
    bigFree(buf);
  }
  void loadStates() {
    const size_t per = ID_LEN + 1 + sizeof(Light) * (MAX_ZONES + 1);
    Preferences p;
    if (!p.begin(NVS, true)) return;
    size_t len = p.getBytesLength("st");
    uint8_t* buf = len && len <= 1 + per * MAX_REMOTES ? (uint8_t*)bigAlloc(len) : nullptr;
    if (buf && p.getBytes("st", buf, len) == len && buf[0] == 2 && (len - 1) % per == 0) {
      for (size_t i = 0; i < (len - 1) / per; i++) {
        const uint8_t* q = buf + 1 + per * i;
        char id[ID_LEN];
        memcpy(id, q, ID_LEN);
        id[ID_LEN - 1] = 0;
        int ri = remoteIndex(id);
        if (ri < 0) continue;
        m_->rem[ri].seq = q[ID_LEN];
        memcpy(m_->lt[ri], q + ID_LEN + 1, sizeof(Light) * (MAX_ZONES + 1));
      }
    }
    bigFree(buf);
    p.end();
  }

  template <typename F>
  void withData(F fn) {
    if (set_.enabled && m_) { fn(m_->rem, nRem_, m_->keys, nKeys_); return; }
    Remote* r = (Remote*)bigAlloc(sizeof(Remote) * MAX_REMOTES);
    RawKey* k = (RawKey*)bigAlloc(sizeof(RawKey) * MAX_KEYS);
    if (r && k) fn(r, loadRemotes(r), k, loadKeys(k));
    bigFree(r);
    bigFree(k);
  }
};

void AdvJob::run() {
  NimBLEAdvertising* a = NimBLEDevice::getAdvertising();
  bool ok = a != nullptr && n > 0;
  for (uint8_t i = 0; ok && i < n; i++) {
    NimBLEAdvertisementData d;
    advAdd(d, adv[i], len[i], 0);
    advNonConn(a, 0);
    advNoScanResp(a, 0);
    a->setMinInterval(0x20);   // 20 ms: lamp remotes advertise fast while a key is held
    a->setMaxInterval(0x28);
    a->setAdvertisementData(d);
    if (!a->start()) { ok = false; break; }
    delay(ms);
    a->stop();
  }
  char msg[48];
  snprintf(msg, sizeof msg, ok ? "advertised %u x %u ms" : "BLE advertising did not start", (unsigned)n, (unsigned)ms);
  if (g_self) g_self->advDone(w, ok, msg);
}

bool submitAdv(AdvJob* j) {
#if GW_WITH_EFR32
  if (j->n == 1 && efr32radioBleTx() && efr32radioAdvertise(j->adv[0], j->len[0], j->ms)) {
    Work w = j->w;
    delete j;
    if (g_self) g_self->advDone(w, true, "sent by the EFR32");
    return true;
  }
#endif
  return ble::submit(j);
}

void AdvJob::dropped() {
  // ble::submit() failed: the caller finishes the work itself
}

}  // namespace

Module* lightremoteModule() {
  return bigStatic<Lr>();   // (1.3.0, RAM) in PSRAM, not in internal .bss
}

}  // namespace gw

#endif  // GW_WITH_LIGHTREMOTE
