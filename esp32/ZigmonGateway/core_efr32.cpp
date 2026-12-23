// ZIGMon ESP32 Gateway - the EFR32 as a second radio (see core_efr32.h, PROTOCOL.md 14).
#include "core_efr32.h"

#if GW_WITH_EFR32

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "core_blescan.h"
#include "core_board_hw.h"
#include "core_datafs.h"
#include "core_efr32bridge.h"
#include "core_zbnames.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
#include "efr_router.h"
#if GW_RADIO_TI
#  include "core_ti.h"
#endif
#define EFR32_FW_WANT_DATA
#include "efr32_fw.h"

namespace gw {
namespace efr32 {

namespace {

const char* const TAG = "efr32";
const uart_port_t PORT = UART_NUM_1;
const uint32_t BOOT_BAUD = 115200;      // the Gecko bootloader's, and SMLIGHT's Zigbee firmware's
const uint32_t INFO_EVERY_MS = 5000;
const uint32_t DISCOVERY_MS = 600;      // the square waves for the EFR32's pin discovery
const uint8_t RXQ = 16, TXQ = 4;

// ---- shared state (under g_mx) ---------------------------------------------------------------------
SemaphoreHandle_t g_mx = nullptr;
struct Lock {
  Lock() { xSemaphoreTake(g_mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mx); }
};

Status& efrSt() {   // (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM)
  static Status* p = bigNew<Status>();
  return *p;
}
Want g_want;
uint32_t g_wantGen = 0;
volatile bool g_run = false;
TaskHandle_t g_task = nullptr;
bool g_redetect = false, g_readBl = false;
uint8_t* g_img = nullptr;               // an install waiting (nullptr + g_imgBuiltin: the built-in one)
size_t g_imgN = 0;
bool g_imgBuiltin = false, g_imgPending = false;
const char* g_imgSource = "";
// (1.3.0) the last good ZIGMon radio image this gateway installed (bigAlloc; nullptr: the built-in one is the fallback)
uint8_t* g_kept = nullptr;
size_t g_keptN = 0;
bool g_keptLoaded = false;              // looked for on the data partition once
uint16_t g_pingN = 0;                   // a link test asked
bool g_selfTestReq = false;
volatile bool g_booting = false;        // doBoot runs: its timeouts are the start's, not losses
efr::LinkStats g_lstats;
efr::Spectrum& efrSpec() {   // (1.3.0, RAM) in PSRAM, made on first use (was a static in internal RAM)
  static efr::Spectrum* p = bigNew<efr::Spectrum>();
  return *p;
}
// (radio modes) what the EFR32 runs as; a switch's mode (the install going on); a reset under the bridge asked
volatile int g_mode = efr::MODE_ZIGMON;
int g_imgMode = -1;
bool g_resetReq = false;

// the Light remotes module's GFSK
lr::GfskCfg g_lcfg = {};
uint8_t g_lch = 0;
bool g_listen = false;
uint32_t g_listenGen = 0;
struct Tx { lr::GfskCfg c; uint8_t ch[efr::MAX_GFSK_CH], nch, n; uint8_t d[efr::MAX_GFSK_LEN]; uint16_t repeats; };
struct efrTxqBox { Tx a[TXQ]; };
Tx (&efrTxq())[TXQ] {   // (1.3.0, RAM) in PSRAM, made on first use (was a .bss array)
  static efrTxqBox* p = bigNew<efrTxqBox>();
  return p->a;
}
uint8_t g_txn = 0;
struct Rx { uint8_t ch, n; int8_t rssi; uint8_t d[efr::MAX_GFSK_LEN]; };
struct efrRxqBox { Rx a[RXQ]; };
Rx (&efrRxq())[RXQ] {   // (1.3.0, RAM) in PSRAM, made on first use (was a .bss array)
  static efrRxqBox* p = bigNew<efrRxqBox>();
  return p->a;
}
uint8_t g_rxHead = 0, g_rxTail = 0;
// (1.5.0) the new receivers' rings (PSRAM, made on first use): the frames, each with its number
template <typename T, size_t N>
struct Ring {
  T a[N];
  uint32_t next = 0;   // the number the next one gets
  void put(const T& v) { a[next % N] = v; next++; }
  size_t read(uint32_t* cur, T* out, size_t max, uint32_t* lost) {
    if (lost) *lost = 0;
    if (*cur > next) *cur = next;                       // the ring started again
    if (next - *cur > N) { if (lost) *lost = next - *cur - (uint32_t)N; *cur = next - (uint32_t)N; }
    size_t k = 0;
    for (; k < max && *cur < next; k++, (*cur)++) out[k] = a[*cur % N];
    return k;
  }
};
Ring<efr::Zb, 160>& zbRing() { static auto* p = bigNew<Ring<efr::Zb, 160>>(); return *p; }
Ring<efr::AdvExt, 48>& extRing() { static auto* p = bigNew<Ring<efr::AdvExt, 48>>(); return *p; }
Ring<efr::RangeEv, 96>& rangeRing() { static auto* p = bigNew<Ring<efr::RangeEv, 96>>(); return *p; }
struct RangeReq { bool pending; uint8_t mode, ch, id[4], peer[4]; uint16_t count, iv; };
RangeReq g_rangeReq = {};
uint8_t g_beaconCh = 0;   // (1.6.1) a beacon request waiting to be sent (0 = none)
uint16_t g_capsApplied = 0;

// BLE advertising requests
struct AdvReq { bool stop; efr::BleAdv a; };
AdvReq g_advq[4];
uint8_t g_advn = 0;

void note(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void note(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  Lock l;
  vsnprintf(efrSt().note, sizeof efrSt().note, fmt, ap);
  va_end(ap);
}

void setState(State s) {
  Lock l;
  efrSt().state = s;
}

// ---- pins and the UART (the task only) -------------------------------------------------------------
bool g_uartOpen = false;
uint32_t g_uartBaud = 0;   // (1.3.2) the baud it was opened at
// (1.3.2) the ESP32's side of the UART for what runs (efr::uartLayout): the board's own, or an image's swapped one. Changed
// only while RESET is held (resetInto), never while the image may drive a line.
efr::UartLayout g_layout = {-2, -2, -2, -2, false};   // -2: not set yet (the board's own)
const efr::UartLayout& layout() {
  if (g_layout.tx == -2) {
    const Wiring& w = wiring();
    g_layout = efr::UartLayout{w.tx, w.rx, w.rts, w.cts, false};
  }
  return g_layout;
}

void uartClose() {
  if (g_uartOpen) uart_driver_delete(PORT);
  g_uartOpen = false;
}

bool uartOpen(uint32_t baud) {
  const efr::UartLayout& w = layout();   // (1.3.2) the image's layout when it is swapped
  uartClose();
  uart_config_t c = {};
  c.baud_rate = (int)baud;
  c.data_bits = UART_DATA_8_BITS;
  c.parity = UART_PARITY_DISABLE;
  c.stop_bits = UART_STOP_BITS_1;
  c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  c.source_clk = UART_SCLK_DEFAULT;
  if (uart_driver_install(PORT, 4096, 2048, 0, nullptr, 0) != ESP_OK) return false;
  g_uartOpen = true;
  g_uartBaud = baud;
  if (uart_param_config(PORT, &c) != ESP_OK || uart_set_pin(PORT, w.tx, w.rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
    uartClose();
    return false;
  }
  // our RTS, driven by hand: low = "send" (SMLIGHT's NCP has flow control; ours ignores it until asked). (1.3.2) In a
  // swapped layout no flow-control line is driven (rts/cts -1): both left inputs
  if (w.rts >= 0) { pinMode((uint8_t)w.rts, OUTPUT); digitalWrite((uint8_t)w.rts, LOW); }
  if (w.cts >= 0) pinMode((uint8_t)w.cts, INPUT);
  if (w.swapped) {
    const Wiring& own = wiring();
    if (own.rts >= 0) pinMode((uint8_t)own.rts, INPUT);
    if (own.cts >= 0) pinMode((uint8_t)own.cts, INPUT);
  }
  uart_flush_input(PORT);
  return true;
}

void uartWrite(const uint8_t* p, size_t n) {
  if (g_uartOpen) uart_write_bytes(PORT, p, n);
}

int uartRead(uint8_t* buf, size_t cap, uint32_t waitMs) {
  if (!g_uartOpen) { vTaskDelay(pdMS_TO_TICKS(waitMs ? waitMs : 1)); return 0; }
  int n = uart_read_bytes(PORT, buf, (uint32_t)cap, pdMS_TO_TICKS(waitMs));
  return n < 0 ? 0 : n;
}

void holdReset() {
  const Wiring& w = wiring();
  if (w.rst < 0) return;
  digitalWrite((uint8_t)w.rst, LOW);
  pinMode((uint8_t)w.rst, OUTPUT);
  digitalWrite((uint8_t)w.rst, LOW);
}

// (1.3.2) the UART's pins to l: every ESP32 UART GPIO let go of first (an input: the old TX no longer driven), then opened
// again as it was (its baud) on the new ones. Only while RESET is held.
void applyLayout(const efr::UartLayout& l) {
  const Wiring& w = wiring();
  bool wasOpen = g_uartOpen;
  uint32_t baud = g_uartBaud;
  uartClose();
  for (int8_t pin : {w.tx, w.rx, w.rts, w.cts})
    if (pin >= 0) pinMode((uint8_t)pin, INPUT);
  g_layout = l;
  {
    Lock lk;
    efrSt().uartSwapped = l.swapped;
    efrSt().uartTx = l.tx;
    efrSt().uartRx = l.rx;
  }
  if (wasOpen) uartOpen(baud);
  LOGI(TAG, "UART layout: TX GPIO %d, RX GPIO %d%s", l.tx, l.rx, l.swapped ? " (the image's, swapped for this board)" : "");
}

// The layout what runs after this reset wants: the bootloader's and ZIGMon radio's the board's own, a mode's image its own.
efr::UartLayout layoutFor(bool bootloader, int asMode) {
  const Wiring& w = wiring();
  return efr::uartLayout(asMode, GW_BOARD_KEY, bootloader, w.tx, w.rx, w.rts, w.cts);
}

// BOOT high (the application) or low (the bootloader), then a RESET pulse. (1.3.2) asMode: what the application is (-1: the
// mode set) - its UART layout is put in place while RESET is held (efr::resetSteps), the bootloader's always the board's own.
void resetInto(bool bootloader, int asMode = -1) {
  const Wiring& w = wiring();
  efr::UartLayout want = layoutFor(bootloader, asMode < 0 ? (int)g_mode : asMode);
  const efr::UartLayout& cur = layout();
  bool change = want.tx != cur.tx || want.rx != cur.rx || want.rts != cur.rts || want.cts != cur.cts || want.swapped != cur.swapped;
  uint8_t steps[8];
  size_t n = efr::resetSteps(change, steps, sizeof steps);
  for (size_t i = 0; i < n; i++) {
    switch (steps[i]) {
      case efr::RS_BOOT_PIN:
        if (w.boot >= 0) {
          pinMode((uint8_t)w.boot, OUTPUT);
          digitalWrite((uint8_t)w.boot, bootloader ? LOW : HIGH);
        }
        break;
      case efr::RS_HOLD: holdReset(); break;
      case efr::RS_LAYOUT: applyLayout(want); break;
      case efr::RS_WAIT: delay(20); break;
      case efr::RS_RELEASE:
        if (w.rst >= 0) pinMode((uint8_t)w.rst, INPUT);   // released: its pull-up lets it run
        break;
    }
  }
  efrSt().resets++;
}

// A line the EFR32 may drive (its TX, its RTS): driven by the ESP32 for the discovery only when it
// floats (follows the ESP32's own pull-down and pull-up), so two outputs never fight.
bool floating(int8_t pin) {
  if (pin < 0) return false;
  pinMode((uint8_t)pin, INPUT_PULLDOWN);
  delayMicroseconds(500);
  int lo = digitalRead((uint8_t)pin);
  pinMode((uint8_t)pin, INPUT_PULLUP);
  delayMicroseconds(500);
  int hi = digitalRead((uint8_t)pin);
  pinMode((uint8_t)pin, INPUT);
  return lo == LOW && hi == HIGH;
}

// PROTOCOL.md 14.2: a square wave per line (TX 1 kHz, RX 2 kHz, RTS 4 kHz, CTS 8 kHz) for DISCOVERY_MS
void discovery() {
  const Wiring& w = wiring();
  uartClose();
  bool drive[4] = {w.tx >= 0, floating(w.rx), w.rts >= 0, floating(w.cts)};
  const int8_t pin[4] = {w.tx, w.rx, w.rts, w.cts};
  const uint8_t every[4] = {8, 4, 2, 1};   // in ticks of 62.5 us (an 8 kHz half period)
  for (int i = 0; i < 4; i++)
    if (drive[i]) { pinMode((uint8_t)pin[i], OUTPUT); digitalWrite((uint8_t)pin[i], LOW); }
  int64_t t0 = esp_timer_get_time();
  uint32_t tick = 0;
  bool lvl[4] = {false, false, false, false};
  for (;;) {
    int64_t t = esp_timer_get_time() - t0;
    if (t >= (int64_t)DISCOVERY_MS * 1000) break;
    uint32_t want = (uint32_t)(t * 16 / 1000);   // 62.5 us ticks
    while (tick < want) {
      tick++;
      for (int i = 0; i < 4; i++)
        if (drive[i] && tick % every[i] == 0) {
          lvl[i] = !lvl[i];
          digitalWrite((uint8_t)pin[i], lvl[i] ? HIGH : LOW);
        }
    }
  }
  // idle: TX high (a UART's idle level), the EFR32's lines inputs again, our RTS low
  if (w.tx >= 0) digitalWrite((uint8_t)w.tx, HIGH);
  if (w.rx >= 0) pinMode((uint8_t)w.rx, INPUT);
  if (w.cts >= 0) pinMode((uint8_t)w.cts, INPUT);
  if (w.rts >= 0) digitalWrite((uint8_t)w.rts, LOW);
  Lock l;
  for (int i = 0; i < 4; i++) efrSt().drovePins[i] = drive[i];
}

// ---- frames (the task only) ----------------------------------------------------------------------------
efr::Decoder g_dec;
uint8_t g_seq = 0;
bool g_haveEvSeq = false;
uint8_t g_evSeq = 0;

void dispatch(const efr::Frame& f);

void readFrames(uint32_t waitMs) {
  uint8_t buf[256];
  int n = uartRead(buf, sizeof buf, waitMs);
  efr::Frame f;
  for (int i = 0; i < n; i++)
    if (g_dec.feed(buf[i], f) && efr::isEvent(f.type)) dispatch(f);
}

// A request and its answer's payload (ans): the status, or -1 when nothing answered (after RETRIES). timeoutMs: per
// try (efr::TIMEOUT_MS; the self-test blocks the EFR32 longer); tries: how many.
uint8_t g_lastUnanswered = 0;   // (1.5.1) the last request the radio did not answer
// (1.5.1) the radio's own account in the log: what ended its last run (a fault, the watchdog), once per crash; a RAIL
// step that failed, once per new one
void logCrash(const efr::Info::Crash& c, const uint8_t ver[3]) {
  static uint32_t lastCount = 0xFFFFFFFFu, lastPc = 0, lastCrumb = 0;
  if (c.count == lastCount && c.pc == lastPc && c.crumb == lastCrumb) return;
  lastCount = c.count;
  lastPc = c.pc;
  lastCrumb = c.crumb;
  char t[200];
  efr::crashText(c, t, sizeof t);
  LOGW(TAG, "ZIGMon radio %u.%u.%u restarted after %s", ver[0], ver[1], ver[2], t);
}
void logRadioInfo(const efr::Info& i) {
  static uint32_t lastErr = 0;
  if (i.hasCrash) logCrash(i.crash, i.ver);
  if (i.hasExt && i.lastError && i.lastError != lastErr) {
    LOGW(TAG, "ZIGMon radio: %s failed with %s (0x%02X)", efr::railStep((uint8_t)(i.lastError >> 24)),
         efr::railStatusName((uint8_t)(i.lastError & 0xFF)), (unsigned)(i.lastError & 0xFF));
  }
  lastErr = i.lastError;
}

int call(uint8_t type, const uint8_t* p, size_t n, efr::Frame* ans, uint32_t timeoutMs = efr::TIMEOUT_MS,
         uint8_t tries = efr::RETRIES, bool* retried = nullptr) {
  if (!efr::isRequest(type)) return efr::ST_BAD_ARG;   // (1.5.2) its answer would read as an event
  uint8_t w[efr::MAX_WIRE];
  uint8_t seq = g_seq++;
  size_t m = efr::frameBuild(type, seq, p, n, w, sizeof w);
  if (!m) return efr::ST_BAD_LEN;
  bool booting = g_booting;
  for (uint8_t attempt = 0; attempt < tries; attempt++) {
    if (retried) *retried = attempt > 0;
    uartWrite(w, m);
    uint32_t t0 = (uint32_t)millis();
    while ((uint32_t)millis() - t0 < timeoutMs) {
      uint8_t buf[256];
      int k = uartRead(buf, sizeof buf, 5);
      efr::Frame f;
      for (int i = 0; i < k; i++) {
        if (!g_dec.feed(buf[i], f)) continue;
        if (efr::isEvent(f.type)) { dispatch(f); continue; }
        if (f.type == efr::answerOf(type) && f.seq == seq) {
          if (ans) *ans = f;
          {
            Lock l;
            g_lstats.count(booting, true);
            efrSt().requests = g_lstats.requests;
            efrSt().bootRequests = g_lstats.bootRequests;
          }
          // the rest of what was read: more frames
          for (int j = i + 1; j < k; j++)
            if (g_dec.feed(buf[j], f) && efr::isEvent(f.type)) dispatch(f);
          return f.len ? (int)f.payload[0] : (int)efr::ST_BAD_LEN;
        }
      }
    }
  }
  g_lastUnanswered = type;   // (1.5.1) named in the log when the radio stops answering
  Lock l;
  g_lstats.count(booting, false);
  efrSt().requests = g_lstats.requests;
  efrSt().timeouts = g_lstats.timeouts;
  efrSt().bootRequests = g_lstats.bootRequests;
  efrSt().bootTimeouts = g_lstats.bootTimeouts;
  return -1;
}

void dispatch(const efr::Frame& f) {
  if (g_haveEvSeq && f.type != efr::EV_BOOT) {
    uint8_t lost = efr::lostBetween(g_evSeq, f.seq);
    if (lost) { Lock l; efrSt().lost += lost; }
  }
  g_haveEvSeq = true;
  g_evSeq = f.seq;
  switch (f.type) {
    case efr::EV_ADV: {
      efr::Adv a;
      if (!efr::parseAdv(f.payload, f.len, &a)) return;
      bleadv::Advert b;
      memcpy(b.mac, a.mac, 6);
      b.addrType = a.randomAddr ? 1 : 0;
      b.rssi = a.rssi;
      b.len = a.n;
      memcpy(b.data, a.data, a.n);
      blescan::inject(b);
      Lock l;
      efrSt().advs++;
      return;
    }
    case efr::EV_ZB: {   // (1.5.0)
      efr::Zb* z = (efr::Zb*)malloc(sizeof(efr::Zb));
      if (!z) return;
      if (efr::parseZb(f.payload, f.len, z)) {
        Lock l;
        zbRing().put(*z);
        efrSt().zbFrames++;
      }
      free(z);
      return;
    }
    case efr::EV_ADV_EXT: {   // (1.5.0) into the ring, and (cut to what the scanner holds) into the shared scanner
      efr::AdvExt* x = (efr::AdvExt*)malloc(sizeof(efr::AdvExt));
      if (!x) return;
      if (efr::parseAdvExt(f.payload, f.len, x)) {
        if (x->addrType != 0xFF) {
          bleadv::Advert b;
          memcpy(b.mac, x->mac, 6);
          b.addrType = x->addrType ? 1 : 0;
          b.rssi = x->rssi;
          b.len = (uint8_t)(x->n > bleadv::ADV_MAX ? bleadv::ADV_MAX : x->n);
          memcpy(b.data, x->data, b.len);
          blescan::inject(b);
        }
        Lock l;
        extRing().put(*x);
        efrSt().extAdvs++;
      }
      free(x);
      return;
    }
    case efr::EV_RANGE: {   // (1.5.0)
      efr::RangeEv r;
      if (!efr::parseRange(f.payload, f.len, &r)) return;
      Lock l;
      rangeRing().put(r);
      efrSt().rangeEvents++;
      return;
    }
    case efr::EV_GFSK: {
      efr::Gfsk g;
      if (!efr::parseGfsk(f.payload, f.len, &g)) return;
      Lock l;
      efrSt().gfsk++;
      uint8_t next = (uint8_t)((g_rxHead + 1) % RXQ);
      if (next == g_rxTail) g_rxTail = (uint8_t)((g_rxTail + 1) % RXQ);   // full: the oldest goes
      Rx& r = efrRxq()[g_rxHead];
      r.ch = g.ch;
      r.rssi = g.rssi;
      r.n = g.n;
      memcpy(r.d, g.data, g.n);
      g_rxHead = next;
      return;
    }
    case efr::EV_ENERGY: {
      efr::Energy* e = (efr::Energy*)malloc(sizeof(efr::Energy));
      if (!e) return;
      if (efr::parseEnergy(f.payload, f.len, e)) {
        Lock l;
        efrSpec().add(*e, nowUnix());
        efrSt().sweeps++;
      }
      free(e);
      return;
    }
    case efr::EV_BUSY: {   // (1.5.1, ZIGMon radio 1.1.1) a full sweep's busy %, apart
      efr::Energy* e = (efr::Energy*)malloc(sizeof(efr::Energy));
      if (!e) return;
      if (efr::parseBusy(f.payload, f.len, e)) {
        Lock l;
        efrSpec().addBusy(*e);
      }
      free(e);
      return;
    }
    case efr::EV_BOOT: {
      efr::Boot b;
      if (efr::parseBoot(f.payload, f.len, &b)) {
        // (1.5.1) a start the gateway did not cause (not its reset pin), or one after a crash: in the log
        if (b.hasCrash) logCrash(b.crash, b.ver);
        else if (!g_booting && b.resetCause && !(b.resetCause == 0x02)) {
          char why[64];
          efr::resetCauseText(b.resetCause, why, sizeof why);
          LOGW(TAG, "ZIGMon radio %u.%u.%u restarted by itself (reset: %s)", b.ver[0], b.ver[1], b.ver[2], why);
        }
        Lock l;
        memcpy(efrSt().pins, b.pins, 4);
        g_wantGen++;   // it started again: tell it everything again
        g_listenGen++;
      }
      return;
    }
    default:
      return;
  }
}

// ---- what the module wants, applied (the task, state READY) --------------------------------------------
uint32_t g_appliedGen = 0xFFFFFFFF, g_appliedListen = 0xFFFFFFFF;
lr::GfskCfg g_appliedCfg = {};
bool g_haveCfg = false;

bool sendCfg(const lr::GfskCfg& c) {
  if (g_haveCfg && g_appliedCfg == c) return true;
  efr::GfskCfgReq r = {c.rate, c.dev, c.syncBits, c.sync, c.len, c.flags, c.preamble};
  uint8_t p[32];
  size_t n = efr::buildGfskCfg(r, p, sizeof p);
  int st = call(efr::GFSK_CFG, p, n, nullptr);
  if (st == efr::ST_OK) {
    g_appliedCfg = c;
    g_haveCfg = true;
    return true;
  }
  note("GFSK configuration refused: %s", efr::statusName(st));
  return false;
}

int applyWant() {
  Want w;
  uint32_t gen;
  {
    Lock l;
    w = g_want;
    gen = g_wantGen;
  }
  uint8_t p[96];
  int bad = 0;
  size_t n = efr::buildSetRadio(w.txDdbm, w.antenna, p, sizeof p);
  int st = call(efr::SET_RADIO, p, n, nullptr);
  if (st < 0) return -1;
  efr::BleScan s = {};
  s.on = w.bleRx;
  s.chmask = w.bleMask ? w.bleMask : 7;
  s.dwellMs = w.bleDwellMs;
  s.rssiMin = w.rssiMin;
  s.dedupMs = w.dedupMs;
  s.nf = w.nf;
  memcpy(s.flen, w.flen, sizeof s.flen);
  memcpy(s.fpre, w.fpre, sizeof s.fpre);
  uint16_t caps;
  {
    Lock l;
    caps = efrSt().haveInfo ? efrSt().info.caps : 0;
  }
  // (1.5.0) the submodules' asks, only to a radio that has them (a 1.0.x one gets the requests it always got)
  s.ext = (caps & efr::CAP_BLE_EXT) ? (uint8_t)(w.bleExt & ((caps & efr::CAP_BLE_CODED) ? 3 : 1)) : 0;
  n = efr::buildBleScan(s, p, sizeof p);
  if ((st = call(efr::BLE_SCAN, p, n, nullptr)) != efr::ST_OK) bad = st;
  n = efr::buildEnergy(w.spectrum, 0, efr::CH_MAX, w.sweepStep ? w.sweepStep : 1, w.sweepDwellUs, w.sweepPeriodMs, p, sizeof p,
                       (caps & efr::CAP_OCCUPANCY) ? w.busyDbm : 0);
  if ((st = call(efr::ENERGY, p, n, nullptr)) != efr::ST_OK) bad = st;
  if (caps & efr::CAP_ZB_RX) {
    uint8_t ch[efr::MAX_ZB_CH], k = 0;
    for (uint8_t c = efr::ZB_CH_MIN; c <= efr::ZB_CH_MAX; c++)
      if (w.zbMask & (1u << (c - efr::ZB_CH_MIN))) ch[k++] = c;
    n = efr::buildZbRx(k != 0, w.zbDwellMs ? w.zbDwellMs : 100, ch, k, w.zbBadFcs, p, sizeof p);
    if (n && (st = call(efr::ZB_RX, p, n, nullptr)) != efr::ST_OK) bad = st;
  }
  if (bad < 0) return -1;
  g_appliedGen = gen;
  g_capsApplied = caps;
  if (bad) note("a setting was refused: %s", efr::statusName(bad));
  return 0;
}

int applyListen() {
  lr::GfskCfg c;
  uint8_t ch;
  bool on;
  uint32_t gen;
  {
    Lock l;
    c = g_lcfg;
    ch = g_lch;
    on = g_listen;
    gen = g_listenGen;
  }
  uint8_t p[32];
  size_t n;
  if (on) {
    if (!sendCfg(c)) { g_appliedListen = gen; return 0; }
    n = efr::buildGfskRx(100, &ch, 1, p, sizeof p);
  } else {
    n = efr::buildGfskRx(100, nullptr, 0, p, sizeof p);
  }
  int st = call(efr::GFSK_RX, p, n, nullptr);
  if (st < 0) return -1;
  g_appliedListen = gen;
  return 0;
}

int sendQueued() {
  Tx t;
  {
    Lock l;
    if (!g_txn) return 0;
    t = efrTxq()[0];
    memmove(efrTxq(), efrTxq() + 1, sizeof(Tx) * (g_txn - 1));
    g_txn--;
  }
  if (!sendCfg(t.c)) return 0;
  uint8_t p[efr::MAX_PAYLOAD];
  size_t n = efr::buildGfskTx(t.repeats, 0, t.ch, t.nch, t.d, t.n, p, sizeof p);
  int st = call(efr::GFSK_TX, p, n, nullptr);
  {
    Lock l;
    g_listenGen++;   // the receive goes on with its own configuration
  }
  return st < 0 ? -1 : 0;
}

int advQueued() {
  AdvReq r;
  {
    Lock l;
    if (!g_advn) return 0;
    r = g_advq[0];
    memmove(g_advq, g_advq + 1, sizeof(AdvReq) * (g_advn - 1));
    g_advn--;
  }
  uint8_t p[64];
  int st;
  if (r.stop) {
    p[0] = r.a.slot;
    st = call(efr::BLE_ADV_STOP, p, 1, nullptr);
  } else {
    size_t n = efr::buildBleAdv(r.a, p, sizeof p);
    st = call(efr::BLE_ADV, p, n, nullptr);
  }
  return st < 0 ? -1 : 0;
}

bool fetchInfo() {
  efr::Frame a;
  if (call(efr::INFO, nullptr, 0, &a) != efr::ST_OK) return false;
  efr::Info i;
  if (!efr::parseInfo(a.payload, a.len, &i)) return false;
  logRadioInfo(i);
  Lock l;
  efrSt().info = i;
  efrSt().haveInfo = true;
  memcpy(efrSt().pins, i.pins, 4);
  efrSt().badFrames = g_dec.bad();
  return true;
}

// ---- booting and looking (the task) ------------------------------------------------------------------
bool pingOurs(uint32_t forMs) {
  uint32_t t0 = (uint32_t)millis();
  const uint8_t hello[4] = {'Z', 'G', 'M', 'N'};
  while ((uint32_t)millis() - t0 < forMs) {
    efr::Frame a;
    if (call(efr::PING, hello, 4, &a) == efr::ST_OK && a.len == 5 && !memcmp(a.payload + 1, hello, 4)) return true;
  }
  return false;
}

// Everything heard at 115200 for ms after sending p
size_t listen115(const uint8_t* p, size_t n, uint8_t* rx, size_t cap, uint32_t ms) {
  uart_flush_input(PORT);
  if (n) uartWrite(p, n);
  size_t got = 0;
  uint32_t t0 = (uint32_t)millis();
  while ((uint32_t)millis() - t0 < ms && got < cap) got += (size_t)uartRead(rx + got, cap - got, 20);
  return got;
}

void doBoot(uint32_t pingMs = 1500);
struct BootFlag {
  BootFlag() { g_booting = true; }
  ~BootFlag() { g_booting = false; }
};

// (radio modes) the probes of a foreign firmware at its own speed; what they read into efrSt().detail
efr::Firmware probeAsh(uint8_t* rx, size_t cap) {
  if (!uartOpen(BOOT_BAUD)) return efr::FW_NONE;
  size_t n = listen115(efr::ASH_RST, sizeof efr::ASH_RST, rx, cap, 1200);
  efr::Firmware fw = efr::classify115k(rx, n);
  if (fw == efr::FW_EZSP) {
    uint8_t av = 0;
    int rc = efr::ashResetCode(rx, n, &av);
    Lock l;
    if (rc >= 0) snprintf(efrSt().detail, sizeof efrSt().detail, "ASH v%u, reset code 0x%02X", av, (unsigned)rc);
    else copyStr(efrSt().detail, sizeof efrSt().detail, "ASH");
  }
  return fw;
}

efr::Firmware probeSpinel(uint8_t* rx, size_t cap) {
  if (!uartOpen(efr::BAUD_RCP)) return efr::FW_NONE;
  uint8_t req[16];
  size_t m = efr::spinelVersionRequest(1, req, sizeof req);
  size_t n = listen115(req, m, rx, cap, 600);
  char ver[sizeof efrSt().detail];
  bool reset = false;
  if (!efr::spinelVersion(rx, n, ver, sizeof ver, &reset) && !efr::looksHdlc(rx, n)) return n ? efr::FW_OTHER : efr::FW_NONE;
  Lock l;
  copyStr(efrSt().detail, sizeof efrSt().detail, ver[0] ? ver : "Spinel");
  return efr::FW_SPINEL;
}

// ---- (radio modes) the Zigbee router image's console (efr_router.h) ------------------------------------------------------------
// The task alone talks to it (one command at a time, each answer bounded in size and time); the web page asks for a job
// (routerRequest) and reads the last results (routerJson). Everything lives in PSRAM (allocated at the first use).
struct RouterState {
  bool cli;                       // the console answered (else the router is only assumed to run)
  efr::RtInfo info;
  efr::RtChild child[efr::RT_CHILD_MAX];
  int8_t nChild, childUsed, childSize;
  efr::RtNeighbor neigh[efr::RT_NEIGHBOR_MAX];
  int8_t nNeigh, neighUsed, neighSize;
  efr::RtCounter cnt[efr::RT_COUNTER_MAX];
  int8_t nCnt;
  uint32_t refreshedAt, refreshedMono;
  efr::RtMem mem;                 // (1.10.4) ZIGMon's TI router build: its heap and stack
  uint8_t job;                    // RT_* waiting (RT_NONE: none)
  bool busy;                      // a job runs
  char line[efr::RT_LINE_MAX + 1];   // the console box's line
  char console[2048];             // its answer (shown to the admin on the page only, never logged)
  char consoleLine[efr::RT_LINE_MAX + 1];
  uint32_t consoleAt;
  char action[16];                // the last action and how it went
  bool actionOk;
  char actionMsg[96];
  uint32_t actionAt;
  char events[8][160];            // what the image printed of its own (its debug lines: "Join network complete: 0x00")
  uint8_t evHead, evCount;
  char evPart[160];
  uint8_t evPartN;
  // (diagnostics) the last raw listen (RT_LISTEN): the first RT_RAW_MAX bytes heard, hex and text; how many in all
  bool haveRaw, rawReset;
  uint32_t rawTotal, rawMs, rawAt;
  char rawHex[efr::RT_RAW_MAX * 3];
  char rawText[efr::RT_RAW_MAX + 1];
  uint8_t rawTxBefore, rawTxAfter;   // (1.3.1) the EFR32's TX (our RX) before and after: efr::LineLevel
  int8_t rawRstBefore, rawRstAfter, rawBootAfter;   // RESET and BOOT read as inputs: 1 high, 0 low, -1 no pin
  // (1.3.2) the ESP32's TX, RTS and CTS released and watched during the same listen
  bool haveWatch;
  efr::LineWatch rawWatch[efr::WATCH_COUNT];
  uint32_t rawBaud;
};
RouterState* g_rt = nullptr;
const uint32_t RT_REFRESH_MIN_MS = 15000;   // a refresh at most this often (the page asks every 45 s while it is open)
uint32_t g_rtLastMs = 0;

RouterState* routerState() {   // under the lock
  if (!g_rt) g_rt = (RouterState*)bigAlloc(sizeof(RouterState));   // zeroed
  return g_rt;
}

void routerEventByte(RouterState* r, char c) {   // under the lock
  if (c == '\n') {
    if (r->evPartN) {
      r->evPart[r->evPartN] = 0;
      copyStr(r->events[r->evHead], sizeof r->events[0], r->evPart);
      r->evHead = (uint8_t)((r->evHead + 1) % 8);
      if (r->evCount < 8) r->evCount++;
    }
    r->evPartN = 0;
  } else if (r->evPartN < sizeof r->evPart - 1) {
    r->evPart[r->evPartN++] = c;
  }
}

// What the image printed between commands: into the events (printable text only)
void routerDrain(uint32_t waitMs) {
  uint8_t b[128];
  int n = uartRead(b, sizeof b, waitMs);
  if (n <= 0) return;
  char t[130];
  size_t k = efr::cliText(b, (size_t)n, t, sizeof t);
  // (1.10.4) the router's own trace ("zigmon trace on": lines "zt ..."), every line into the gateway's log
  static char tr[4][170];
  int nt = 0;
  {
    Lock l;
    RouterState* r = routerState();
    if (!r) return;
    for (size_t i = 0; i < k; i++) {
      uint8_t before = r->evHead;
      routerEventByte(r, t[i]);
      if (r->evHead != before && nt < 4) {
        const char* line = r->events[(r->evHead + 7) % 8];
        if (!strncmp(line, "zt ", 3)) copyStr(tr[nt++], sizeof tr[0], line);
      }
    }
  }
  for (int i = 0; i < nt; i++) LOGI(TAG, "router trace: %s", tr[i] + 3);
}

// One command, its answer (printable text, NUL-terminated) into out: until the prompt and a short quiet, at most maxMs and
// cap bytes. Its length (0: nothing answered).
size_t routerCmd(const char* line, char* out, size_t cap, uint32_t maxMs) {
  if (!cap) return 0;
  out[0] = 0;
  routerDrain(0);   // what came before is the image's own
  uartWrite((const uint8_t*)line, strlen(line));
  uartWrite((const uint8_t*)"\r\n", 2);
  size_t k = 0;
  uint8_t b[256];
  uint32_t t0 = (uint32_t)millis(), lastByte = t0;
  while ((uint32_t)millis() - t0 < maxMs && k + 1 < cap) {
    int n = uartRead(b, sizeof b, 20);
    uint32_t now = (uint32_t)millis();
    if (n > 0) {
      k += efr::cliText(b, (size_t)n, out + k, cap - k);
      lastByte = now;
    } else if (efr::answerDone(out, k) && now - lastByte >= 80) {
      break;
    }
  }
  return k;
}

// The console's first answer: the router image is there (its stack version into stack). Asked after a reset; it starts within
// a second or two (the Zigbee stack and NVM3 first), so twice.
size_t g_lastListenN = 0;   // (1.10.1) what the last probe heard (the log's)

bool probeRouter(uint8_t* rx, size_t cap, char* stack, size_t scap) {
  if (!uartOpen(BOOT_BAUD)) return false;
  for (int attempt = 0; attempt < 2; attempt++) {
    delay(attempt ? 1200 : 900);
    size_t n = listen115((const uint8_t*)efr::RT_PROBE, strlen(efr::RT_PROBE), rx, cap, 700);
    g_lastListenN = n;
    if (efr::routerAnswer(rx, n, stack, scap)) return true;
  }
  return false;
}

#if GW_RADIO_TI
uint32_t g_tiAskMs = 0;
const uint32_t TI_ASK_MS = 60000;   // (1.10.1) a silent router's console asked again this often
uint32_t g_tiHeard = 0;             // what the last ask heard (bytes): logged when it changes

// (1.10.1) what a silent console's ask heard, in the log: the count and its printable start (no secret is ever printed there)
void tiHeardLog(const uint8_t* rx) {
  size_t n = g_lastListenN;
  if (n == g_tiHeard && n) return;
  g_tiHeard = (uint32_t)n;
  char t[72];
  size_t k = 0;
  for (size_t i = 0; i < n && k < sizeof t - 1; i++) t[k++] = rx[i] >= 0x20 && rx[i] < 0x7f ? (char)rx[i] : '.';
  t[k] = 0;
  if (!n) LOGI(TAG, "the router's console: nothing heard after \"version\" (the line silent at 115200)");
  else LOGI(TAG, "the router's console: %u bytes heard after \"version\", no answer in them: \"%s\"", (unsigned)n, t);
}

// (1.10.1) a silent router's console asked again (Refresh, every minute): it answers - its cards are read from it
bool tiAskAgain() {
  uint8_t* rx = (uint8_t*)malloc(1024);
  if (!rx) return false;
  char stack[40] = {0};
  bool cli = probeRouter(rx, 1024, stack, sizeof stack);
  if (!cli) tiHeardLog(rx);
  free(rx);
  g_tiAskMs = (uint32_t)millis();
  if (!cli) return false;
  Lock l;
  efrSt().cli = true;
  efrSt().firmware = efr::FW_OTHER;
  efrSt().modeState = efr::MS_RUNNING;
  copyStr(efrSt().detail, sizeof efrSt().detail, stack[0] ? stack : "its console answers");
  RouterState* r = routerState();
  if (r) {
    r->cli = true;
    r->job = (uint8_t)efr32::RT_REFRESH;
  }
  LOGI(TAG, "the CC2652P's router answers on its console now (%s)", stack[0] ? stack : "no version");
  return true;
}
#endif

void routerAction(const char* what, bool ok, const char* msg) {
  Lock l;
  RouterState* r = routerState();
  if (!r) return;
  copyStr(r->action, sizeof r->action, what);
  r->actionOk = ok;
  copyStr(r->actionMsg, sizeof r->actionMsg, msg);
  r->actionAt = clockSet() ? nowUnix() : 0;
}

// the first line of an answer that says something (for the action's result)
void firstLine(const char* t, char* out, size_t cap) {
  while (*t == '\n' || *t == ' ') t++;
  size_t n = strcspn(t, "\n");
  if (n >= 2 && !strncmp(t + n - 2, "> ", 2)) n -= 2;
  if (n >= cap) n = cap - 1;
  memcpy(out, t, n);
  out[n] = 0;
}

void routerRefresh(char* t, size_t cap) {
  efr::RtInfo info;
  efr::RtChild* ch = (efr::RtChild*)bigAlloc(sizeof(efr::RtChild) * efr::RT_CHILD_MAX);
  efr::RtNeighbor* nb = (efr::RtNeighbor*)bigAlloc(sizeof(efr::RtNeighbor) * efr::RT_NEIGHBOR_MAX);
  efr::RtCounter* cn = (efr::RtCounter*)bigAlloc(sizeof(efr::RtCounter) * efr::RT_COUNTER_MAX);
  if (!ch || !cn || !nb) { bigFree(ch); bigFree(cn); bigFree(nb); return; }
  routerCmd(efr::RT_CMD_INFO, t, cap, 2500);
  bool haveInfo = efr::parseRouterInfo(t, &info);
  int cu = -1, cs = -1, nu = -1, ns = -1;
  routerCmd(efr::RT_CMD_CHILDREN, t, cap, 3000);
  int nc = efr::parseChildren(t, ch, efr::RT_CHILD_MAX, &cu, &cs);
  routerCmd(efr::RT_CMD_NEIGHBORS, t, cap, 2500);
  int nn = efr::parseNeighbors(t, nb, efr::RT_NEIGHBOR_MAX, &nu, &ns);
  routerCmd(efr::RT_CMD_COUNTERS, t, cap, 2500);
  int nk = efr::parseCounters(t, cn, efr::RT_COUNTER_MAX);
  efr::RtMem mem{};
#if GW_RADIO_TI
  routerCmd(efr::RT_CMD_MEM, t, cap, 1500);   // (1.10.4) its memory (an older build answers "No command found")
  efr::parseRouterMem(t, &mem);
#endif
  {
    Lock l;
    RouterState* r = routerState();
    if (r) {
      if (haveInfo) r->info = info;
      r->cli = r->cli || haveInfo;
      r->nChild = (int8_t)(nc < 0 ? -1 : nc);
      if (nc > 0) memcpy(r->child, ch, sizeof(efr::RtChild) * (size_t)nc);
      r->childUsed = (int8_t)cu;
      r->childSize = (int8_t)(cs > 127 ? 127 : cs);
      r->nNeigh = (int8_t)(nn < 0 ? -1 : nn);
      if (nn > 0) memcpy(r->neigh, nb, sizeof(efr::RtNeighbor) * (size_t)nn);
      r->neighUsed = (int8_t)nu;
      r->neighSize = (int8_t)ns;
      r->nCnt = (int8_t)nk;
      if (nk > 0) memcpy(r->cnt, cn, sizeof(efr::RtCounter) * (size_t)nk);
      r->refreshedAt = clockSet() ? nowUnix() : 0;
      r->refreshedMono = monoS();
      r->mem = mem;
    }
  }
  bigFree(ch);
  bigFree(cn);
  bigFree(nb);
  if (haveInfo) {
    Lock l;
    if (info.stack[0]) snprintf(efrSt().detail, sizeof efrSt().detail, "%s%s", strncmp(info.stack, "Z-Stack", 7) ? "EmberZNet " : "", info.stack);
  }
}

// (diagnostics) Everything the EFR32 sends for RT_RAW_MS at 115200, raw - after a RESET when reset (its boot output: the
// Zigbee router image prints the CLI's prompt "> " at its start). The first RT_RAW_MAX bytes kept (hex and text) for the page.
// (1.3.1, diagnostics) The EFR32's TX as our RX pin reads it, once with the ESP32's pull-down and once with its pull-up
// (a driven line keeps its level, a floating one follows the pull); the pull-up stays (a UART line idles high).
// (1.3.2) any line released to an input: the same measure
efr::LineLevel lineLevelOf(int8_t pin) {
  if (pin < 0) return efr::LINE_NONE;
  gpio_num_t p = (gpio_num_t)pin;
  gpio_set_pull_mode(p, GPIO_PULLDOWN_ONLY);
  delayMicroseconds(300);
  int lo = 0;
  for (int i = 0; i < 8; i++) { lo += gpio_get_level(p); delayMicroseconds(20); }
  gpio_set_pull_mode(p, GPIO_PULLUP_ONLY);
  delayMicroseconds(300);
  int hi = 0;
  for (int i = 0; i < 8; i++) { hi += gpio_get_level(p); delayMicroseconds(20); }
  return efr::lineLevel(lo >= 6, hi >= 6);
}
efr::LineLevel rxLineLevel() { return lineLevelOf(layout().rx); }   // (1.3.2) the layout's RX

// a line read as it is (no pull touched: RESET must not be pulled down by us): 1 high, 0 low, -1 no pin
int8_t pinLevel(int8_t pin) { return pin < 0 ? (int8_t)-1 : (int8_t)(gpio_get_level((gpio_num_t)pin) ? 1 : 0); }

// (1.3.2, diagnostics) The UART's RX moved onto a watched line that changed during the listen: the EFR32 reset again, what
// the UART decodes there in WATCH_DECODE_MS counted. The UART is opened again as it was afterwards (its pins exactly).
uint32_t decodeOn(int8_t pin) {
  if (pin < 0 || !g_uartOpen) return 0;
  pinMode((uint8_t)pin, INPUT);   // never driven by us while it listens there
  if (uart_set_pin(PORT, UART_PIN_NO_CHANGE, pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) return 0;
  uart_flush_input(PORT);
  resetInto(false);
  uint8_t tmp[64];
  uint32_t got = 0, t0 = (uint32_t)millis();
  while ((uint32_t)millis() - t0 < efr::WATCH_DECODE_MS) got += (uint32_t)uartRead(tmp, sizeof tmp, 20);
  return got;
}

void routerListen(bool reset) {
  const Wiring& wr = wiring();
  efr::LineLevel txBefore = rxLineLevel();
  int8_t rstBefore = pinLevel(wr.rst);
  // (1.3.2) the ESP32's TX, RTS and CTS let go of (inputs) and watched as well: an image whose UART is elsewhere shows there
  efr::LineWatch watch[efr::WATCH_COUNT];
  // (1.3.2) the layout's TX (the ESP32's TX GPIO, or its RX one when swapped) and the flow-control lines
  const int8_t wpin[efr::WATCH_COUNT] = {layout().tx, wr.rts, wr.cts};
  const uint32_t baud = g_uartBaud ? g_uartBaud : BOOT_BAUD;
  int wlast[efr::WATCH_COUNT];
  for (int k = 0; k < efr::WATCH_COUNT; k++) {
    watch[k] = efr::LineWatch{wpin[k], (uint8_t)efr::LINE_NONE, (uint8_t)efr::LINE_NONE, 0, false, 0};
    if (wpin[k] < 0) { wlast[k] = -1; continue; }
    pinMode((uint8_t)wpin[k], INPUT);
    watch[k].before = (uint8_t)lineLevelOf(wpin[k]);   // leaves its pull-up: a floating line reads high, no false changes
    wlast[k] = gpio_get_level((gpio_num_t)wpin[k]);
  }
  if (reset) {
    resetInto(false);
    uart_flush_input(PORT);
  }
  uint8_t* b = (uint8_t*)bigAlloc(efr::RT_RAW_MAX);
  uint8_t tmp[64];
  uint32_t total = 0, t0 = (uint32_t)millis();
  while ((uint32_t)millis() - t0 < efr::RT_RAW_MS) {
    // the watched lines sampled for 2 ms (their changes counted), then what the UART has, then the others' turn (1 tick)
    int64_t s0 = esp_timer_get_time();
    while (esp_timer_get_time() - s0 < 2000)
      for (int k = 0; k < efr::WATCH_COUNT; k++) {
        if (wlast[k] < 0) continue;
        int v = gpio_get_level((gpio_num_t)wpin[k]);
        if (v != wlast[k]) { watch[k].edges++; wlast[k] = v; }
      }
    int n = uartRead(tmp, sizeof tmp, 0);
    for (int i = 0; i < n; i++, total++)
      if (b && total < efr::RT_RAW_MAX) b[total] = tmp[i];
    vTaskDelay(1);
  }
  efr::LineLevel txAfter = rxLineLevel();
  int8_t rstAfter = pinLevel(wr.rst), bootAfter = pinLevel(wr.boot);
  for (int k = 0; k < efr::WATCH_COUNT; k++)
    if (wpin[k] >= 0) watch[k].after = (uint8_t)lineLevelOf(wpin[k]);
  // a line that changed: the UART's RX moved onto it after another reset (only when the listen reset the EFR32 too)
  if (reset)
    for (int k = 0; k < efr::WATCH_COUNT; k++)
      if (efr::watchActive(watch[k])) {
        watch[k].tried = true;
        watch[k].bytes = decodeOn(wpin[k]);
      }
  // every pin back exactly as the UART had it (TX, RX, our RTS low, CTS an input)
  uartClose();
  bool reopened = uartOpen(baud);
  for (int k = 0; k < efr::WATCH_COUNT; k++)   // no pull left on them (uartOpen's pinMode clears our RTS's and CTS's)
    if (wpin[k] >= 0) gpio_set_pull_mode((gpio_num_t)wpin[k], GPIO_FLOATING);
  size_t kept = total < efr::RT_RAW_MAX ? total : efr::RT_RAW_MAX;
  LOGI(TAG, "router: raw listen%s: %u bytes heard in %u s; other lines: TX %lu, RTS %lu, CTS %lu changes%s", reset ? " after a reset" : "",
       (unsigned)total, (unsigned)(efr::RT_RAW_MS / 1000), (unsigned long)watch[0].edges, (unsigned long)watch[1].edges,
       (unsigned long)watch[2].edges, reopened ? "" : " (the UART did not start again)");
  Lock l;
  RouterState* r = routerState();
  if (r) {
    efr::rawDump(b, b ? kept : 0, r->rawHex, sizeof r->rawHex, r->rawText, sizeof r->rawText);
    r->haveRaw = true;
    r->rawReset = reset;
    r->rawTotal = total;
    r->rawMs = efr::RT_RAW_MS;
    r->rawAt = clockSet() ? nowUnix() : 0;
    r->rawTxBefore = (uint8_t)txBefore;
    r->rawTxAfter = (uint8_t)txAfter;
    r->rawRstBefore = rstBefore;
    r->rawRstAfter = rstAfter;
    r->rawBootAfter = bootAfter;
    memcpy(r->rawWatch, watch, sizeof watch);
    r->rawBaud = baud;
    r->haveWatch = true;
    r->busy = false;
  }
  bigFree(b);
}

// The S_ROUTER state's work: a job asked by the page, the periodic refresh, else what the image prints of its own.
void serviceRouter() {
  uint8_t job;
  bool cli;
  char line[efr::RT_LINE_MAX + 1] = {0};
  {
    Lock l;
    RouterState* r = routerState();
    // with the console silent only the admin's console line and the raw listen are taken (the UART opened for them)
    bool diag = r && (r->job == efr32::RT_CONSOLE || r->job == efr32::RT_LISTEN);
    if (!r || ((!r->cli || !g_uartOpen) && !diag)) { job = efr32::RT_NONE; cli = false; }
    else {
      cli = true;
      job = r->job;
      r->job = efr32::RT_NONE;
      if (job != efr32::RT_NONE) r->busy = true;
      if (job == efr32::RT_CONSOLE || job == efr32::RT_LISTEN) copyStr(line, sizeof line, r->line);
    }
  }
#if GW_RADIO_TI
  if (!cli) {   // (1.10.1) a silent router: Refresh or a minute asks its console again
    bool ask;
    {
      Lock l;
      RouterState* r = routerState();
      ask = r && !r->cli && (r->job == efr32::RT_REFRESH || (uint32_t)millis() - g_tiAskMs > TI_ASK_MS);
      if (ask && r->job == efr32::RT_REFRESH) { r->job = efr32::RT_NONE; r->busy = true; }
    }
    if (ask) {
      bool ok = tiAskAgain();
      if (!ok) routerAction("refresh", false, "its console does not answer (115200 8N1): try Raw UART listen with the reset");
      Lock l;
      if (g_rt) g_rt->busy = false;
      return;
    }
  }
#endif
  if (!cli) { vTaskDelay(pdMS_TO_TICKS(100)); return; }
  if (job == efr32::RT_NONE) { routerDrain(50); return; }
  bool silent;
  {
    Lock l;
    silent = !g_rt || !g_rt->cli;
  }
  if (!g_uartOpen && !uartOpen(BOOT_BAUD)) {
    routerAction(job == efr32::RT_LISTEN ? "listen" : "console", false, "the UART did not start");
    Lock l;
    if (g_rt) g_rt->busy = false;
    return;
  }
  if (job == efr32::RT_LISTEN) { routerListen(line[0] != 0); return; }
  char* t = (char*)bigAlloc(efr::RT_ANSWER_MAX);
  if (!t) {
    routerAction("refresh", false, "no memory for the answer");
    Lock l;
    if (g_rt) g_rt->busy = false;
    return;
  }
  char msg[96] = {0};
  switch (job) {
    case efr32::RT_JOIN:
      routerCmd(efr::RT_CMD_JOIN, t, efr::RT_ANSWER_MAX, 2500);
      firstLine(t, msg, sizeof msg);
      routerAction("join", t[0] != 0, msg[0] ? msg : "no answer");
      LOGI(TAG, "router: network steering started (%s)", msg[0] ? msg : "no answer");
      break;
    case efr32::RT_LEAVE:
      routerCmd(efr::RT_CMD_LEAVE, t, efr::RT_ANSWER_MAX, 2500);
      firstLine(t, msg, sizeof msg);
      routerAction("leave", t[0] != 0, msg[0] ? msg : "no answer");
      LOGW(TAG, "router: asked to leave its Zigbee network (%s)", msg[0] ? msg : "no answer");
      break;
    case efr32::RT_IDENTIFY:
      routerCmd(efr::RT_CMD_IDENTIFY, t, efr::RT_ANSWER_MAX, 2500);
      firstLine(t, msg, sizeof msg);
      routerAction("identify", t[0] != 0, msg[0] ? msg : "no answer");
      break;
    case efr32::RT_CONSOLE: {
      size_t k = routerCmd(line, t, efr::RT_ANSWER_MAX, 4000);
      bool answered = k && efr::routerAnswer((const uint8_t*)t, k, nullptr, 0);
      if (!k) copyStr(t, efr::RT_ANSWER_MAX, "(nothing heard in 4 s)");
      // never into the log: the answer may hold keys ("keys print"); only that a line was sent
      LOGI(TAG, "router: a console line sent from the web UI (%u characters)", (unsigned)strlen(line));
      Lock l;
      RouterState* r = routerState();
      if (r) {
        copyStr(r->console, sizeof r->console, t);
        copyStr(r->consoleLine, sizeof r->consoleLine, line);
        r->consoleAt = clockSet() ? nowUnix() : 0;
        if (silent && answered) {   // it does answer after all: the console is read from now on
          r->cli = true;
          r->job = efr32::RT_REFRESH;
          LOGI(TAG, "router: its console answered a line from the web UI");
        }
      }
      break;
    }
    default:
      break;
  }
  if (job != efr32::RT_CONSOLE) {   // a refresh after every action (the state it changed), at most every RT_REFRESH_MIN_MS by itself
    if (job != efr32::RT_REFRESH) delay(300);
    routerRefresh(t, efr::RT_ANSWER_MAX);
    g_rtLastMs = (uint32_t)millis();
  }
  bigFree(t);
  Lock l;
  if (g_rt) g_rt->busy = false;
}

#if GW_RADIO_TI
// (1.9.0) the SLZB-06U's CC2652P: the tiradio module installed ZIGMon radio, found it answering and handed the UART over.
// No Gecko bootloader, no pin discovery (its UART is on fixed DIOs), no other mode: its RESET pulsed (the FLASH line high:
// the application), ZIGMon radio asked at 460800.
// (1.10.0) ZIGMon's Z-Stack router build on the CC2652P: the tiradio module found its console answering and handed the UART
// over. Its console speaks the EmberZNet router's commands and formats (efr_router.h, cc26xx/README.md): the same S_ROUTER
// work (serviceRouter) reads its network, children, neighbours and counters and runs its actions.
void doBootTiRouter() {
  setState(S_STARTING);
  note("starting: the router's console on the CC2652P");
  {
    Lock l;
    g_mode = efr::MODE_ZIGBEE_ROUTER;
    efrSt().mode = efr::MODE_ZIGBEE_ROUTER;
    efrSt().detail[0] = 0;
    efrSt().cli = false;
    efrSt().haveInfo = false;
  }
  uint8_t* rx = (uint8_t*)malloc(1024);
  char stack[40] = {0};
  bool cli = rx && probeRouter(rx, 1024, stack, sizeof stack);   // it runs already: no reset
  if (!cli && rx) tiHeardLog(rx);
  free(rx);
  {
    Lock l;
    efrSt().firmware = cli ? efr::FW_OTHER : efr::FW_NONE;
    efrSt().cli = cli;
    efrSt().modeState = cli ? efr::MS_RUNNING : efr::MS_NO_ANSWER;
    if (cli) copyStr(efrSt().detail, sizeof efrSt().detail, stack[0] ? stack : "its console answers");
    RouterState* r = routerState();
    if (r) {
      r->cli = cli;
      r->job = cli ? (uint8_t)efr32::RT_REFRESH : (uint8_t)efr32::RT_NONE;
      r->busy = false;
      if (!cli) r->info.have = false;
    }
  }
  g_rtLastMs = 0;
  g_tiAskMs = (uint32_t)millis();
  if (!cli) {   // (1.10.1) the router runs all the same: the same page (ZIGMon's map, the console line, the raw listen)
    setState(S_ROUTER);
    note("the router runs; its console does not answer (asked again every minute and on Refresh): its neighbourhood is ZIGMon's map");
    LOGW(TAG, "the CC2652P's router: its console does not answer (115200 8N1, \"version\"); asked again every minute");
    return;
  }
  setState(S_ROUTER);
  note("the Zigbee router answers on its console%s%s", stack[0] ? ": " : "", stack);
  LOGI(TAG, "the CC2652P's router answers on its console (%s)", stack[0] ? stack : "no version");
}

void doBootTi(uint32_t pingMs) {
  if (tiradio::handedMode() == ti::MODE_ROUTER) { doBootTiRouter(); return; }
  setState(S_STARTING);
  note("starting: reset, looking for ZIGMon radio on the CC2652P");
  g_haveCfg = false;
  g_haveEvSeq = false;
  g_dec.reset();
  {
    Lock l;
    efrSt().detail[0] = 0;
    efrSt().cli = false;
    efrSt().mode = efr::MODE_ZIGMON;
  }
  resetInto(false, efr::MODE_ZIGMON);
  delay(300);
  if (!uartOpen(efr::BAUD)) { note("the UART did not start"); setState(S_NO_ANSWER); return; }
  bool ours = pingOurs(pingMs);
  {
    Lock l;
    efrSt().firmware = ours ? efr::FW_ZIGMON : efr::FW_NONE;
    efrSt().modeState = ours ? efr::MS_RUNNING : efr::MS_NO_ANSWER;
    if (!ours) efrSt().haveInfo = false;
  }
  if (!ours) {
    uartClose();
    setState(S_NO_ANSWER);
    note("ZIGMon radio does not answer on the CC2652P: the Zigbee radio page looks at it again");
    tiradio::redetect();
    return;
  }
  fetchInfo();
  g_appliedGen = g_appliedListen = 0xFFFFFFFF;
  setState(S_READY);
  note("ZIGMon radio %u.%u.%u answers (CC2652P)", efrSt().info.ver[0], efrSt().info.ver[1], efrSt().info.ver[2]);
  LOGI(TAG, "ZIGMon radio %u.%u.%u is up on the CC2652P", efrSt().info.ver[0], efrSt().info.ver[1], efrSt().info.ver[2]);
}
#endif

void doBootAs(int mode, uint32_t pingMs) {
#if GW_RADIO_TI
  (void)mode;
  doBootTi(pingMs);
  return;
#endif
  BootFlag bf;
  setState(S_STARTING);
  efr32bridge::close();
  const efr::ModeInfo& mi = efr::modeInfo(mode);
  note("starting: reset, looking for %s", mi.product);
  g_haveCfg = false;
  g_haveEvSeq = false;
  g_dec.reset();
  {
    Lock l;
    efrSt().detail[0] = 0;
    efrSt().cli = false;
    efrSt().mode = (uint8_t)mode;
  }
  uint8_t* rx = (uint8_t*)malloc(1024);
  efr::Firmware fw = efr::FW_NONE;
  bool cli = false, routerCli = false;
  char stack[40] = {0};
  resetInto(false, mode);   // (1.3.2) the mode's image's UART layout, set while RESET is held
  // a coordinator or an RCP is asked first, at its own speed (no pin discovery: that is ZIGMon radio's); the router its
  // console: a real command ("version") - an empty line gets no answer from a CLI without echo
  if (rx && mode == efr::MODE_ZIGBEE_NCP) {
    delay(400);   // the NCP's start
    fw = probeAsh(rx, 1024);
  } else if (rx && mode == efr::MODE_THREAD_RCP) {
    delay(300);
    fw = probeSpinel(rx, 1024);
  } else if (rx && mode == efr::MODE_ZIGBEE_ROUTER) {
    routerCli = cli = probeRouter(rx, 1024, stack, sizeof stack);
    if (routerCli) {
      fw = efr::FW_OTHER;   // a text console: not ZIGMon radio, an NCP or an RCP
      Lock l;
      if (stack[0]) snprintf(efrSt().detail, sizeof efrSt().detail, "EmberZNet %s", stack);
      else copyStr(efrSt().detail, sizeof efrSt().detail, "its console answers");
    }
  }
  if (!routerCli && (fw != mi.expect || mi.expect == efr::FW_UNKNOWN)) {
    fw = efr::FW_NONE;
    // (1.3.2) the rest is asked in the board's own layout (ZIGMon radio's discovery); an image of a swapped layout that
    // runs drives the ESP32's TX line - then nothing is driven there and the mode's layout is put back
    bool swapMode = layoutFor(false, mode).swapped;
    if (swapMode) uartClose();   // nothing driven on the ESP32's TX line until it is known to float
    if (mode == efr::MODE_ZIGBEE_NCP || mode == efr::MODE_THREAD_RCP || swapMode) resetInto(false, efr::MODE_ZIGMON);
    delay(15);
    bool imageDrives = swapMode && wiring().tx >= 0 && !floating(wiring().tx);
    if (!imageDrives) discovery();
    if (imageDrives) {
      LOGI(TAG, "radio mode %s: its image drives the ESP32's TX line (its TX, the swapped layout): not asked further", mi.id);
    } else if (!uartOpen(efr::BAUD)) { note("the UART did not start"); setState(S_NO_ANSWER); free(rx); return; }
    if (!imageDrives) delay(10);
    if (imageDrives) {
      // nothing more to ask: what runs is the mode's image (or nothing we know)
    } else if (pingOurs(pingMs)) {
      fw = efr::FW_ZIGMON;
    } else if (rx) {
      // not ours: what then? SMLIGHT's Zigbee firmware (EZSP over ASH) at 115200; an RCP (HDLC); the bootloader
      fw = probeAsh(rx, 1024);
      if (fw == efr::FW_NONE || fw == efr::FW_OTHER) {
        size_t n = listen115((const uint8_t*)"\r\n", 2, rx, 1024, 600);
        if (n) fw = efr::classify115k(rx, n);
        cli = efr::looksCli(rx, n);
      }
      if (fw == efr::FW_NONE || fw == efr::FW_OTHER) {
        efr::Firmware f2 = probeSpinel(rx, 1024);   // an RCP at its 460800
        if (f2 == efr::FW_SPINEL || fw == efr::FW_NONE) fw = f2;
      }
    }
  }
  free(rx);
  // (1.3.2) not ZIGMon radio: the mode's image layout again (set while RESET is held) before anything talks to it
  if (fw != efr::FW_ZIGMON && layoutFor(false, mode).swapped && !layout().swapped) resetInto(false, mode);
  efr::Decision d = efr::decide(mode, fw, cli);
  {
    Lock l;
    efrSt().firmware = fw;
    efrSt().cli = cli;
    efrSt().modeState = d.state;
    if (fw != efr::FW_ZIGMON) efrSt().haveInfo = false;
  }
  if (fw == efr::FW_ZIGMON && d.state == efr::MS_RUNNING) {
    fetchInfo();
    g_appliedGen = g_appliedListen = 0xFFFFFFFF;
    setState(S_READY);
    note("ZIGMon radio %u.%u.%u answers", efrSt().info.ver[0], efrSt().info.ver[1], efrSt().info.ver[2]);
    {
      char why[64];
      efr::resetCauseText(efrSt().info.resetCause, why, sizeof why);
      LOGI(TAG, "ZIGMon radio %u.%u.%u is up (its last reset: %s)", efrSt().info.ver[0], efrSt().info.ver[1], efrSt().info.ver[2], why);
    }
    return;
  }
  if (fw == efr::FW_ZIGMON) {   // ours, in another mode
    Lock l;
    efrSt().haveInfo = false;
  }
  if (d.state == efr::MS_RUNNING && d.bridge) {
    char err[96] = {0};
    if (uartOpen(mi.baud) && efr32bridge::open(mode, (int)PORT, err, sizeof err)) {
      setState(S_BRIDGE);
      note("%s answers%s%s: bridged to TCP", mi.label, efrSt().detail[0] ? ", " : "", efrSt().detail);
    } else {
      setState(S_BRIDGE);
      note("%s answers, but the bridge did not start: %s", mi.label, err[0] ? err : "the UART did not start");
    }
    LOGI(TAG, "%s runs: the bridge is %s", mi.label, efr32bridge::listening() ? "up" : "down");
    return;
  }
  {
    Lock l;   // (radio modes) the router's console: talked to in S_ROUTER (serviceRouter) when it answered
    RouterState* r = routerState();
    if (r) {
      r->cli = routerCli;
      r->job = routerCli ? (uint8_t)efr32::RT_REFRESH : (uint8_t)efr32::RT_NONE;
      r->busy = false;
      if (!routerCli) r->info.have = false;
    }
  }
  if (routerCli && (d.state == efr::MS_RUNNING || d.state == efr::MS_ASSUMED)) {   // the UART stays open at 115200
    g_rtLastMs = 0;
    setState(S_ROUTER);
    note("the Zigbee router answers on its console%s%s", stack[0] ? ": EmberZNet " : "", stack);
    LOGI(TAG, "radio mode %s: its console answers (%s)", mi.id, stack[0] ? stack : "no version");
    return;
  }
  uartClose();
  if (d.state == efr::MS_RUNNING || d.state == efr::MS_ASSUMED) {   // the router: on its own
    setState(S_ROUTER);
    note(d.state == efr::MS_RUNNING ? "the Zigbee router image runs (its console answered)"
                                    : "the Zigbee router assumed running: its console did not answer");
    LOGI(TAG, "radio mode %s: %s", mi.id, efr::modeStateName(d.state));
    return;
  }
  if (d.state == efr::MS_BOOTLOADER) {
    setState(S_BOOTLOADER);
    note("only the Gecko bootloader runs: install a firmware");
  } else if (d.state == efr::MS_NO_ANSWER) {
    holdReset();
    setState(S_NO_ANSWER);
    note("The EFR32 doesn't answer; it is kept in reset.");
  } else {
    holdReset();   // quiet: it is no use to this mode running
    setState(S_FOREIGN);
    if (mode == efr::MODE_ZIGMON)
      note("%s is installed on the EFR32 - kept in reset, as this mode doesn't use it. Install ZIGMon radio to use the chip.",
           efr::firmwareLabel(fw));
    else note("%s is installed on the EFR32 - kept in reset; switch to %s to install its image.", efr::firmwareLabel(fw), mi.label);
  }
  LOGI(TAG, "radio mode %s: %s found", mi.id, efr::firmwareLabel(fw));
}

void doBoot(uint32_t pingMs) { doBootAs(g_mode, pingMs); }

// The bootloader's menu; its version into efrSt().bootloader. False when it does not answer.
bool enterBootloader() {
  resetInto(true);
  delay(60);
  const Wiring& w = wiring();
  if (!uartOpen(BOOT_BAUD)) return false;
  bool ok = false;
  char* t = (char*)malloc(768);
  if (!t) return false;
  for (int attempt = 0; attempt < 3 && !ok; attempt++) {
    size_t n = listen115((const uint8_t*)"\r\n", 2, (uint8_t*)t, 767, 700);
    t[n] = 0;
    for (size_t i = 0; i < n; i++)
      if (!t[i]) t[i] = ' ';
    efr::Banner b;
    efr::parseBanner(t, &b);
    if (b.menu || b.gecko) {
      ok = true;
      Lock l;
      copyStr(efrSt().bootloader, sizeof efrSt().bootloader, b.version[0] ? b.version : "?");
    }
  }
  free(t);
  if (w.boot >= 0) digitalWrite((uint8_t)w.boot, HIGH);   // the next reset boots the application
  return ok;
}

// (1.3.0) The last good image on the data partition (blob "radio"/"good", its version in "goodver"): read once.
void loadKept() {
  if (g_keptLoaded || !datafs::mounted()) return;
  g_keptLoaded = true;
  char meta[48] = {0};
  size_t m = datafs::blobGet("radio", "goodver", meta, sizeof meta - 1);
  unsigned long size = 0;
  char ver[12] = {0};
  if (!m || sscanf(meta, "%11s %lu", ver, &size) != 2 || size < 64 || size > 1024 * 1024) return;
  uint8_t* d = (uint8_t*)bigAlloc(size);
  if (!d) return;
  efr::Image im;
  if (datafs::blobGet("radio", "good", d, size) != size || efr::describe(d, size, "kept", &im) || im.kind != efr::GBL_ZIGMON ||
      strcmp(im.version, ver)) {
    bigFree(d);
    return;
  }
  Lock l;
  if (g_kept) bigFree(g_kept);
  g_kept = d;
  g_keptN = size;
  copyStr(efrSt().keptVersion, sizeof efrSt().keptVersion, ver);
  efrSt().keptSize = (uint32_t)size;
  efrSt().keptOnData = true;
}

// After a good install: this image is the one to go back to next time (taken over; the built-in one is never copied).
void keep(uint8_t* data, size_t n, const char* version) {
  bool onData = false;
  if (data && datafs::mounted()) {
    char meta[48];
    snprintf(meta, sizeof meta, "%s %lu", version, (unsigned long)n);
    onData = datafs::blobPut("radio", "good", data, n) && datafs::blobPut("radio", "goodver", meta, strlen(meta));
  } else if (!data && datafs::mounted()) {
    datafs::blobRemove("radio", "good");
    datafs::blobRemove("radio", "goodver");
  }
  Lock l;
  if (g_kept && g_kept != data) bigFree(g_kept);
  g_kept = data;
  g_keptN = data ? n : 0;
  copyStr(efrSt().keptVersion, sizeof efrSt().keptVersion, data ? version : "");
  efrSt().keptSize = data ? (uint32_t)n : 0;
  efrSt().keptOnData = onData;
}

// The device's side of efr::installSafe: the Gecko bootloader over XMODEM, and a restart into the application.
class DevFlasher : public efr::Flasher {
 public:
  Tx flash(const uint8_t* img, size_t n, char* msg, size_t cap) override {
    {
      Lock l;
      efrSt().state = S_FLASHING;
      efrSt().flashTotal = (uint32_t)n;
      efrSt().flashSent = 0;
    }
    note("installing: entering the bootloader");
    if (!enterBootloader()) {
      snprintf(msg, cap, "the Gecko bootloader did not answer");
      return TX_NOT_STARTED;
    }
    note("installing over XMODEM (Gecko bootloader %s)", efrSt().bootloader);
    uartWrite((const uint8_t*)"1", 1);
    efr::Xmodem x;
    x.begin(img, n, (uint32_t)millis());
    uint8_t out[efr::Xmodem::PACKET];
    char tail[160];
    size_t tn = 0;
    uint32_t t0 = (uint32_t)millis();
    while (x.state() != efr::Xmodem::DONE && x.state() != efr::Xmodem::FAILED && (uint32_t)millis() - t0 < 10u * 60u * 1000u) {
      uint8_t buf[64];
      int k = uartRead(buf, sizeof buf, 10);
      for (int i = 0; i < k; i++) {
        size_t o = x.onByte(buf[i], (uint32_t)millis(), out);
        if (o) uartWrite(out, o);
      }
      size_t o = x.tick((uint32_t)millis(), out);
      if (o) uartWrite(out, o);
      Lock l;
      efrSt().flashSent = (uint32_t)x.sentBytes();
    }
    if (x.state() != efr::Xmodem::DONE) {
      snprintf(msg, cap, "%s", x.state() == efr::Xmodem::FAILED ? x.error() : "it took longer than 10 minutes");
      // no block taken: the bootloader wrote nothing
      return x.sentBytes() == 0 ? TX_NOT_STARTED : TX_BROKEN;
    }
    uint32_t code = 0;
    efr::UploadResult res = efr::UP_NONE;
    uint32_t t1 = (uint32_t)millis();
    while ((uint32_t)millis() - t1 < 4000 && res == efr::UP_NONE) {
      int k = uartRead((uint8_t*)tail + tn, sizeof tail - 1 - tn, 50);
      tn += (size_t)k;
      tail[tn] = 0;
      for (size_t i = 0; i < tn; i++)
        if (!tail[i]) tail[i] = ' ';
      res = efr::parseUploadResult(tail, &code);
      if (tn > sizeof tail - 40) { memmove(tail, tail + 80, tn - 80); tn -= 80; }
    }
    if (res == efr::UP_ABORTED) {
      snprintf(msg, cap, "the bootloader refused the image (error 0x%02lX)", (unsigned long)code);
      return TX_BROKEN;
    }
    // (1.3.5) rounded as the page rounds an image's size: "264 KB" in the list, "264 KB written" here (was 263)
    snprintf(msg, cap, "%u KB written%s", (unsigned)((n + 512) / 1024), res == efr::UP_COMPLETE ? "" : " (no answer from the bootloader)");
    return TX_DONE;
  }
  bool bootOurs(uint32_t ms, uint8_t ver[3]) override {
    doBootAs(efr::MODE_ZIGMON, ms);
    Lock l;
    if (efrSt().state != S_READY) return false;
    memcpy(ver, efrSt().info.ver, 3);
    return true;
  }
  void phase(const char* what) override {
    Lock l;
    copyStr(efrSt().flashPhase, sizeof efrSt().flashPhase, what);
  }
  // (radio modes) the coordinator must answer ASH, the RCP Spinel (doBootAs asks it at its speed first, then everything)
  bool bootForeign(uint8_t expect, uint32_t ms) override {
    int m = expect == efr::FW_EZSP ? efr::MODE_ZIGBEE_NCP : expect == efr::FW_SPINEL ? efr::MODE_THREAD_RCP : -1;
    if (m < 0) return true;
    uint32_t t0 = (uint32_t)millis();
    do {
      doBootAs(m, 1500);
      Lock l;
      if (efrSt().firmware == expect) return true;
    } while ((uint32_t)millis() - t0 < ms);
    return false;
  }
};

void doInstall() {
  efr32bridge::close();   // (radio modes) the bridge's client loses the radio while it is written
  uint8_t* data;
  size_t n;
  bool builtin;
  const char* source;
  char from[12];
  int toMode, fromMode;
  {
    Lock l;
    toMode = g_imgMode;
    fromMode = g_mode;
    g_imgMode = -1;
    efrSt().switchTo = (int8_t)toMode;
    efrSt().switchFrom = (int8_t)fromMode;
    data = g_img;
    n = g_imgN;
    builtin = g_imgBuiltin;
    source = g_imgSource;
    g_img = nullptr;
    g_imgPending = false;
    from[0] = 0;
    if (efrSt().firmware == efr::FW_ZIGMON && efrSt().haveInfo) efr::versionText3(efrSt().info.ver, from, sizeof from);
    efrSt().state = S_FLASHING;
    efrSt().flashTotal = (uint32_t)n;
    efrSt().flashSent = 0;
    efrSt().flashOk = false;
    efrSt().flashRestored = false;
    efrSt().flashResult[0] = 0;
    copyStr(efrSt().flashSource, sizeof efrSt().flashSource, source);
    copyStr(efrSt().flashFrom, sizeof efrSt().flashFrom, from);
  }
  loadKept();
  efr::Image next, bi, kept;
  efr::describe(builtin ? EFR32_FW : data, n, builtin ? "builtin" : source, &next);
  if (toMode > efr::MODE_ZIGMON) next.expect = efr::modeInfo(toMode).expect;   // (radio modes) verified by detection
  efr::describe(EFR32_FW, EFR32_FW_SIZE, "builtin", &bi);
  bool haveKept = g_kept && !efr::describe(g_kept, g_keptN, "kept", &kept) && kept.kind == efr::GBL_ZIGMON;
  const efr::Image* fallback = efr::pickFallback(from, haveKept ? &kept : nullptr, &bi);
  {
    Lock l;
    efrSt().flashKind = next.kind;
    copyStr(efrSt().flashVersion, sizeof efrSt().flashVersion, next.version);
  }
  LOGI(TAG, "install: %s %s from %s (running %s; going back to %s %s if it does not answer)",
       next.kind == efr::GBL_ZIGMON ? "ZIGMon radio" : efr::gblKindName(next.kind), next.version, source, from[0] ? from : "another firmware",
       fallback ? fallback->source : "nothing", fallback ? fallback->version : "");
  DevFlasher dev;
  efr::Outcome o = efr::installSafe(dev, next, fallback);
  // (radio modes) the mode follows what runs: the switch's on success, ZIGMon radio when that was put back
  if (toMode >= 0) {
    int now = o.ok ? toMode : o.restored ? (int)efr::MODE_ZIGMON : o.wrote ? toMode : fromMode;
    g_mode = now;
    LOGI(TAG, "radio mode: %s (asked: %s)", efr::modeInfo(now).id, efr::modeInfo(toMode).id);
  }
  // a foreign image, or one not ours that broke: what runs now is detected as at every start
  if (efrSt().state == S_FLASHING || (toMode >= 0 && efrSt().mode != (uint8_t)g_mode)) doBoot();
  if (o.ok && next.kind == efr::GBL_ZIGMON) {
    if (builtin) keep(nullptr, 0, "");                        // the built-in one runs: it is the fallback itself
    else { keep(data, n, next.version); data = nullptr; }    // taken over
  } else if (o.restored && fallback == &bi) {
    keep(nullptr, 0, "");
  }
  if (data) bigFree(data);
  char msg[200];
  snprintf(msg, sizeof msg, "%s", o.msg);
  if (o.ok && next.kind != efr::GBL_ZIGMON && toMode > efr::MODE_ZIGMON)   // (radio modes) what the mode says, not "nothing answers"
    snprintf(msg + strlen(msg), sizeof msg - strlen(msg), "; %s %s", efr::modeInfo(toMode).label,
             efrSt().modeState == efr::MS_ASSUMED ? "assumed running (its console did not answer)" : "answers");
  else if (o.ok && next.kind != efr::GBL_ZIGMON)
    snprintf(msg + strlen(msg), sizeof msg - strlen(msg), "; now: %s", efr::firmwareLabel(efrSt().firmware));
  Lock l;
  efrSt().switchTo = efrSt().switchFrom = -1;
  efrSt().flashOk = o.ok;
  efrSt().flashRestored = o.restored;
  copyStr(efrSt().flashResult, sizeof efrSt().flashResult, msg);
  efrSt().flashAt = nowUnix();
  efrSt().flashPhase[0] = 0;
  LOGI(TAG, "install: %s", msg);
}

// (1.3.0) the link test: n pings, each with its round trip
void doLinkTest(uint16_t n) {
  efr::PingStats ps;
  const uint8_t hello[8] = {'Z', 'G', 'M', 'N', 'L', 'I', 'N', 'K'};
  for (uint16_t i = 0; i < n && g_run; i++) {
    efr::Frame a;
    bool retried = false;
    int64_t t0 = esp_timer_get_time();
    int st = call(efr::PING, hello, sizeof hello, &a, efr::TIMEOUT_MS, efr::RETRIES, &retried);
    uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
    ps.add(st == efr::ST_OK && a.len == 1 + sizeof hello, us, retried);
    {
      Lock l;
      efrSt().ping = ps;
    }
    readFrames(2);
  }
  Lock l;
  efrSt().ping = ps;
  efrSt().pingRunning = false;
  efrSt().pingAt = nowUnix();
}

// (1.3.0) the radio self-test (SELFTEST): RX on 2440 MHz for 1 s, then one advertisement
void doSelfTest() {
  uint8_t p[4];
  size_t n = efr::buildSelfTest(40, 1000, p, sizeof p);
  efr::Frame a;
  int st = call(efr::SELFTEST, p, n, &a, 1600, 1);
  efr::SelfTest t;
  memset(&t, 0, sizeof t);
  bool ok = st == efr::ST_OK && efr::parseSelfTest(a.payload, a.len, &t);
  fetchInfo();
  Lock l;
  efrSt().selfTestRunning = false;
  efrSt().haveSelfTest = ok;
  efrSt().selfTest = t;
  efrSt().selfTestAt = nowUnix();
  if (ok) efr::selfTestVerdict(t, efrSt().haveInfo ? &efrSt().info : nullptr, efrSt().selfTestVerdict, sizeof efrSt().selfTestVerdict);
  else snprintf(efrSt().selfTestVerdict, sizeof efrSt().selfTestVerdict, "%s", st < 0 ? "no answer to the self-test" : "the self-test was refused (an older ZIGMon radio?)");
  g_appliedGen = g_appliedListen = 0xFFFFFFFF;   // what it does is set again
}

// (1.6.1) the active survey's beacon request: sent from here
int beaconQueued() {
  uint8_t ch;
  {
    Lock l;
    ch = g_beaconCh;
    g_beaconCh = 0;
  }
  if (!ch) return 0;
  int st = call(efr::ZB_BEACON, &ch, 1, nullptr);
  if (st < 0) return -1;
  if (st != efr::ST_OK) note("the beacon request on channel %u was refused: %s", (unsigned)ch, efr::statusName(st));
  return 0;
}

// (1.5.0) a range test asked: sent from here
int rangeQueued() {
  RangeReq q;
  {
    Lock l;
    if (!g_rangeReq.pending) return 0;
    q = g_rangeReq;
    g_rangeReq.pending = false;
  }
  uint8_t p[16];
  size_t n = efr::buildRange(q.mode, q.ch, q.count, q.iv, q.id, q.peer, p, sizeof p);
  int st = n ? call(efr::RANGE, p, n, nullptr) : efr::ST_BAD_ARG;
  if (st < 0) return -1;
  if (st != efr::ST_OK) note("the range test was refused: %s", efr::statusName(st));
  return 0;
}

void serviceReady() {
  static uint32_t lastInfo = 0;
  static uint8_t fails = 0;
  readFrames(20);
  int r = 0;
  bool wantDirty, listenDirty;
  {
    Lock l;
    wantDirty = g_appliedGen != g_wantGen || (efrSt().haveInfo && efrSt().info.caps != g_capsApplied);
    listenDirty = g_appliedListen != g_listenGen;
  }
  if (wantDirty) r |= applyWant();
  if (!r) r |= rangeQueued();
  if (!r) r |= beaconQueued();
  if (!r) r |= sendQueued();
  if (!r) r |= advQueued();
  if (!r && listenDirty) r |= applyListen();
  if (!r && (uint32_t)millis() - lastInfo >= INFO_EVERY_MS) {
    lastInfo = (uint32_t)millis();
    if (!fetchInfo()) r = -1;
  }
  if (r < 0) {
    if (++fails >= 3) {
      fails = 0;
      if (g_lastUnanswered)
        LOGW(TAG, "ZIGMon radio stopped answering (%s unanswered, 3 tries): reset", efr::requestName(g_lastUnanswered));
      else
        LOGW(TAG, "ZIGMon radio stopped answering: reset");
      note("stopped answering: reset");
      doBoot();
    }
  } else {
    fails = 0;
  }
}

void taskMain(void*) {
  doBoot();
  while (g_run) {
    bool inst, rd, bl, stt, rst;
    uint16_t pings;
    State s;
    {
      Lock l;
      rst = g_resetReq;
      g_resetReq = false;
      inst = g_imgPending;
      rd = g_redetect;
      bl = g_readBl;
      pings = g_pingN;
      stt = g_selfTestReq;
      g_redetect = g_readBl = g_selfTestReq = false;
      g_pingN = 0;
      s = efrSt().state;
    }
    if (inst) doInstall();
    else if (pings && s == S_READY) doLinkTest(pings);
    else if (stt && s == S_READY) doSelfTest();
    else if (bl) { enterBootloader(); doBoot(); }
    else if (rd) doBoot();
    else if (rst && s == S_BRIDGE) {   // (radio modes) "Reset radio": the RESET line pulsed, the bridge stays
      resetInto(false);
      efr32bridge::radioReset();
      Lock l;
      efrSt().radioResets++;
      LOGI(TAG, "the radio was reset (RESET pulsed) under the bridge");
    } else if (rst) {
      doBoot();
      Lock l;
      efrSt().radioResets++;
    } else if (s == S_READY) serviceReady();
    else if (s == S_BRIDGE) efr32bridge::service(10);
    else if (s == S_ROUTER) serviceRouter();   // (radio modes) the router's console: one job at a time
    else vTaskDelay(pdMS_TO_TICKS(100));
  }
  efr32bridge::close();
  uartClose();
#if GW_RADIO_TI
  // (1.9.0) the CC2652P is the tiradio module's again: left running as it is (that module looks at it, resets it, holds it)
  for (int8_t pin : {wiring().tx, wiring().rx})
    if (pin >= 0) pinMode((uint8_t)pin, INPUT);
#else
  holdReset();
  if (wiring().boot >= 0) pinMode((uint8_t)wiring().boot, INPUT);   // left alone again, as the board does
  board::radioApply();
#endif
  setState(S_OFF);
  note("off");
  g_task = nullptr;
  vTaskDelete(nullptr);
}

void ensureMutex() {
  if (!g_mx) g_mx = xSemaphoreCreateMutex();
}

// ---- the link the Light remotes module drives ----------------------------------------------------------------
class Link : public lr::GfskLink {
 public:
  bool ready() override { ensureMutex(); Lock l; return efrSt().state == S_READY; }
  const char* problem() override {
    ensureMutex();
    Lock l;
    if (!g_run) return "the EFR32 radio module (efr32radio) is off";
    if (efrSt().state == S_READY) return "";
    if (g_mode != efr::MODE_ZIGMON)
      return "the EFR32 runs in another radio mode (Zigbee or Thread): its BLE and 2.4 GHz features are off";
    if (efrSt().state == S_FOREIGN) return "the EFR32 runs another firmware: install ZIGMon radio (EFR32 radio page)";
    return "the EFR32 is not ready yet";
  }
  void listen(const lr::GfskCfg& c, uint8_t ch) override {
    Lock l;
    if (g_listen && g_lcfg == c && g_lch == ch) return;
    g_lcfg = c;
    g_lch = ch;
    g_listen = true;
    g_listenGen++;
    g_rxHead = g_rxTail = 0;
  }
  void stopListen() override {
    Lock l;
    if (!g_listen) return;
    g_listen = false;
    g_listenGen++;
  }
  bool send(const lr::GfskCfg& c, const uint8_t* chs, uint8_t nch, const uint8_t* d, uint8_t n, uint16_t repeats) override {
    if (!nch || nch > efr::MAX_GFSK_CH || !n || n > efr::MAX_GFSK_LEN) return false;
    Lock l;
    if (g_txn >= TXQ || efrSt().state != S_READY) return false;
    Tx& t = efrTxq()[g_txn++];
    t.c = c;
    memcpy(t.ch, chs, nch);
    t.nch = nch;
    memcpy(t.d, d, n);
    t.n = n;
    t.repeats = repeats;
    return true;
  }
  bool poll(uint8_t* ch, int8_t* rssi, uint8_t* d, uint8_t cap, uint8_t* n) override {
    Lock l;
    if (g_rxTail == g_rxHead) return false;
    const Rx& r = efrRxq()[g_rxTail];
    *ch = r.ch;
    *rssi = r.rssi;
    *n = r.n;
    memcpy(d, r.d, r.n < cap ? r.n : cap);
    g_rxTail = (uint8_t)((g_rxTail + 1) % RXQ);
    return true;
  }
};
Link g_link;

}  // namespace

// ---- the public calls -------------------------------------------------------------------------------------------
const char* stateName(int s) {
  switch (s) {
    case S_STARTING: return "starting";
    case S_READY: return "ready";
    case S_FOREIGN: return "foreign";
    case S_BOOTLOADER: return "bootloader";
    case S_FLASHING: return "flashing";
    case S_NO_ANSWER: return "no_answer";
    case S_BRIDGE: return "bridge";
    case S_ROUTER: return "router";
    default: return "off";
  }
}

const Wiring& wiring() {
  // the SLZB-06Mg26U (core_board.cpp, README section 16): UART on GPIO 17 (TX) / 18 (RX), RTS 14, CTS 15
  static Wiring w = {17, 18, 14, 15, board::current().radioBoot, board::current().radioRst};
  return w;
}

bool available() { return wiring().rst >= 0 && wiring().tx >= 0; }

Want defaults() {
  Want w;
  memset(&w, 0, sizeof w);
  w.bleRx = true;
  w.bleMask = 7;
  w.bleDwellMs = 30;
  w.rssiMin = -100;
  w.dedupMs = 0;
  w.spectrum = false;
  w.sweepStep = 1;
  w.sweepDwellUs = 400;
  w.sweepPeriodMs = 1000;
  w.txDdbm = 100;
  w.zbDwellMs = 100;
  return w;
}

State state() {
  ensureMutex();
  Lock l;
  return efrSt().state;
}

Status status() {
  ensureMutex();
  Lock l;
  return efrSt();
}

void start(const Want& w) {
  ensureMutex();
  if (!available() || g_run) { setWant(w); return; }
#if GW_RADIO_TI
  // only once the tiradio module found ZIGMon radio running and let go of the UART (the efr32radio module tries again)
  if (!tiradio::handed()) { setWant(w); setState(S_OFF); note("waiting: the Zigbee radio (CC2652P) is not in the ZIGMon radio mode"); return; }
#endif
  // switched off a moment ago: the old task finishes first (an install it runs is never cut short)
  for (int i = 0; i < 300 && g_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
  if (g_task) { LOGW(TAG, "the previous EFR32 task still runs: switch it on again in a moment"); return; }
  {
    Lock l;
    g_want = w;
    g_wantGen++;
    efrSt().state = S_STARTING;
    efrSt().mode = (uint8_t)g_mode;
    efrSt().switchTo = efrSt().switchFrom = -1;
    efrSpec().clear();
  }
  g_run = true;
  if (xTaskCreatePinnedToCore(taskMain, "efr32", 6144, nullptr, 5, &g_task, 1) != pdPASS) {
    g_run = false;
    g_task = nullptr;
    setState(S_OFF);
    LOGE(TAG, "no memory for the task");
  }
}

void stop() {
  ensureMutex();
  g_run = false;   // the task ends at its next turn and hands the RESET line back to the board setting
}

bool running() { return g_run || g_task != nullptr; }

void setWant(const Want& w) {
  ensureMutex();
  Lock l;
  g_want = w;
  g_wantGen++;
}

void redetect() {
  ensureMutex();
  Lock l;
  g_redetect = true;
}

void readBootloader() {
  ensureMutex();
#if GW_RADIO_TI
  return;   // no Gecko bootloader
#endif
  Lock l;
  g_readBl = true;
}

#if GW_RADIO_TI
// (1.9.0) the CC2652P's firmware is the tiradio module's to install (over its ROM bootloader): nothing here writes it
static const char* const TI_INSTALL = "on the SLZB-06U the radio's firmware is set on the Zigbee radio (CC2652P) page";
#endif

const uint8_t* builtinImage(size_t* n, const char** version) {
  *n = EFR32_FW_SIZE;
  if (version) *version = EFR32_FW_VERSION;
  return EFR32_FW;
}

bool install(uint8_t* data, size_t n, String& err) { return installFrom(data, n, data ? "upload" : "builtin", err); }

bool installFrom(uint8_t* data, size_t n, const char* source, String& err) {
  ensureMutex();
#if GW_RADIO_TI
  (void)n; (void)source;
  err = TI_INSTALL;
  if (data) bigFree(data);
  return false;
#endif
  const uint8_t* img = data ? data : EFR32_FW;
  size_t len = data ? n : EFR32_FW_SIZE;
  efr::GblInfo gi;
  const char* why = efr::gblCheck(img, len, &gi);
  if (why) { err = why; if (data) bigFree(data); return false; }
  Lock l;
  if (!g_run) { err = "switch the EFR32 radio module on first"; if (data) bigFree(data); return false; }
  if (g_imgPending || efrSt().state == S_FLASHING) { err = "an install is already running"; if (data) bigFree(data); return false; }
  g_img = data;
  g_imgN = len;
  g_imgBuiltin = data == nullptr;
  g_imgSource = source ? source : (data ? "upload" : "builtin");
  g_imgPending = true;
  return true;
}

void setMode(int m) {
#if GW_RADIO_TI
  // the CC2652P's other modes are the tiradio module's; (1.10.0) its router is the client's while its console answers
  m = tiradio::handedMode() == ti::MODE_ROUTER ? (int)efr::MODE_ZIGBEE_ROUTER : (int)efr::MODE_ZIGMON;
#endif
  if (m < 0 || m >= efr::MODE_COUNT) return;
  ensureMutex();
  Lock l;
  if (g_mode == m && efrSt().mode == (uint8_t)m) return;
  g_mode = m;
  efrSt().mode = (uint8_t)m;
  if (g_run) g_redetect = true;   // looked at again in this mode (nothing is written)
}

int mode() { return g_mode; }

bool switchMode(int m, uint8_t* data, size_t n, const char* source, String& err) {
  ensureMutex();
#if GW_RADIO_TI
  (void)m; (void)n; (void)source;
  err = TI_INSTALL;
  if (data) bigFree(data);
  return false;
#endif
  if (m < 0 || m >= efr::MODE_COUNT) { err = "an unknown radio mode"; if (data) bigFree(data); return false; }
  if (m != efr::MODE_ZIGMON && !data) {
    err = "this mode needs its image (fetched from its pin, or uploaded): none is built into the gateway";
    return false;
  }
  const uint8_t* img = data ? data : EFR32_FW;
  size_t len = data ? n : EFR32_FW_SIZE;
  efr::GblInfo gi;
  const char* why = efr::gblCheck(img, len, &gi);
  if (!why) why = efr::imageForMode(m, gi.kind, true);
  if (why) { err = why; if (data) bigFree(data); return false; }
  if (!installFrom(data, n, source, err)) return false;   // freed there when refused
  Lock l;
  g_imgMode = m;
  return true;
}

bool resetRadio(String& err) {
  ensureMutex();
  Lock l;
  if (!g_run) { err = "the EFR32 radio module is off"; return false; }
  if (efrSt().state == S_FLASHING || g_imgPending) { err = "an install is running"; return false; }
  g_resetReq = true;
  return true;
}

bool routerRequest(int job, const char* line, String& err) {
  ensureMutex();
  Lock l;
  if (!g_run) { err = "the EFR32 radio module is off"; return false; }
  if (g_mode != efr::MODE_ZIGBEE_ROUTER || efrSt().state != S_ROUTER) {
    err = GW_RADIO_TI ? "the CC2652P runs no router with a console (ZIGMon's Z-Stack router build has one: install it under Images from GitHub)"
                      : "the EFR32 does not run the Zigbee router";
    return false;
  }
  RouterState* r = routerState();
  if (!r) { err = "no memory"; return false; }
  if (!r->cli && job != RT_CONSOLE && job != RT_LISTEN && !(GW_RADIO_TI && job == RT_REFRESH)) {
    err = GW_RADIO_TI ? "the router's console does not answer: Refresh asks it again" : "the router's console does not answer: Check again (it restarts the radio)";
    return false;
  }
  if (job == RT_REFRESH && (r->busy || r->job || (g_rtLastMs && (uint32_t)millis() - g_rtLastMs < RT_REFRESH_MIN_MS))) return true;
  if (r->busy || r->job) { err = "the router is still busy with the last request"; return false; }
  if (job == RT_CONSOLE) {
    const char* why = efr::consoleLineProblem(line);
    if (why) { err = String("line: ") + why; return false; }
    copyStr(r->line, sizeof r->line, line);
  } else if (job == RT_LISTEN) {
    copyStr(r->line, sizeof r->line, line && !strcmp(line, "reset") ? "reset" : "");
  } else if (job < RT_REFRESH || job > RT_IDENTIFY) {
    err = "an unknown router request";
    return false;
  }
  r->job = (uint8_t)job;
  return true;
}

void routerJson(JsonObject o) {
  ensureMutex();
  Lock l;
  RouterState* r = g_rt;
  bool here = g_mode == efr::MODE_ZIGBEE_ROUTER && efrSt().state == S_ROUTER;
  o["running"] = here;
  o["console"] = here && r && r->cli;   // false: assumed running (no answer on the UART)
  o["busy"] = r && (r->busy || r->job);
  if (!r) return;
  const efr::RtInfo& i = r->info;
  if (here && i.have) {
    JsonObject n = o["network"].to<JsonObject>();
    n["state"] = efr::netStateName(i.netState);
    if (i.eui[0]) n["eui64"] = i.eui;
    char h[8];
    bool joined = i.netState == 2 || i.netState == 3;
    if (joined) {
      snprintf(h, sizeof h, "0x%04X", i.nodeId);
      n["node_id"] = h;
      snprintf(h, sizeof h, "0x%04X", i.panId);
      n["pan_id"] = h;
      if (i.xpan[0]) n["ext_pan_id"] = i.xpan;
      if (i.channel >= 0) n["channel"] = i.channel;
      if (i.haveParent && i.parentId != 0xFFFF) {
        snprintf(h, sizeof h, "0x%04X", i.parentId);
        n["parent_id"] = h;
        if (i.parentRssi != efr::RT_RSSI_UNKNOWN) n["parent_rssi"] = i.parentRssi;
      }
    }
    if (i.power >= -128 && i.channel >= 0) n["tx_power"] = i.power;
    if (i.stack[0]) n["stack"] = i.stack;
    if (i.nodeType >= 0) n["node_type"] = i.nodeType;
    if (i.mfg[0]) n["manufacturer"] = i.mfg;
  } else {
    o["network"] = nullptr;
  }
  if (here && r->nChild >= 0) {
    JsonObject c = o["children"].to<JsonObject>();
    c["used"] = r->childUsed >= 0 ? r->childUsed : r->nChild;
    if (r->childSize >= 0) c["size"] = r->childSize;
    JsonArray a = c["list"].to<JsonArray>();
    char h[8];
    for (int k = 0; k < r->nChild; k++) {
      JsonObject e = a.add<JsonObject>();
      e["eui64"] = r->child[k].eui;
      snprintf(h, sizeof h, "0x%04X", r->child[k].id);
      e["node_id"] = h;
      e["type"] = r->child[k].type;
      char nm[zbnames::NAME_LEN];
      if (zbnames::nameOf(r->child[k].eui, nm, sizeof nm)) e["name"] = nm;   // (1.3.5) ZIGMon's name for it
    }
  }
  if (here && r->nNeigh >= 0) {
    JsonObject c = o["neighbors"].to<JsonObject>();
    c["used"] = r->neighUsed >= 0 ? r->neighUsed : r->nNeigh;
    if (r->neighSize >= 0) c["size"] = r->neighSize;
    JsonArray a = c["list"].to<JsonArray>();
    char h[8];
    for (int k = 0; k < r->nNeigh; k++) {
      JsonObject e = a.add<JsonObject>();
      snprintf(h, sizeof h, "0x%04X", r->neigh[k].id);
      e["node_id"] = h;
      e["eui64"] = r->neigh[k].eui;
      char nm[zbnames::NAME_LEN];
      if (zbnames::nameOf(r->neigh[k].eui, nm, sizeof nm)) e["name"] = nm;   // (1.3.5) ZIGMon's name for it
      e["lqi"] = r->neigh[k].lqi;
      e["in_cost"] = r->neigh[k].inCost;
      e["out_cost"] = r->neigh[k].outCost;
      if (r->neigh[k].age != efr::RT_AGE_UNKNOWN) e["age"] = r->neigh[k].age;
    }
  }
  if (here && r->nCnt > 0) {
    JsonArray a = o["counters"].to<JsonArray>();
    for (int k = 0; k < r->nCnt; k++) {
      JsonObject e = a.add<JsonObject>();
      e["name"] = r->cnt[k].name;
      e["value"] = r->cnt[k].value;
    }
  }
  if (r->refreshedMono) {
    o["refreshed_at"] = r->refreshedAt;
    o["refreshed_ago"] = monoS() - r->refreshedMono;
  }
  if (r->action[0]) {
    JsonObject a = o["last_action"].to<JsonObject>();
    a["action"] = r->action;
    a["ok"] = r->actionOk;
    a["msg"] = r->actionMsg;
    a["at"] = r->actionAt;
  }
  if (r->consoleLine[0]) {
    JsonObject c = o["console_last"].to<JsonObject>();
    c["line"] = r->consoleLine;
    c["answer"] = r->console;
    c["at"] = r->consoleAt;
  }
  if (r->haveRaw) {
    JsonObject w = o["raw_last"].to<JsonObject>();
    w["bytes"] = r->rawTotal;
    w["shown"] = r->rawTotal < efr::RT_RAW_MAX ? r->rawTotal : (uint32_t)efr::RT_RAW_MAX;
    w["reset"] = r->rawReset;
    w["ms"] = r->rawMs;
    w["hex"] = r->rawHex;
    w["text"] = r->rawText;
    w["at"] = r->rawAt;
    // (1.3.1) the lines' levels: what a silent UART means
    JsonObject ln = w["lines"].to<JsonObject>();
    ln["efr_tx_before"] = efr::lineLevelName((efr::LineLevel)r->rawTxBefore);
    ln["efr_tx_after"] = efr::lineLevelName((efr::LineLevel)r->rawTxAfter);
    auto lv = [](int8_t v) { return v < 0 ? "no pin" : v ? "high" : "low"; };
    ln["reset_before"] = lv(r->rawRstBefore);
    ln["reset_after"] = lv(r->rawRstAfter);
    ln["boot_after"] = lv(r->rawBootAfter);
    const char* hint = efr::silentLineHint(r->rawTotal, (efr::LineLevel)r->rawTxAfter, r->rawRstAfter);
    if (hint) w["hint"] = hint;
    // (1.3.2) the ESP32's other lines, released during the same listen: their levels, changes, bytes decoded there
    if (r->haveWatch) {
      JsonObject wa = w["watch"].to<JsonObject>();
      for (int k = 0; k < efr::WATCH_COUNT; k++) {
        const efr::LineWatch& x = r->rawWatch[k];
        if (x.gpio < 0) continue;
        JsonObject e = wa[efr::watchRoleKey(k)].to<JsonObject>();
        e["gpio"] = x.gpio;
        e["name"] = efr::watchRoleName(k);
        e["before"] = efr::lineLevelName((efr::LineLevel)x.before);
        e["after"] = efr::lineLevelName((efr::LineLevel)x.after);
        e["edges"] = x.edges;
        e["decoded"] = x.tried;
        e["bytes"] = x.bytes;
      }
      w["baud"] = r->rawBaud;
      char wh[600];
      if (efr::lineWatchHint(r->rawWatch, efr::WATCH_COUNT, r->rawTotal, r->rawBaud, wh, sizeof wh)) w["watch_hint"] = wh;
    }
  }
  JsonArray ev = o["events"].to<JsonArray>();
  for (int k = 0; k < r->evCount; k++) ev.add(r->events[(r->evHead + 8 - r->evCount + k) % 8]);
  o["confirm_leave"] = efr::RT_CONFIRM_LEAVE;
  if (r->mem.have) {   // (1.10.4) ZIGMon's TI router build: its memory (the System page)
    JsonObject m = o["memory"].to<JsonObject>();
    m["heap_total"] = r->mem.heapTotal;
    m["heap_free"] = r->mem.heapFree;
    m["heap_largest"] = r->mem.heapLargest;
    m["stack_size"] = r->mem.stackSize;
    m["stack_used"] = r->mem.stackUsed;
    if (r->mem.ramKb) m["ram_kb"] = r->mem.ramKb;
    if (r->mem.flashKb) m["flash_kb"] = r->mem.flashKb;
  }
}

void runningVersion(char* out, size_t cap) {
  ensureMutex();
  Lock l;
  if (efrSt().firmware == efr::FW_ZIGMON && efrSt().haveInfo) efr::versionText3(efrSt().info.ver, out, cap);
  else if (cap) out[0] = 0;
}

uint16_t caps() {
  ensureMutex();
  Lock l;
  return efrSt().state == S_READY && efrSt().haveInfo ? efrSt().info.caps : 0;
}

size_t zbRead(uint32_t* cursor, efr::Zb* out, size_t max, uint32_t* lost) {
  ensureMutex();
  Lock l;
  return zbRing().read(cursor, out, max, lost);
}
size_t extRead(uint32_t* cursor, efr::AdvExt* out, size_t max, uint32_t* lost) {
  ensureMutex();
  Lock l;
  return extRing().read(cursor, out, max, lost);
}
size_t rangeRead(uint32_t* cursor, efr::RangeEv* out, size_t max, uint32_t* lost) {
  ensureMutex();
  Lock l;
  return rangeRing().read(cursor, out, max, lost);
}

bool range(uint8_t mode, uint8_t ch, uint16_t count, uint16_t intervalMs, const uint8_t id[4], const uint8_t peer[4],
           String& err) {
  ensureMutex();
  Lock l;
  if (efrSt().state != S_READY) { err = "ZIGMon radio is not running"; return false; }
  if (!efrSt().haveInfo || !(efrSt().info.caps & efr::CAP_RANGE)) { err = "this ZIGMon radio has no range test: install 1.1.0 or newer"; return false; }
  g_rangeReq.pending = true;
  g_rangeReq.mode = mode;
  g_rangeReq.ch = ch;
  g_rangeReq.count = count;
  g_rangeReq.iv = intervalMs;
  memcpy(g_rangeReq.id, id, 4);
  memcpy(g_rangeReq.peer, peer, 4);
  return true;
}

bool beaconRequest(uint8_t ch, String& err) {
  ensureMutex();
  Lock l;
  if (ch < 11 || ch > 26) { err = "channel 11 to 26"; return false; }
  if (efrSt().state != S_READY) { err = "ZIGMon radio is not running"; return false; }
  if (!efrSt().haveInfo || !(efrSt().info.caps & efr::CAP_BEACON_REQ)) { err = "this ZIGMon radio cannot ask: install 1.1.4 or newer"; return false; }
  g_beaconCh = ch;
  return true;
}

void zigbeeBusy(uint8_t out[16]) {
  ensureMutex();
  Lock l;
  for (uint8_t ch = 11; ch <= 26; ch++) out[ch - 11] = efrSpec().zigbeeBusy(ch);
}

bool linkTest(uint16_t n, String& err) {
  ensureMutex();
  Lock l;
  if (efrSt().state != S_READY) { err = "ZIGMon radio is not running"; return false; }
  if (efrSt().pingRunning || efrSt().selfTestRunning) { err = "a test is already running"; return false; }
  g_pingN = n < 1 ? 1 : n > 500 ? 500 : n;
  efrSt().pingRunning = true;
  efrSt().ping = efr::PingStats();
  return true;
}

bool radioSelfTest(String& err) {
  ensureMutex();
  Lock l;
  if (efrSt().state != S_READY) { err = "ZIGMon radio is not running"; return false; }
  if (efrSt().pingRunning || efrSt().selfTestRunning) { err = "a test is already running"; return false; }
  g_selfTestReq = true;
  efrSt().selfTestRunning = true;
  return true;
}

void spectrumJson(JsonObject o, bool waterfall) {
  ensureMutex();
  Lock l;
  const efr::Spectrum& s = efrSpec();
  o["start_mhz"] = 2400;
  o["step_mhz"] = 1;
  o["sweeps"] = s.sweeps();
  o["at"] = s.lastS();
  JsonArray lv = o["level"].to<JsonArray>(), pk = o["peak"].to<JsonArray>(), nw = o["now"].to<JsonArray>();
  for (uint8_t b = 0; b < efr::Spectrum::BINS; b++) {
    lv.add(s.level(b));
    pk.add(s.peak(b));
    nw.add(s.now(b));
  }
  JsonArray z = o["zigbee"].to<JsonArray>();
  for (uint8_t ch = 11; ch <= 26; ch++) z.add(s.zigbee(ch));
  JsonArray wf = o["wifi"].to<JsonArray>();
  for (uint8_t ch = 1; ch <= 13; ch++) wf.add(s.wifi(ch));
  if (s.hasBusy()) {   // (1.5.0) how busy, %
    JsonArray bz = o["busy"].to<JsonArray>();
    for (uint8_t b = 0; b < efr::Spectrum::BINS; b++) { uint8_t v = s.busy(b); if (v == efr::Spectrum::NO_BUSY) bz.add(nullptr); else bz.add(v); }
    JsonArray zb = o["zigbee_busy"].to<JsonArray>();
    for (uint8_t ch = 11; ch <= 26; ch++) { uint8_t v = s.zigbeeBusy(ch); if (v == efr::Spectrum::NO_BUSY) zb.add(nullptr); else zb.add(v); }
    JsonArray wb = o["wifi_busy"].to<JsonArray>();
    for (uint8_t ch = 1; ch <= 13; ch++) { uint8_t v = s.wifiBusy(ch); if (v == efr::Spectrum::NO_BUSY) wb.add(nullptr); else wb.add(v); }
  }
  o["best_zigbee"] = s.bestZigbee();
  o["best_wifi"] = s.bestWifi();
  o["floor"] = efr::Spectrum::FLOOR;
  if (waterfall) {
    JsonArray rows = o["waterfall"].to<JsonArray>();
    for (uint8_t r = 0; r < s.rows(); r++) {
      // a row as 84 two-digit hex bytes of (dBm + 128): compact for the page
      char line[efr::Spectrum::BINS * 2 + 1];
      for (uint8_t b = 0; b < efr::Spectrum::BINS; b++) snprintf(line + 2 * b, 3, "%02x", (uint8_t)(s.cell(r, b) + 128));
      rows.add(line);
    }
  }
}

void zigbeeNoise(int8_t out[16]) {
  ensureMutex();
  Lock l;
  for (uint8_t ch = 11; ch <= 26; ch++) out[ch - 11] = efrSpec().zigbee(ch);
}

bool quietFloor(int8_t* dbm, uint32_t* sweeps) {
  ensureMutex();
  Lock l;
  const efr::Spectrum& s = efrSpec();
  *sweeps = s.sweeps();
  *dbm = s.quietFloor();
  return *sweeps != 0;
}

bool bleTxReady() {
  ensureMutex();
  Lock l;
  return efrSt().state == S_READY && efrSt().haveInfo && (efrSt().info.caps & efr::CAP_BLE_TX);
}

bool bleAdvertise(uint8_t slot, const uint8_t* adv, uint8_t n, uint16_t intervalMs, uint16_t count, bool randomAddr,
                  const uint8_t mac[6]) {
  if (slot >= efr::ADV_SLOTS || n > efr::MAX_ADV_DATA) return false;
  ensureMutex();
  Lock l;
  if (efrSt().state != S_READY || g_advn >= 4) return false;
  AdvReq& r = g_advq[g_advn++];
  memset(&r, 0, sizeof r);
  r.a.slot = slot;
  r.a.chmask = 7;
  r.a.intervalMs = intervalMs;
  r.a.count = count;
  r.a.addrType = randomAddr ? 1 : 0;
  memcpy(r.a.mac, mac, 6);
  r.a.pdu = 2;   // ADV_NONCONN_IND
  r.a.n = n;
  memcpy(r.a.data, adv, n);
  return true;
}

bool bleAdvStop(uint8_t slot) {
  ensureMutex();
  Lock l;
  if (efrSt().state != S_READY || g_advn >= 4) return false;
  AdvReq& r = g_advq[g_advn++];
  memset(&r, 0, sizeof r);
  r.stop = true;
  r.a.slot = slot;
  return true;
}

lr::GfskLink* gfskLink() { return &g_link; }

void cliRun(Print& p, int argc, char** argv) {
  const char* sub = argc >= 2 ? argv[1] : "";
  if (!strcmp(sub, "check")) { redetect(); p.println("checking: `efr32` shows the result in a few seconds"); return; }
  if (!strcmp(sub, "ping")) {
    String err;
    int n = argc >= 3 ? atoi(argv[2]) : 50;
    if (linkTest((uint16_t)(n > 0 ? n : 50), err)) p.printf("pinging the EFR32 %d times: `efr32` shows the round trips\n", n > 0 ? n : 50);
    else p.println(err);
    return;
  }
  if (!strcmp(sub, "selftest")) {
    String err;
    if (radioSelfTest(err)) p.println("the radio self-test runs (1 s RX on 2440 MHz, one advertisement): `efr32` shows it");
    else p.println(err);
    return;
  }
  if (!strcmp(sub, "reset")) {   // (radio modes) the RESET line pulsed
    String err;
    if (resetRadio(err)) p.println("resetting the radio (RESET pulsed); a bridge's client stays connected");
    else p.println(err);
    return;
  }
  if (!strcmp(sub, "bootloader")) { readBootloader(); p.println("reading the bootloader's version, then booting the application again"); return; }
  if (!strcmp(sub, "install") && argc == 3 && !strcmp(argv[2], "zigmon")) {
    String err;
    if (install(nullptr, 0, err)) p.printf("installing ZIGMon radio %s (%u bytes): `efr32` shows the progress\n", EFR32_FW_VERSION, (unsigned)EFR32_FW_SIZE);
    else p.println(err);
    return;
  }
  if (argc >= 2) {
    p.println("efr32 | efr32 check | efr32 bootloader | efr32 install zigmon | efr32 ping [n] | efr32 selftest | efr32 reset");
    p.println("  (a Zigbee .gbl is installed from the web UI's EFR32 radio page)");
    return;
  }
  Status s = status();
  p.printf("EFR32     %s: %s\n", stateName(s.state), s.note);
  p.printf("firmware  %s%s%s\n", efr::firmwareLabel(s.firmware), s.bootloader[0] ? ", Gecko bootloader " : "", s.bootloader);
  p.printf("mode      %s: %s%s%s\n", efr::modeInfo(s.mode).label, efr::modeStateName(s.modeState), s.detail[0] ? " - " : "", s.detail);
  if (s.state == S_BRIDGE) {
    efr::BridgeStats b = efr32bridge::stats();
    efr32bridge::Config c = efr32bridge::config();
    char ip[16] = "-";
    if (b.clientIp) efr::ip4Text(b.clientIp, ip, sizeof ip);
    p.printf("bridge    TCP %u %s, client %s; %lu bytes to it, %lu to the radio, %lu overflow, %lu refused, %lu handovers%s\n",
             (unsigned)(s.mode == efr::MODE_THREAD_RCP ? c.portThread : c.portZigbee), efr32bridge::listening() ? "listening" : "NOT listening", ip,
             (unsigned long)b.toClient, (unsigned long)b.toRadio, (unsigned long)b.overflow, (unsigned long)b.refused,
             (unsigned long)b.handovers, c.allow[0] ? "" : " (the allow-list is empty: nobody is let in)");
  }
  if (s.haveInfo) {
    const efr::Info& i = s.info;
    char pn[4][6];
    for (int k = 0; k < 4; k++) efr::pinName(i.pins[k], pn[k]);
    char tx[16];
    if (efr::txKnown(i.txDdbm)) snprintf(tx, sizeof tx, "%.1f dBm", i.txDdbm / 10.0);
    else snprintf(tx, sizeof tx, "not set");
    p.printf("ZIGMon    radio %u.%u.%u, up %lu s, %.1f C, TX %s\n", i.ver[0], i.ver[1], i.ver[2], (unsigned long)i.uptimeS,
             i.tempC10 == 0x7FFF ? 0.0 : i.tempC10 / 10.0, tx);
    p.printf("pins      RX %s TX %s RTS %s CTS %s (the EFR32's, found by discovery)\n", pn[0], pn[1], pn[2], pn[3]);
    p.printf("counters  adverts %lu, GFSK %lu, sent %lu, dropped %lu (EFR32), lost %lu, sweeps %lu\n", (unsigned long)i.rxAdv,
             (unsigned long)i.rxGfsk, (unsigned long)i.tx, (unsigned long)i.dropped, (unsigned long)s.lost, (unsigned long)s.sweeps);
    if (i.hasExt) {
      p.printf("radio     RAIL %s, cal %u, PA %u, power %u, RF path %u (%u), RX start %u, state %s, HFXO %s%s, %u MHz\n",
               i.railInit ? "FAILED" : "up", i.calStatus, i.paStatus, i.powerStatus, i.rfPath, i.antStatus, i.rxStatus,
               efr::radioStateName(i.radioState), (i.hfxo & 1) ? "ready" : "NOT ready", (i.hfxo & 2) ? " (system clock)" : "", i.cpuMhz);
      p.printf("receive   %lu starts, %lu packets, %lu CRC failed, %lu lost, %lu filtered, %lu duplicates, %lu not adverts, "
               "%lu RSSI samples, %lu RAIL events\n", (unsigned long)i.rxStarts, (unsigned long)i.rxPackets, (unsigned long)i.rxCrc,
               (unsigned long)i.rxLost, (unsigned long)i.filtered, (unsigned long)i.dupes, (unsigned long)i.notAdv,
               (unsigned long)i.rssiValid, (unsigned long)i.railEvents);
      if (i.railInit) p.printf("          set-up stopped at step %u %s\n", i.railInit, efr::railStep(i.railInit));
      if (i.lastError) {
        char e[80];
        efr::railErrorText(i.lastError, e, sizeof e);
        p.printf("          last RAIL error: %s\n", e);
      }
    }
  }
  p.printf("link      %lu requests, %lu unanswered; at the start %lu, %lu unanswered (not losses)\n", (unsigned long)s.requests,
           (unsigned long)s.timeouts, (unsigned long)s.bootRequests, (unsigned long)s.bootTimeouts);
  if (s.ping.sent)
    p.printf("ping      %lu of %lu answered (%lu retried), round trip %lu / %lu / %lu us%s\n", (unsigned long)s.ping.answered,
             (unsigned long)s.ping.sent, (unsigned long)s.ping.retried, (unsigned long)s.ping.minUs, (unsigned long)s.ping.avgUs(),
             (unsigned long)s.ping.maxUs, s.pingRunning ? " (running)" : "");
  if (s.haveSelfTest)
    p.printf("selftest  RX %u (%s): %u valid RSSI, %d..%d dBm (avg %d); TX %u, %s in %u ms; %lu RAIL events%s%s\n", s.selfTest.rxStatus,
             efr::radioStateName(s.selfTest.radioState), s.selfTest.valid, s.selfTest.rssiMin, s.selfTest.rssiMax, s.selfTest.rssiAvg,
             s.selfTest.txStatus, s.selfTest.txDone == 1 ? "sent" : s.selfTest.txDone == 2 ? "failed" : "no TX done", s.selfTest.txMs,
             (unsigned long)s.selfTest.railEvents, s.selfTestVerdict[0] ? ": " : "", s.selfTestVerdict);
  else if (s.selfTestAt)
    p.printf("selftest  %s\n", s.selfTestVerdict);
  if (s.state == S_FLASHING) p.printf("install   %lu / %lu bytes\n", (unsigned long)s.flashSent, (unsigned long)s.flashTotal);
  else if (s.flashAt) p.printf("install   %s: %s\n", s.flashOk ? "done" : "FAILED", s.flashResult);
}

}  // namespace efr32
}  // namespace gw

#endif  // GW_WITH_EFR32
