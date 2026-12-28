// ZIGMon ESP32 Gateway - the Status LED's logic (portable). See led_logic.h.
#include "led_logic.h"

#include <string.h>

#include "core_board.h"

#if defined(ESP_PLATFORM)
#  include "sdkconfig.h"
#endif

namespace gw {
namespace led {

Target buildTarget() {
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  return T_ESP32S3;
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  return T_ESP32C3;
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
  return T_ESP32C5;
#elif defined(CONFIG_IDF_TARGET_ESP32)
  return T_ESP32;
#elif GW_IS_LINUX
  return T_RPI;   // (Pi) the Raspberry Pi's 40-pin header
#elif GW_IS_PICO
  return T_RP2350;   // (Pico) the Pico 2 W
#else
  return T_OTHER;
#endif
}

static bool in(int p, int lo, int hi) { return p >= lo && p <= hi; }

const char* pinProblem(int pin, Target t, int boardPin) {
  if (pin == -1) return nullptr;
  if (pin < 0) return "no such GPIO (use -1 for no LED)";
  switch (t) {
    case T_ESP32S3:
      if (pin > 48) return "the ESP32-S3 has GPIO 0-48";
      if (in(pin, 22, 25)) return "the ESP32-S3 has no GPIO 22-25";
      if (in(pin, 33, 37)) return "GPIO 33-37 belong to the octal PSRAM/flash (35-37 on an N16R8)";
      if (in(pin, 26, 32)) return "GPIO 26-32 belong to the SPI flash and PSRAM";
      if (pin == boardPin) return nullptr;
      if (pin == 0 || pin == 3 || pin == 45 || pin == 46) return "a strapping pin (0, 3, 45, 46)";
      if (pin == 19 || pin == 20) return "GPIO 19/20 are the native USB (the serial console)";
      if (pin == 43 || pin == 44) return "GPIO 43/44 are UART0 (the serial console)";
      return nullptr;
    case T_ESP32:
      if (pin > 39 || pin == 20 || pin == 24 || in(pin, 28, 31)) return "no such GPIO on the ESP32";
      if (in(pin, 6, 11)) return "GPIO 6-11 belong to the SPI flash";
      if (in(pin, 34, 39)) return "GPIO 34-39 are input only";
      if (pin == boardPin) return nullptr;
      if (pin == 0 || pin == 2 || pin == 5 || pin == 12 || pin == 15) return "a strapping pin (0, 2, 5, 12, 15)";
      if (pin == 1 || pin == 3) return "GPIO 1/3 are UART0 (the serial console)";
      if (pin == 16 || pin == 17) return "GPIO 16/17 belong to the PSRAM on WROVER modules";
      return nullptr;
    case T_ESP32C3:
      if (pin > 21) return "the ESP32-C3 has GPIO 0-21";
      if (in(pin, 12, 17)) return "GPIO 12-17 belong to the SPI flash";
      if (pin == boardPin) return nullptr;
      if (pin == 2 || pin == 8 || pin == 9) return "a strapping pin (2, 8, 9)";
      if (pin == 18 || pin == 19) return "GPIO 18/19 are the native USB (the serial console)";
      if (pin == 20 || pin == 21) return "GPIO 20/21 are UART0 (the serial console)";
      return nullptr;
    case T_ESP32C5:
      // (1.7.0) the ESP32-C5 (ESP32-C5-WIFI6-N16R8, DevKitC-1): GPIO 0-28; 15-22 its flash and PSRAM (the SDK's
      // spi_pins.h); strapping pins 2, 3 (MTMS, MTDI), 25, 26, 27, 28 (io_mux_reg.h) - the boards' RGB LED is on 27
      // and their BOOT button on 28 (boardPin allows the LED)
      if (pin > 28) return "the ESP32-C5 has GPIO 0-28";
      if (in(pin, 15, 22)) return "GPIO 15-22 belong to the SPI flash and PSRAM";
      if (pin == boardPin) return nullptr;
      if (pin == 2 || pin == 3 || in(pin, 25, 28)) return "a strapping pin (2, 3, 25-28)";
      if (pin == 13 || pin == 14) return "GPIO 13/14 are the native USB (the serial console)";
      if (pin == 11 || pin == 12) return "GPIO 11/12 are UART0 (the serial console)";
      return nullptr;
    case T_RPI:
      // (Pi) the 40-pin header: BCM GPIO 0-27; 0/1 are the HAT's ID EEPROM (ID_SD/ID_SC); the ACT LED is the board's own
      if (pin == boardPin) return nullptr;
      if (pin > 27) return "the Raspberry Pi's header has GPIO 0-27";
      if (pin == 0 || pin == 1) return "GPIO 0/1 are the HAT ID EEPROM's lines (ID_SD, ID_SC)";
      return nullptr;
    case T_RP2350:
      // (Pico) the Pico 2 W: GPIO 0-22 and 26-28 on its edge; 23-25 and 29 are the CYW43439's (power, SPI); the green
      // LED is the Wi-Fi chip's WL_GPIO0 (pin 64 in arduino-pico), the board's own
      if (pin == boardPin) return nullptr;
      if (in(pin, 23, 25) || pin == 29) return "GPIO 23-25 and 29 belong to the CYW43439 Wi-Fi chip";
      if (pin > 28) return "the Pico 2 W has GPIO 0-22 and 26-28";
      return nullptr;
    default:
      return pin > 63 ? "no such GPIO" : nullptr;
  }
}

static const char* const kModes[N_MODES] = {"off", "status", "manual"};
static const char* const kColours[N_COLOURS] = {"off",  "white", "red",     "green", "blue",
                                                "yellow", "cyan", "magenta", "orange"};
static const Rgb kFull[N_COLOURS] = {{0, 0, 0},     {255, 255, 255}, {255, 0, 0},   {0, 255, 0}, {0, 0, 255},
                                     {255, 200, 0}, {0, 255, 255},   {255, 0, 255}, {255, 90, 0}};

const char* modeName(int m) { return m >= 0 && m < N_MODES ? kModes[m] : "off"; }
int parseMode(const char* s) {
  for (int i = 0; s && i < N_MODES; i++)
    if (strcmp(s, kModes[i]) == 0) return i;
  return -1;
}
const char* colourName(int c) { return c >= 0 && c < N_COLOURS ? kColours[c] : "off"; }
int parseColour(const char* s) {
  for (int i = 0; s && i < N_COLOURS; i++)
    if (strcmp(s, kColours[i]) == 0) return i;
  return -1;
}

static uint8_t scale1(uint8_t c, uint8_t level) {
  if (!c || !level) return 0;
  return (uint8_t)(((uint32_t)c * level + 254) / 255);
}
Rgb scale(Rgb f, uint8_t level) { return Rgb{scale1(f.r, level), scale1(f.g, level), scale1(f.b, level)}; }
Rgb colourRgb(int c, uint8_t level) { return c > 0 && c < N_COLOURS ? scale(kFull[c], level) : BLACK; }

// ---- identify ----------------------------------------------------------------------------------------
void Identify::start(uint32_t nowMs, uint32_t seconds) {
  if (seconds < ID_MIN_S) seconds = ID_MIN_S;
  if (seconds > ID_MAX_S) seconds = ID_MAX_S;
  on_ = true;
  told_ = false;
  start_ = nowMs;
  dur_ = seconds * 1000u;
}
bool Identify::active(uint32_t nowMs) const { return on_ && nowMs - start_ < dur_; }
uint32_t Identify::remainingS(uint32_t nowMs) const {
  if (!active(nowMs)) return 0;
  return (dur_ - (nowMs - start_) + 999) / 1000;
}
Rgb Identify::colour(uint32_t nowMs) const {
  if (!active(nowMs)) return BLACK;
  return ((nowMs - start_) / ID_HALF_MS) % 2 == 0 ? kFull[C_WHITE] : kFull[C_CYAN];
}
bool Identify::ended(uint32_t nowMs) {
  if (told_) return false;
  if (active(nowMs)) return false;
  on_ = false;
  told_ = true;
  return true;
}

// ---- status signals ------------------------------------------------------------------------------------
static const char* const kSignals[N_SIGNALS] = {"https_down", "pairing", "job_failed", "wifi_connecting",
                                                "ble_busy",   "not_paired", "paired_quiet", "paired_ok"};
const char* signalName(int s) { return s >= 0 && s < N_SIGNALS ? kSignals[s] : "?"; }

Signal statusSignal(const StatusIn& in) {
  if (!in.httpsUp) return S_HTTPS_DOWN;
  if (in.pairingOpen) return S_PAIRING;
  if (in.jobFailAgoMs < JOB_FAIL_MS) return S_JOB_FAILED;
  if (!in.wifiConnected) return S_WIFI_CONNECTING;
  if (in.bleBusy) return S_BLE_BUSY;
  if (!in.paired) return S_NOT_PAIRED;
  if (in.zigmonAgoS > ZIGMON_RECENT_S) return S_PAIRED_QUIET;
  return S_PAIRED_OK;
}

// A triangle wave between lo and 255 (of 255) over periodMs.
static uint8_t breath(uint32_t nowMs, uint32_t periodMs, uint8_t lo) {
  uint32_t ph = nowMs % periodMs, half = periodMs / 2;
  uint32_t up = ph < half ? ph : periodMs - ph;          // 0..half
  return (uint8_t)(lo + (uint32_t)(255 - lo) * up / half);
}
static uint8_t mul(uint8_t a, uint8_t b) { return (uint8_t)(((uint32_t)a * b + 254) / 255); }

Rgb signalRgb(Signal s, uint32_t nowMs, uint8_t br) {
  switch (s) {
    case S_HTTPS_DOWN: return colourRgb(C_RED, br);
    case S_PAIRING: return colourRgb(C_WHITE, mul(br, breath(nowMs, 1200, 20)));
    case S_JOB_FAILED: return nowMs % 400 < 200 ? colourRgb(C_ORANGE, br) : BLACK;
    case S_WIFI_CONNECTING: return nowMs % 1000 < 500 ? colourRgb(C_BLUE, br) : BLACK;
    case S_BLE_BUSY: return nowMs % 600 < 100 ? colourRgb(C_MAGENTA, br) : BLACK;
    case S_NOT_PAIRED: return colourRgb(C_CYAN, mul(br, breath(nowMs, 3000, 25)));
    case S_PAIRED_QUIET: return colourRgb(C_GREEN, mul(br / 3 ? br / 3 : 1, breath(nowMs, 4000, 40)));
    case S_PAIRED_OK: return colourRgb(C_GREEN, br / 3 ? br / 3 : 1);
  }
  return BLACK;
}

Rgb render(const View& v, const Identify& id, const StatusIn& in, uint32_t nowMs) {
  if (id.active(nowMs)) return id.colour(nowMs);
  switch (v.mode) {
    case M_MANUAL: return colourRgb(v.colour, v.brightness);
    case M_STATUS: return signalRgb(statusSignal(in), nowMs, v.brightness);
    default: return BLACK;
  }
}

// ---- the second LED --------------------------------------------------------------------------------------
static const char* const kModes2[N_MODES2] = {"off", "on", "status", "identify"};
const char* mode2Name(int m) { return m >= 0 && m < N_MODES2 ? kModes2[m] : "off"; }
int parseMode2(const char* s) {
  for (int i = 0; s && i < N_MODES2; i++)
    if (strcmp(s, kModes2[i]) == 0) return i;
  return -1;
}

const char* pin2Problem(int pin, Target t, int rgbPin) {
  // (Ethernet) the board's own plain LEDs are fine where they are (the SLZB-06Mg26U's are on the
  // strapping pins 45 and 46)
  const char* why = pinProblem(pin, t, board::isBoardLed(pin) ? pin : -1);
  if (why) return why;
  if (pin >= 0 && pin == rgbPin) return "the RGB LED's pin";
  return nullptr;
}

static bool blink(uint32_t nowMs, uint32_t periodMs, uint32_t onMs) { return nowMs % periodMs < onMs; }

bool signalLit(Signal s, uint32_t nowMs) {
  switch (s) {
    case S_HTTPS_DOWN:
    case S_JOB_FAILED: return blink(nowMs, 300, 150);
    case S_PAIRING: return blink(nowMs, 1000, 500);
    case S_WIFI_CONNECTING: return blink(nowMs, 2000, 1000);
    case S_BLE_BUSY: return blink(nowMs, 600, 60);
    case S_NOT_PAIRED: return blink(nowMs, 3000, 100);
    case S_PAIRED_QUIET: return !blink(nowMs, 4000, 150);
    case S_PAIRED_OK: return true;
  }
  return false;
}

bool identifyLit(const Identify& id, uint32_t nowMs) {
  // white/cyan halves of the RGB blink: lit on the white half
  return id.active(nowMs) && id.colour(nowMs) == kFull[C_WHITE];
}

bool testLit(uint32_t sinceMs) { return sinceMs < TEST2_MS && sinceMs % 400 < 200; }

bool render2(uint8_t mode2, const Identify& id, const StatusIn& in, uint32_t nowMs) {
  if (mode2 == M2_OFF) return false;
  if (id.active(nowMs)) return identifyLit(id, nowMs);
  switch (mode2) {
    case M2_ON: return true;
    case M2_STATUS: return signalLit(statusSignal(in), nowMs);
    default: return false;  // identify: dark until identify runs
  }
}

// ---- the pin finder ----------------------------------------------------------------------------------------
bool PinFinder::start(uint32_t nowMs, Target t, int rgbPin, bool (*taken)(int pin)) {
  n_ = 0;
  for (int p = 0; p < 64 && n_ < MAX_PINS; p++)
    if (!pin2Problem(p, t, rgbPin) && !(taken && taken(p))) pins_[n_++] = (int8_t)p;
  on_ = n_ > 0;
  start_ = nowMs;
  return on_;
}

int PinFinder::at(uint32_t nowMs) const {
  if (!on_) return -1;
  uint32_t i = (nowMs - start_) / STEP_MS;
  return i >= (uint32_t)n_ ? -1 : (int)i;
}

int PinFinder::step(uint32_t nowMs) {
  int i = at(nowMs);
  if (i < 0) on_ = false;
  return i;
}

bool PinFinder::high(uint32_t nowMs) const { return on_ && ((nowMs - start_) % STEP_MS) / HALF_MS % 2 == 0; }

uint32_t PinFinder::leftMs(uint32_t nowMs) const {
  if (!on_) return 0;
  uint32_t total = (uint32_t)n_ * STEP_MS, el = nowMs - start_;
  return el >= total ? 0 : total - el;
}

}  // namespace led
}  // namespace gw
