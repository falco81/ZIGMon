// ZIGMon ESP32 Gateway - the EFR32 as a second radio (see core_efr32.h, PROTOCOL.md 14).
#include "core_efr32.h"

#if GW_WITH_EFR32

#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "core_blescan.h"
#include "core_board_hw.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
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

Status g_st;
Want g_want;
uint32_t g_wantGen = 0;
volatile bool g_run = false;
TaskHandle_t g_task = nullptr;
bool g_redetect = false, g_readBl = false;
uint8_t* g_img = nullptr;               // an install waiting (nullptr + g_imgBuiltin: the built-in one)
size_t g_imgN = 0;
bool g_imgBuiltin = false, g_imgPending = false;
efr::Spectrum g_spec;

// the Light remotes module's GFSK
lr::GfskCfg g_lcfg = {};
uint8_t g_lch = 0;
bool g_listen = false;
uint32_t g_listenGen = 0;
struct Tx { lr::GfskCfg c; uint8_t ch[efr::MAX_GFSK_CH], nch, n; uint8_t d[efr::MAX_GFSK_LEN]; uint16_t repeats; };
Tx g_txq[TXQ];
uint8_t g_txn = 0;
struct Rx { uint8_t ch, n; int8_t rssi; uint8_t d[efr::MAX_GFSK_LEN]; };
Rx g_rxq[RXQ];
uint8_t g_rxHead = 0, g_rxTail = 0;
// BLE advertising requests
struct AdvReq { bool stop; efr::BleAdv a; };
AdvReq g_advq[4];
uint8_t g_advn = 0;

void note(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void note(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  Lock l;
  vsnprintf(g_st.note, sizeof g_st.note, fmt, ap);
  va_end(ap);
}

void setState(State s) {
  Lock l;
  g_st.state = s;
}

// ---- pins and the UART (the task only) -------------------------------------------------------------
bool g_uartOpen = false;

void uartClose() {
  if (g_uartOpen) uart_driver_delete(PORT);
  g_uartOpen = false;
}

bool uartOpen(uint32_t baud) {
  const Wiring& w = wiring();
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
  if (uart_param_config(PORT, &c) != ESP_OK || uart_set_pin(PORT, w.tx, w.rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
    uartClose();
    return false;
  }
  // our RTS, driven by hand: low = "send" (SMLIGHT's NCP has flow control; ours ignores it until asked)
  if (w.rts >= 0) { pinMode((uint8_t)w.rts, OUTPUT); digitalWrite((uint8_t)w.rts, LOW); }
  if (w.cts >= 0) pinMode((uint8_t)w.cts, INPUT);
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

// BOOT high (the application) or low (the bootloader), then a RESET pulse
void resetInto(bool bootloader) {
  const Wiring& w = wiring();
  if (w.boot >= 0) {
    pinMode((uint8_t)w.boot, OUTPUT);
    digitalWrite((uint8_t)w.boot, bootloader ? LOW : HIGH);
  }
  holdReset();
  delay(20);
  if (w.rst >= 0) pinMode((uint8_t)w.rst, INPUT);   // released: its pull-up lets it run
  g_st.resets++;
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
  for (int i = 0; i < 4; i++) g_st.drovePins[i] = drive[i];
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

// A request and its answer's payload (ans): the status, or -1 when nothing answered (after RETRIES).
int call(uint8_t type, const uint8_t* p, size_t n, efr::Frame* ans) {
  uint8_t w[efr::MAX_WIRE];
  uint8_t seq = g_seq++;
  size_t m = efr::frameBuild(type, seq, p, n, w, sizeof w);
  if (!m) return efr::ST_BAD_LEN;
  {
    Lock l;
    g_st.requests++;
  }
  for (uint8_t attempt = 0; attempt < efr::RETRIES; attempt++) {
    uartWrite(w, m);
    uint32_t t0 = (uint32_t)millis();
    while ((uint32_t)millis() - t0 < efr::TIMEOUT_MS) {
      uint8_t buf[256];
      int k = uartRead(buf, sizeof buf, 5);
      efr::Frame f;
      for (int i = 0; i < k; i++) {
        if (!g_dec.feed(buf[i], f)) continue;
        if (efr::isEvent(f.type)) { dispatch(f); continue; }
        if (f.type == efr::answerOf(type) && f.seq == seq) {
          if (ans) *ans = f;
          // the rest of what was read: more frames
          for (int j = i + 1; j < k; j++)
            if (g_dec.feed(buf[j], f) && efr::isEvent(f.type)) dispatch(f);
          return f.len ? (int)f.payload[0] : (int)efr::ST_BAD_LEN;
        }
      }
    }
  }
  Lock l;
  g_st.timeouts++;
  return -1;
}

void dispatch(const efr::Frame& f) {
  if (g_haveEvSeq && f.type != efr::EV_BOOT) {
    uint8_t lost = efr::lostBetween(g_evSeq, f.seq);
    if (lost) { Lock l; g_st.lost += lost; }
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
      g_st.advs++;
      return;
    }
    case efr::EV_GFSK: {
      efr::Gfsk g;
      if (!efr::parseGfsk(f.payload, f.len, &g)) return;
      Lock l;
      g_st.gfsk++;
      uint8_t next = (uint8_t)((g_rxHead + 1) % RXQ);
      if (next == g_rxTail) g_rxTail = (uint8_t)((g_rxTail + 1) % RXQ);   // full: the oldest goes
      Rx& r = g_rxq[g_rxHead];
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
        g_spec.add(*e, nowUnix());
        g_st.sweeps++;
      }
      free(e);
      return;
    }
    case efr::EV_BOOT: {
      efr::Boot b;
      if (efr::parseBoot(f.payload, f.len, &b)) {
        Lock l;
        memcpy(g_st.pins, b.pins, 4);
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
  n = efr::buildBleScan(s, p, sizeof p);
  if ((st = call(efr::BLE_SCAN, p, n, nullptr)) != efr::ST_OK) bad = st;
  n = efr::buildEnergy(w.spectrum, 0, efr::CH_MAX, w.sweepStep ? w.sweepStep : 1, w.sweepDwellUs, w.sweepPeriodMs, p, sizeof p);
  if ((st = call(efr::ENERGY, p, n, nullptr)) != efr::ST_OK) bad = st;
  if (bad < 0) return -1;
  g_appliedGen = gen;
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
    t = g_txq[0];
    memmove(g_txq, g_txq + 1, sizeof(Tx) * (g_txn - 1));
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
  Lock l;
  g_st.info = i;
  g_st.haveInfo = true;
  memcpy(g_st.pins, i.pins, 4);
  g_st.badFrames = g_dec.bad();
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

void doBoot() {
  setState(S_STARTING);
  note("starting: reset, pin discovery, looking for ZIGMon radio");
  g_haveCfg = false;
  g_haveEvSeq = false;
  g_dec.reset();
  resetInto(false);
  delay(15);
  discovery();
  if (!uartOpen(efr::BAUD)) { note("the UART did not start"); setState(S_NO_ANSWER); return; }
  delay(10);
  if (pingOurs(1500)) {
    {
      Lock l;
      g_st.firmware = efr::FW_ZIGMON;
    }
    fetchInfo();
    g_appliedGen = g_appliedListen = 0xFFFFFFFF;
    setState(S_READY);
    note("ZIGMon radio %u.%u.%u answers", g_st.info.ver[0], g_st.info.ver[1], g_st.info.ver[2]);
    LOGI(TAG, "ZIGMon radio %u.%u.%u is up", g_st.info.ver[0], g_st.info.ver[1], g_st.info.ver[2]);
    return;
  }
  // not ours: what then? SMLIGHT's Zigbee firmware (EZSP over ASH) at 115200; an RCP (HDLC); the bootloader
  uartOpen(BOOT_BAUD);
  uint8_t* rx = (uint8_t*)malloc(1024);
  efr::Firmware fw = efr::FW_NONE;
  if (rx) {
    size_t n = listen115(efr::ASH_RST, sizeof efr::ASH_RST, rx, 1024, 1200);
    fw = efr::classify115k(rx, n);
    if (fw == efr::FW_NONE || fw == efr::FW_OTHER) {
      n = listen115((const uint8_t*)"\r\n", 2, rx, 1024, 600);
      if (n) fw = efr::classify115k(rx, n);
    }
    free(rx);
  }
  {
    Lock l;
    g_st.firmware = fw;
    g_st.haveInfo = false;
  }
  uartClose();
  if (fw == efr::FW_BOOTLOADER) {
    setState(S_BOOTLOADER);
    note("only the Gecko bootloader runs: install a firmware");
  } else if (fw == efr::FW_NONE) {
    holdReset();
    setState(S_NO_ANSWER);
    note("nothing answers (held in reset)");
  } else {
    holdReset();   // quiet: it is no use to us running
    setState(S_FOREIGN);
    note("%s runs (held in reset): install ZIGMon radio to use it", efr::firmwareLabel(fw));
  }
  LOGI(TAG, "no ZIGMon radio: %s", efr::firmwareLabel(fw));
}

// The bootloader's menu; its version into g_st.bootloader. False when it does not answer.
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
      copyStr(g_st.bootloader, sizeof g_st.bootloader, b.version[0] ? b.version : "?");
    }
  }
  free(t);
  if (w.boot >= 0) digitalWrite((uint8_t)w.boot, HIGH);   // the next reset boots the application
  return ok;
}

void doInstall() {
  uint8_t* data;
  size_t n;
  bool builtin;
  {
    Lock l;
    data = g_img;
    n = g_imgN;
    builtin = g_imgBuiltin;
    g_img = nullptr;
    g_imgPending = false;
    g_st.state = S_FLASHING;
    g_st.flashTotal = (uint32_t)n;
    g_st.flashSent = 0;
    g_st.flashOk = false;
    g_st.flashResult[0] = 0;
  }
  const uint8_t* img = builtin ? EFR32_FW : data;
  efr::GblInfo gi;
  efr::gblCheck(img, n, &gi);
  {
    Lock l;
    g_st.flashKind = gi.kind;
  }
  auto finish = [&](bool ok, const char* msg) {
    if (data) bigFree(data);
    Lock l;
    g_st.flashOk = ok;
    copyStr(g_st.flashResult, sizeof g_st.flashResult, msg);
    g_st.flashAt = nowUnix();
    LOGI(TAG, "install: %s", msg);
  };
  note("installing: entering the bootloader");
  if (!enterBootloader()) {
    finish(false, "the Gecko bootloader did not answer (nothing was written)");
    doBoot();
    return;
  }
  note("installing over XMODEM (Gecko bootloader %s)", g_st.bootloader);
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
    g_st.flashSent = (uint32_t)x.sentBytes();
  }
  bool sent = x.state() == efr::Xmodem::DONE;
  // the bootloader says how it went
  uint32_t code = 0;
  efr::UploadResult res = efr::UP_NONE;
  if (sent) {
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
  }
  char msg[160];
  if (!sent) snprintf(msg, sizeof msg, "the transfer failed: %s", x.error());
  else if (res == efr::UP_ABORTED) snprintf(msg, sizeof msg, "the bootloader refused the image (error 0x%02lX)", (unsigned long)code);
  else snprintf(msg, sizeof msg, "%u KB written%s", (unsigned)(n / 1024), res == efr::UP_COMPLETE ? "" : " (no answer from the bootloader)");
  doBoot();
  bool ok = sent && res != efr::UP_ABORTED;
  if (ok && gi.kind == efr::GBL_ZIGMON && g_st.state != S_READY) {
    snprintf(msg, sizeof msg, "written, but ZIGMon radio does not answer (%s)", stateName(g_st.state));
    ok = false;
  }
  if (ok && gi.kind != efr::GBL_ZIGMON) snprintf(msg + strlen(msg), sizeof msg - strlen(msg), "; now: %s", efr::firmwareLabel(g_st.firmware));
  finish(ok, msg);
}

void serviceReady() {
  static uint32_t lastInfo = 0;
  static uint8_t fails = 0;
  readFrames(20);
  int r = 0;
  bool wantDirty, listenDirty;
  {
    Lock l;
    wantDirty = g_appliedGen != g_wantGen;
    listenDirty = g_appliedListen != g_listenGen;
  }
  if (wantDirty) r |= applyWant();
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
    bool inst, rd, bl;
    State s;
    {
      Lock l;
      inst = g_imgPending;
      rd = g_redetect;
      bl = g_readBl;
      g_redetect = g_readBl = false;
      s = g_st.state;
    }
    if (inst) doInstall();
    else if (bl) { enterBootloader(); doBoot(); }
    else if (rd) doBoot();
    else if (s == S_READY) serviceReady();
    else vTaskDelay(pdMS_TO_TICKS(100));
  }
  uartClose();
  holdReset();
  if (wiring().boot >= 0) pinMode((uint8_t)wiring().boot, INPUT);   // left alone again, as the board does
  board::radioApply();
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
  bool ready() override { ensureMutex(); Lock l; return g_st.state == S_READY; }
  const char* problem() override {
    ensureMutex();
    Lock l;
    if (!g_run) return "the EFR32 radio module (efr32radio) is off";
    if (g_st.state == S_READY) return "";
    if (g_st.state == S_FOREIGN) return "the EFR32 runs another firmware: install ZIGMon radio (EFR32 radio page)";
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
    if (g_txn >= TXQ || g_st.state != S_READY) return false;
    Tx& t = g_txq[g_txn++];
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
    const Rx& r = g_rxq[g_rxTail];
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
  return w;
}

Status status() {
  ensureMutex();
  Lock l;
  return g_st;
}

void start(const Want& w) {
  ensureMutex();
  if (!available() || g_run) { setWant(w); return; }
  // switched off a moment ago: the old task finishes first (an install it runs is never cut short)
  for (int i = 0; i < 300 && g_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
  if (g_task) { LOGW(TAG, "the previous EFR32 task still runs: switch it on again in a moment"); return; }
  {
    Lock l;
    g_want = w;
    g_wantGen++;
    g_st.state = S_STARTING;
    g_spec.clear();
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
  Lock l;
  g_readBl = true;
}

const uint8_t* builtinImage(size_t* n, const char** version) {
  *n = EFR32_FW_SIZE;
  if (version) *version = EFR32_FW_VERSION;
  return EFR32_FW;
}

bool install(uint8_t* data, size_t n, String& err) {
  ensureMutex();
  const uint8_t* img = data ? data : EFR32_FW;
  size_t len = data ? n : EFR32_FW_SIZE;
  efr::GblInfo gi;
  const char* why = efr::gblCheck(img, len, &gi);
  if (why) { err = why; if (data) bigFree(data); return false; }
  Lock l;
  if (!g_run) { err = "switch the EFR32 radio module on first"; if (data) bigFree(data); return false; }
  if (g_imgPending || g_st.state == S_FLASHING) { err = "an install is already running"; if (data) bigFree(data); return false; }
  g_img = data;
  g_imgN = len;
  g_imgBuiltin = data == nullptr;
  g_imgPending = true;
  return true;
}

void spectrumJson(JsonObject o, bool waterfall) {
  ensureMutex();
  Lock l;
  const efr::Spectrum& s = g_spec;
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
  for (uint8_t ch = 11; ch <= 26; ch++) out[ch - 11] = g_spec.zigbee(ch);
}

bool bleTxReady() {
  ensureMutex();
  Lock l;
  return g_st.state == S_READY && g_st.haveInfo && (g_st.info.caps & efr::CAP_BLE_TX);
}

bool bleAdvertise(uint8_t slot, const uint8_t* adv, uint8_t n, uint16_t intervalMs, uint16_t count, bool randomAddr,
                  const uint8_t mac[6]) {
  if (slot >= efr::ADV_SLOTS || n > efr::MAX_ADV_DATA) return false;
  ensureMutex();
  Lock l;
  if (g_st.state != S_READY || g_advn >= 4) return false;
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
  if (g_st.state != S_READY || g_advn >= 4) return false;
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
  if (!strcmp(sub, "bootloader")) { readBootloader(); p.println("reading the bootloader's version, then booting the application again"); return; }
  if (!strcmp(sub, "install") && argc == 3 && !strcmp(argv[2], "zigmon")) {
    String err;
    if (install(nullptr, 0, err)) p.printf("installing ZIGMon radio %s (%u bytes): `efr32` shows the progress\n", EFR32_FW_VERSION, (unsigned)EFR32_FW_SIZE);
    else p.println(err);
    return;
  }
  if (argc >= 2) {
    p.println("efr32 | efr32 check | efr32 bootloader | efr32 install zigmon");
    p.println("  (a Zigbee .gbl is installed from the web UI's EFR32 radio page)");
    return;
  }
  Status s = status();
  p.printf("EFR32     %s: %s\n", stateName(s.state), s.note);
  p.printf("firmware  %s%s%s\n", efr::firmwareLabel(s.firmware), s.bootloader[0] ? ", Gecko bootloader " : "", s.bootloader);
  if (s.haveInfo) {
    const efr::Info& i = s.info;
    char pn[4][6];
    for (int k = 0; k < 4; k++) efr::pinName(i.pins[k], pn[k]);
    p.printf("ZIGMon    radio %u.%u.%u, up %lu s, %.1f C, TX %.1f dBm\n", i.ver[0], i.ver[1], i.ver[2], (unsigned long)i.uptimeS,
             i.tempC10 == 0x7FFF ? 0.0 : i.tempC10 / 10.0, i.txDdbm / 10.0);
    p.printf("pins      RX %s TX %s RTS %s CTS %s (the EFR32's, found by discovery)\n", pn[0], pn[1], pn[2], pn[3]);
    p.printf("counters  adverts %lu, GFSK %lu, sent %lu, dropped %lu (EFR32), lost %lu, sweeps %lu\n", (unsigned long)i.rxAdv,
             (unsigned long)i.rxGfsk, (unsigned long)i.tx, (unsigned long)i.dropped, (unsigned long)s.lost, (unsigned long)s.sweeps);
  }
  if (s.state == S_FLASHING) p.printf("install   %lu / %lu bytes\n", (unsigned long)s.flashSent, (unsigned long)s.flashTotal);
  else if (s.flashAt) p.printf("install   %s: %s\n", s.flashOk ? "done" : "FAILED", s.flashResult);
}

}  // namespace efr32
}  // namespace gw

#endif  // GW_WITH_EFR32
