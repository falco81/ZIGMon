// ZIGMon ESP32 Gateway - (1.8.0) the TI CC2652P next to the ESP32 (see core_ti.h).
#include "core_ti.h"

#if GW_WITH_TI

#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "core_board_hw.h"
#include "core_efr32bridge.h"
#include "core_log.h"
#include "core_mem.h"
#include "core_sys.h"
#include "core_util.h"
#include "efr_link.h"
#include "efr_modes.h"
#include "efr_router.h"
#if GW_RADIO_TI
#  include "core_efr32.h"
#endif
#include "ti_bsl.h"

namespace gw {
namespace tiradio {

namespace {

const char* const TAG = "tiradio";
const uart_port_t PORT = UART_NUM_1;
const uint32_t APP_BOOT_MS = 1800;     // after a reset, until Z-Stack answers MT
const uint32_t PING_WAIT_MS = 1200;

SemaphoreHandle_t g_mx = nullptr;
struct Lock {
  Lock() { xSemaphoreTake(g_mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mx); }
};
void ensureMutex() {
  if (!g_mx) g_mx = xSemaphoreCreateMutex();
}

Status& st() {
  static Status* p = bigNew<Status>();
  return *p;
}
Known g_known[KNOWN_MAX];
size_t g_knownN = 0;
volatile bool g_run = false;
TaskHandle_t g_task = nullptr;
int g_mode = ti::MODE_COORDINATOR;
bool g_redetect = false, g_resetReq = false;
uint8_t* g_img = nullptr;
size_t g_imgN = 0;
int g_imgMode = -1;
bool g_imgPending = false;
bool g_uartOpen = false;
bool g_bridged = false;
volatile uint8_t g_handedMode = 0;   // (1.10.0) what the client was handed: ti::MODE_ZIGMON or ti::MODE_ROUTER
volatile bool g_handed = false;   // (1.9.0) ZIGMon radio runs and the ZIGMon radio client (core_efr32) has the UART

void note(const char* fmt, ...) {
  char b[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  Lock l;
  copyStr(st().note, sizeof st().note, b);
}

void setState(State s) {
  Lock l;
  st().state = s;
}

// ---- pins and the UART ---------------------------------------------------------------------------------------------------
void uartClose() {
  if (g_uartOpen) uart_driver_delete(PORT);
  g_uartOpen = false;
}

uint32_t g_baud = ti::BAUD_ZNP;
bool uartOpen(uint32_t baud = ti::BAUD_ZNP) {
  const Wiring& w = wiring();
  uartClose();
  g_baud = baud;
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
  uart_flush_input(PORT);
  return true;
}

void holdReset() {
  const Wiring& w = wiring();
  if (w.rst < 0) return;
  digitalWrite((uint8_t)w.rst, LOW);
  pinMode((uint8_t)w.rst, OUTPUT);
  digitalWrite((uint8_t)w.rst, LOW);
}

// The bootloader line low (the ROM bootloader) or high (the application), then a RESET pulse. The line stays as set while
// the chip starts; the application never looks at it again (Z-Stack's CCFG names it only as the backdoor).
void resetInto(bool bootloader) {
  const Wiring& w = wiring();
  if (w.bsl >= 0) {
    digitalWrite((uint8_t)w.bsl, bootloader ? LOW : HIGH);
    pinMode((uint8_t)w.bsl, OUTPUT);
    digitalWrite((uint8_t)w.bsl, bootloader ? LOW : HIGH);
  }
  holdReset();
  delay(20);
  if (w.rst >= 0) pinMode((uint8_t)w.rst, INPUT);   // released: its pull-up lets it run
  if (bootloader) delay(150);                       // the ROM's autobaud is ready well within this
  if (w.bsl >= 0 && !bootloader) {
    delay(50);
    pinMode((uint8_t)w.bsl, INPUT);                 // let go once the chip has sampled it
  }
  Lock l;
  st().resets++;
}

// ---- the link the bootloader speaks over ------------------------------------------------------------------------------------
class UartLink : public ti::Link {
 public:
  void write(const uint8_t* p, size_t n) override {
    if (g_uartOpen) uart_write_bytes(PORT, p, n);
  }
  size_t read(uint8_t* p, size_t cap, uint32_t ms) override {
    if (!g_uartOpen) { vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1)); return 0; }
    int n = uart_read_bytes(PORT, p, (uint32_t)cap, pdMS_TO_TICKS(ms));
    return n < 0 ? 0 : (size_t)n;
  }
  void drain() override {
    if (g_uartOpen) uart_flush_input(PORT);
  }
};

const Known* knownBy(uint32_t fp) {
  for (size_t i = 0; i < g_knownN; i++)
    if (g_known[i].fingerprint == fp) return &g_known[i];
  return nullptr;
}

// ---- looking -------------------------------------------------------------------------------------------------------------------
// The bootloader: the chip, its IEEE, the fingerprint. False: it does not answer.
bool lookBootloader(bool* empty) {
  UartLink link;
  ti::Bsl bsl(link);
  resetInto(true);
  if (!bsl.sync()) return false;
  ti::Chip c;
  uint8_t ieee[8] = {0};
  bool chip = bsl.chip(&c);
  bool haveIeee = bsl.ieee(ieee);
  uint32_t fp = 0;
  bool haveFp = bsl.crc(0, ti::FINGERPRINT_LEN, &fp);
  // an erased first 64 KB: no image (the CRC of 64 KB of 0xFF)
  static uint32_t blank = 0;
  if (!blank) {
    uint8_t ff[256];
    memset(ff, 0xFF, sizeof ff);
    for (uint32_t i = 0; i < ti::FINGERPRINT_LEN; i += sizeof ff) blank = ti::crc32Update(blank, ff, sizeof ff);
  }
  *empty = haveFp && fp == blank;
  Lock l;
  st().haveChip = chip;
  if (chip) st().chip = c;
  if (haveIeee) memcpy(st().ieee, ieee, 8);
  st().haveFingerprint = haveFp && !*empty;
  st().fingerprint = fp;
  const Known* k = haveFp ? knownBy(fp) : nullptr;
  copyStr(st().image, sizeof st().image, k ? k->label : "");
  st().bslRetries += bsl.retries();
  return true;
}

// The application: a coordinator answers SYS_PING (then SYS_VERSION is read). False: it says nothing.
bool lookApplication() {
  resetInto(false);
  delay(APP_BOOT_MS);
  uart_flush_input(PORT);
  uint8_t req[8];
  uint8_t rx[256];
  for (int attempt = 0; attempt < 2; attempt++) {
    size_t n = ti::mtSysPing(req, sizeof req);
    uart_write_bytes(PORT, req, n);
    size_t got = 0;
    uint32_t t0 = millis();
    while (millis() - t0 < PING_WAIT_MS && got < sizeof rx) {
      int k = uart_read_bytes(PORT, rx + got, sizeof rx - got, pdMS_TO_TICKS(50));
      if (k > 0) got += (size_t)k;
      size_t from = 0;
      ti::MtFrame f;
      uint16_t caps;
      bool ping = false;
      while (ti::mtNext(rx, got, &from, &f))
        if (ti::mtPingAnswer(f, &caps)) ping = true;
      if (!ping) continue;
      // SYS_VERSION
      n = ti::mtSysVersion(req, sizeof req);
      uart_flush_input(PORT);
      uart_write_bytes(PORT, req, n);
      got = 0;
      t0 = millis();
      while (millis() - t0 < PING_WAIT_MS && got < sizeof rx) {
        k = uart_read_bytes(PORT, rx + got, sizeof rx - got, pdMS_TO_TICKS(50));
        if (k > 0) got += (size_t)k;
        from = 0;
        while (ti::mtNext(rx, got, &from, &f)) {
          ti::ZnpVersion v;
          if (ti::mtVersion(f, &v)) {
            Lock l;
            st().haveZnp = true;
            st().znp = v;
            ti::znpVersionText(v, st().znpText, sizeof st().znpText);
            return true;
          }
        }
      }
      Lock l;
      st().haveZnp = true;
      copyStr(st().znpText, sizeof st().znpText, "Z-Stack (its version not read)");
      return true;
    }
  }
  return false;
}

// An OpenThread RCP: Spinel's NCP version asked at 460800 (SMLIGHT's build), after a reset into the application.
bool lookRcp() {
  if (!uartOpen(ti::BAUD_RCP)) return false;
  resetInto(false);
  delay(800);
  uart_flush_input(PORT);
  uint8_t req[24], rx[400];
  for (int attempt = 0; attempt < 3; attempt++) {
    size_t n = efr::spinelVersionRequest((uint8_t)(1 + attempt), req, sizeof req);
    uart_write_bytes(PORT, req, n);
    size_t got = 0;
    uint32_t t0 = millis();
    while (millis() - t0 < 700 && got < sizeof rx) {
      int k = uart_read_bytes(PORT, rx + got, sizeof rx - got, pdMS_TO_TICKS(50));
      if (k > 0) got += (size_t)k;
      char ver[64] = "";
      bool reset = false;
      if (efr::spinelVersion(rx, got, ver, sizeof ver, &reset)) {
        Lock l;
        st().haveRcp = true;
        copyStr(st().rcpText, sizeof st().rcpText, ver[0] ? ver : "OpenThread RCP");
        return true;
      }
    }
  }
  return false;
}

// (1.9.0) ZIGMon radio: its PING (esp32/PROTOCOL.md 14) at 460800, after a reset into the application; INFO's version kept.
bool lookZigmon() {
  if (!uartOpen(efr::BAUD)) return false;
  resetInto(false);
  delay(300);
  uart_flush_input(PORT);
  const uint8_t hello[4] = {'Z', 'G', 'M', 'N'};
  uint8_t wire[efr::MAX_WIRE], rx[128];
  efr::Decoder dec;
  for (int attempt = 0; attempt < 4; attempt++) {
    size_t n = efr::frameBuild(efr::PING, (uint8_t)(0x70 + attempt), hello, 4, wire, sizeof wire);
    uart_write_bytes(PORT, wire, n);
    uint32_t t0 = millis();
    while (millis() - t0 < 250) {
      int k = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(20));
      for (int i = 0; i < k; i++) {
        efr::Frame f;
        if (dec.feed(rx[i], f) && f.type == (efr::PING | 0x80) && f.len == 5 && f.payload[0] == efr::ST_OK &&
            !memcmp(f.payload + 1, hello, 4))
          return true;
      }
    }
  }
  return false;
}

// (1.10.0) ZIGMon's Z-Stack router build: its console (115200 8N1) answers "version" as the EmberZNet router's does
// (efr_router.h) - asked after a reset into the application, twice (the stack starts first). Koenkk's plain router says
// nothing: false.
bool lookRouterCli() {
  if (!uartOpen(ti::BAUD_ZNP)) return false;
  resetInto(false);
  uint8_t rx[256];
  // (1.10.2) three tries over about 6 s: Z-Stack can take a few seconds after a reset before its console prints "> "
  for (int attempt = 0; attempt < 3; attempt++) {
    delay(attempt ? 1500 : 1500);
    uart_flush_input(PORT);
    uart_write_bytes(PORT, efr::RT_PROBE, strlen(efr::RT_PROBE));
    size_t got = 0;
    uint32_t t0 = millis();
    while (millis() - t0 < 700 && got < sizeof rx) {
      int k = uart_read_bytes(PORT, rx + got, sizeof rx - got, pdMS_TO_TICKS(20));
      if (k > 0) got += (size_t)k;
    }
    char stack[40];
    if (efr::routerAnswer(rx, got, stack, sizeof stack)) {
      LOGI(TAG, "the router's console answers%s%s", stack[0] ? ": " : "", stack);
      return true;
    }
    if (attempt == 2) {   // (1.10.1) what was heard instead, in the log: the count and its printable start
      char t[72];
      size_t k = 0;
      for (size_t i = 0; i < got && k < sizeof t - 1; i++) t[k++] = rx[i] >= 0x20 && rx[i] < 0x7f ? (char)rx[i] : '.';
      t[k] = 0;
      if (!got) LOGI(TAG, "router console: nothing heard after a reset and \"version\" (115200 8N1)");
      else LOGI(TAG, "router console: %u bytes heard after \"version\", no answer in them: \"%s\"", (unsigned)got, t);
    }
  }
  return false;
}

// (1.9.0) Before the pins are touched again (a look, an install, a reset): the ZIGMon radio client lets go of the UART.
void takeBack() {
  if (!g_handed) return;
#if GW_RADIO_TI
  efr32::stop();
  for (int i = 0; i < 500 && efr32::running(); i++) vTaskDelay(pdMS_TO_TICKS(10));
#endif
  g_handed = false;
}

void closeBridge() {
  if (!g_bridged) return;
  efr32bridge::close();
  g_bridged = false;
}

// What runs, and what the mode makes of it: run (bridged) or held in reset.
void look() {
  takeBack();
  closeBridge();
  setState(S_LOOKING);
  {
    Lock l;
    st().haveZnp = false;
    st().znpText[0] = 0;
    st().haveRcp = false;
    st().rcpText[0] = 0;
    st().looks++;
  }
  if (!uartOpen(ti::BAUD_ZNP)) {
    note("the UART could not be opened");
    setState(S_NO_ANSWER);
    return;
  }
  bool empty = false;
  bool bsl = lookBootloader(&empty);
  int found = ti::FOUND_NOTHING;
  if (bsl && empty) found = ti::FOUND_EMPTY;
  else {
    int m0;
    {
      Lock l;
      m0 = g_mode;
    }
    // (1.9.0) ZIGMon radio first when that is the mode (it answers at once; the others take seconds)
    bool zig = m0 == ti::MODE_ZIGMON && lookZigmon();
    bool znp = !zig && uartOpen(ti::BAUD_ZNP) && lookApplication();
    if (zig) found = ti::FOUND_ZIGMON;
    else if (znp) found = ti::FOUND_ZNP;
    else if (lookRcp()) found = ti::FOUND_RCP;
    else if (m0 == ti::MODE_ROUTER && lookRouterCli()) found = ti::FOUND_ROUTER_CLI;   // (1.10.0) ZIGMon's router build
    else if (m0 != ti::MODE_ZIGMON && lookZigmon()) found = ti::FOUND_ZIGMON;
    else if (bsl) found = ti::FOUND_SILENT;
  }
  bool known;
  int mode;
  {
    Lock l;
    st().found = (uint8_t)found;
    st().lookedAt = clockSet() ? nowUnix() : 0;
    const Known* k = st().haveFingerprint ? knownBy(st().fingerprint) : nullptr;
    known = k && k->mode == ti::MODE_ROUTER;
    mode = g_mode;
    st().mode = (uint8_t)g_mode;
  }
  ti::Decision d = ti::decide(mode, found, known);
  {
    Lock l;
    st().modeState = d.state;
  }
  if (!d.run) holdReset();
  if (d.handOver) {   // (1.9.0) the UART goes to the ZIGMon radio client: closed here, the chip left running
    uartClose();
    g_handedMode = (uint8_t)mode;   // (1.10.0) ZIGMon radio, or the router whose console answers
    g_handed = true;
  }
  if (d.bridge) {
    char err[96] = "";
    bool rcp = mode == ti::MODE_THREAD_RCP;
    if (!uartOpen(rcp ? ti::BAUD_RCP : ti::BAUD_ZNP)) snprintf(err, sizeof err, "the UART could not be opened");
    else if (efr32bridge::open(rcp ? (int)efr::MODE_THREAD_RCP : efr32bridge::MODE_TI_ZNP, (int)PORT, err, sizeof err)) {
      g_bridged = true;
    } else {
      note("the bridge could not be opened: %s", err);
    }
  }
  State s = d.state == ti::MS_RUNNING || d.state == ti::MS_ASSUMED ? S_RUNNING
            : d.state == ti::MS_NEEDS_IMAGE                         ? S_NEEDS_IMAGE
            : d.state == ti::MS_EMPTY                               ? S_EMPTY
                                                                    : S_NO_ANSWER;
  setState(s);
  char z[40];
  {
    Lock l;
    copyStr(z, sizeof z, st().znpText);
  }
  switch (s) {
    case S_RUNNING:
      if (mode == ti::MODE_COORDINATOR) note("a coordinator runs (%s): bridged on TCP %u", z, (unsigned)efr32bridge::config().portZigbee);
      else if (mode == ti::MODE_THREAD_RCP) note("an OpenThread RCP runs: bridged on TCP %u (460800 baud)", (unsigned)efr32bridge::config().portThread);
      else if (mode == ti::MODE_ZIGMON) note("ZIGMon radio runs: its features are the ZIGMon radio module's (BLE, the spectrum, Zigbee monitor...)");
      else if (found == ti::FOUND_ROUTER_CLI) note("the router runs and its console answers: its network, children and neighbours are read from it");
      else note(known ? "the router runs" : "an image runs that says nothing over the UART: taken for the router");
      break;
    case S_NEEDS_IMAGE:
      note(found == ti::FOUND_ZNP ? "a coordinator runs: install the %s image" : found == ti::FOUND_RCP ? "a Thread RCP runs: install the %s image"
                                  : "another firmware runs: install the %s image", ti::modeId(mode));
      break;
    case S_EMPTY: note("the radio's flash is empty: install an image"); break;
    default: note("neither the bootloader nor a firmware answers: check the board (or press Check again)");
  }
  LOGI(TAG, "looked: %s, %s (%s)", ti::foundName(found), stateName(s), ti::modeId(mode));
}

bool progressCb(void*, uint32_t done, uint32_t total) {
  Lock l;
  st().flashSent = done;
  st().flashTotal = total;
  // (1.10.2) all written: the bootloader now reads it back for its CRC-32
  if (total && done >= total) copyStr(st().flashPhase, sizeof st().flashPhase, "checking");
  return g_run;
}

void doInstall() {
  uint8_t* img;
  size_t n;
  int m;
  {
    Lock l;
    img = g_img;
    n = g_imgN;
    m = g_imgMode;
    g_img = nullptr;
    g_imgN = 0;
    g_imgPending = false;
    st().flashSent = 0;
    st().flashTotal = (uint32_t)n;
    st().flashOk = false;
    st().flashResult[0] = 0;
    copyStr(st().flashPhase, sizeof st().flashPhase, "erasing");
  }
  takeBack();
  closeBridge();
  setState(S_FLASHING);
  char why[120] = "";
  bool ok = false;
  ti::ImageInfo info = {};
  ti::imageCheck(img, n, ti::CC2652_FLASH, &info, nullptr, 0);
  if (uartOpen(ti::BAUD_ZNP)) {
    UartLink link;
    ti::Bsl bsl(link);
    resetInto(true);
    if (!bsl.sync()) {
      copyStr(why, sizeof why, "the bootloader does not answer");
    } else {
      {
        Lock l;
        copyStr(st().flashPhase, sizeof st().flashPhase, "writing");
      }
      ok = bsl.install(img, n, ti::CC2652_FLASH, progressCb, nullptr, why, sizeof why);
    }
  } else {
    copyStr(why, sizeof why, "the UART could not be opened");
  }
  bigFree(img);
  if (ok && m >= 0) {
    Lock l;
    g_mode = m;
  }
  {
    Lock l;
    copyStr(st().flashPhase, sizeof st().flashPhase, "starting");   // (1.10.2) started, and asked what it runs
    if (ok) st().flashSent = st().flashTotal;
  }
  look();
  // the image must now be what the mode wants
  State s = state();
  if (ok && s != S_RUNNING) {
    ok = false;
    snprintf(why, sizeof why, "written and checked, but the radio does not run it as a %s", ti::modeId(g_mode));
  }
  {
    Lock l;
    if (ok) {
      st().installedFp = info.fingerprint;
      st().installedMode = (uint8_t)g_mode;
      copyStr(st().installedLabel, sizeof st().installedLabel, st().flashLabel);
      st().installedGen++;
      copyStr(st().image, sizeof st().image, st().flashLabel);
    }
    st().flashOk = ok;
    copyStr(st().flashResult, sizeof st().flashResult, ok ? "installed and running" : why);
    st().flashPhase[0] = 0;
    st().flashAt = clockSet() ? nowUnix() : 0;
  }
  if (ok) LOGW(TAG, "installed: %s", st().flashLabel);
  else LOGE(TAG, "install failed: %s", why);
}

void taskMain(void*) {
  look();
  while (g_run) {
    bool inst, rd, rst;
    {
      Lock l;
      inst = g_imgPending;
      rd = g_redetect;
      rst = g_resetReq;
      g_redetect = g_resetReq = false;
    }
    if (inst) doInstall();
    else if (rd) look();
    else if (rst) {
      bool wasHanded = g_handed;
      takeBack();
      resetInto(false);
      if (g_bridged) efr32bridge::radioReset();
      LOGI(TAG, "the radio was reset (RESET pulsed)");
      if (wasHanded) look();   // (1.9.0) ZIGMon radio: looked at and handed over again
    } else if (g_bridged) efr32bridge::service(10);
    else vTaskDelay(pdMS_TO_TICKS(100));
  }
  takeBack();
  closeBridge();
  uartClose();
  holdReset();
  if (wiring().bsl >= 0) pinMode((uint8_t)wiring().bsl, INPUT);
  board::radioApply();
  {
    Lock l;
    bigFree(g_img);
    g_img = nullptr;
    g_imgPending = false;
  }
  setState(S_OFF);
  note("off");
  g_task = nullptr;
  vTaskDelete(nullptr);
}

}  // namespace

const Wiring& wiring() {
  // the SLZB-06U (hw_defs/06xu/r1_73.yaml): UART2 TX GPIO 17, RX 18; FLASH 16 and RESET 21, both active low
  static const Wiring w = {17, 18, board::current().radioBoot, board::current().radioRst};
  return w;
}

const char* stateName(int s) {
  switch (s) {
    case S_LOOKING: return "looking";
    case S_RUNNING: return "running";
    case S_NEEDS_IMAGE: return "needs_image";
    case S_EMPTY: return "empty";
    case S_FLASHING: return "flashing";
    case S_NO_ANSWER: return "no_answer";
    default: return "off";
  }
}

void setKnown(const Known* k, size_t n) {
  ensureMutex();
  Lock l;
  g_knownN = n < KNOWN_MAX ? n : KNOWN_MAX;
  for (size_t i = 0; i < g_knownN; i++) g_known[i] = k[i];
  const Known* m = st().haveFingerprint ? knownBy(st().fingerprint) : nullptr;
  copyStr(st().image, sizeof st().image, m ? m->label : "");
}

Status status() {
  ensureMutex();
  Lock l;
  return st();
}

State state() {
  ensureMutex();
  Lock l;
  return st().state;
}

bool available() { return wiring().tx >= 0 && wiring().rx >= 0 && wiring().rst >= 0 && wiring().bsl >= 0; }

void start(int m) {
  ensureMutex();
  if (!available()) return;
  {
    Lock l;
    if (m >= 0 && m < ti::MODE_COUNT) g_mode = m;
  }
  if (g_run) { redetect(); return; }
  for (int i = 0; i < 300 && g_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
  if (g_task) { LOGW(TAG, "the previous radio task still runs: switch it on again in a moment"); return; }
  {
    Lock l;
    st().state = S_LOOKING;
    st().mode = (uint8_t)g_mode;
  }
  g_run = true;
  if (xTaskCreatePinnedToCore(taskMain, "tiradio", 6144, nullptr, 5, &g_task, 1) != pdPASS) {
    g_run = false;
    g_task = nullptr;
    setState(S_OFF);
    LOGE(TAG, "no memory for the task");
  }
}

void stop() {
  ensureMutex();
  g_run = false;
}

bool running() { return g_run || g_task != nullptr; }

void setMode(int m) {
  ensureMutex();
  if (m < 0 || m >= ti::MODE_COUNT) return;
  Lock l;
  g_mode = m;
  st().mode = (uint8_t)m;
  g_redetect = true;
}

int mode() {
  ensureMutex();
  Lock l;
  return g_mode;
}

void redetect() {
  ensureMutex();
  Lock l;
  g_redetect = true;
}

bool zigmonHanded() { return g_run && g_handed && g_handedMode == ti::MODE_ZIGMON; }
bool handed() { return g_run && g_handed; }
int handedMode() { return g_run && g_handed ? (int)g_handedMode : ti::MODE_OFF; }

bool resetRadio(String& err) {
  ensureMutex();
  if (!g_run) { err = "the radio module is off"; return false; }
  Lock l;
  if (st().state == S_FLASHING) { err = "an install runs"; return false; }
  g_resetReq = true;
  return true;
}

bool install(uint8_t* data, size_t n, int m, const char* source, const char* label, String& err) {
  ensureMutex();
  if (!g_run) { bigFree(data); err = "switch the radio module on first"; return false; }
  // Intel hex: converted into a whole-flash binary here
  if (n > 0 && data[0] == ':') {
    uint8_t* bin = (uint8_t*)bigAlloc(ti::CC2652_FLASH);
    if (!bin) { bigFree(data); err = "no memory for the image"; return false; }
    char why[96];
    uint32_t top = 0;
    bool ok = ti::hexToBin((const char*)data, n, bin, ti::CC2652_FLASH, &top, why, sizeof why);
    bigFree(data);
    if (!ok) { bigFree(bin); err = String("the hex file: ") + why; return false; }
    data = bin;
    // a hex that stops short of the CCFG's page keeps its length (the CCFG on the chip left as it is)
    n = top >= ti::CC2652_FLASH - 8192 ? ti::CC2652_FLASH : ((top + 3) & ~3u);
  }
  char why[120];
  ti::ImageInfo info;
  if (ti::imageCheck(data, n, ti::CC2652_FLASH, &info, why, sizeof why)) {
    bigFree(data);
    err = why;
    return false;
  }
  Lock l;
  if (st().state == S_FLASHING || g_imgPending) { bigFree(data); err = "an install already runs"; return false; }
  g_img = data;
  g_imgN = n;
  g_imgMode = m;
  g_imgPending = true;
  copyStr(st().flashSource, sizeof st().flashSource, source ? source : "");
  copyStr(st().flashLabel, sizeof st().flashLabel, label && *label ? label : "an image");
  return true;
}

void cliRun(Print& out, int argc, char** argv) {
  const char* sub = argc > 1 ? argv[1] : "";
  if (!strcmp(sub, "check")) { redetect(); out.println("looking again"); return; }
  if (!strcmp(sub, "reset")) {
    String e;
    out.println(resetRadio(e) ? "reset" : e.c_str());
    return;
  }
  Status s = status();
  out.printf("CC2652P: %s, mode %s (%s), found %s\n", stateName(s.state), ti::modeId(s.mode), ti::modeStateName(s.modeState),
             ti::foundName(s.found));
  if (s.haveChip) out.printf("  chip %s, %lu KB flash\n", s.chip.name, (unsigned long)(s.chip.flashBytes / 1024));
  if (s.haveFingerprint) out.printf("  image fingerprint %08lx %s\n", (unsigned long)s.fingerprint, s.image);
  if (s.haveZnp) out.printf("  %s\n", s.znpText);
  if (s.haveRcp) out.printf("  OpenThread RCP: %s\n", s.rcpText);
  out.printf("  %s\n", s.note);
  if (s.flashAt || s.flashPhase[0])
    out.printf("  install: %s %lu/%lu %s\n", s.flashPhase, (unsigned long)s.flashSent, (unsigned long)s.flashTotal, s.flashResult);
  out.println("ti check | ti reset");
}

}  // namespace tiradio
}  // namespace gw

#endif  // GW_WITH_TI
