// ZIGMon ESP32 Gateway - the Status LED's logic (portable, unit-tested in esp32/tests).
//
// Everything about the LED that is not hardware: which GPIOs may drive it on each chip, the
// brightness range, the colours, the modes, the identify blink, the status signals, the save
// debounce, and what colour the LED shows at a given moment. mod_led.cpp feeds it the inputs
// and writes the result to the pin (led_write.h).
#pragma once

#include <stdint.h>
#include <stddef.h>

namespace gw {
namespace led {

// ---- pins -------------------------------------------------------------------------------------
enum Target : uint8_t { T_ESP32 = 0, T_ESP32S3, T_ESP32C3, T_OTHER, T_ESP32C5, T_RPI, T_RP2350 };   // (Pico) RP2350 last   // (1.7.0) C5, (Pi) RPI last: backups keep the number

// The chip this build is for (from CONFIG_IDF_TARGET_*).
Target buildTarget();

// nullptr when `pin` may drive the LED on `t`, else why not. -1 (no LED) is always fine.
// boardPin: the board's own RGB LED (RGB_BUILTIN / PIN_RGB_LED), allowed even where it is a
// strapping pin (the C3 DevKitM-1 has its LED on GPIO 8). -1 if the board defines none.
const char* pinProblem(int pin, Target t, int boardPin);

static const int BRIGHT_MIN = 1, BRIGHT_MAX = 255, BRIGHT_DEFAULT = 32;
inline bool brightnessOk(long b) { return b >= BRIGHT_MIN && b <= BRIGHT_MAX; }

// ---- modes and colours ------------------------------------------------------------------------
enum Mode : uint8_t { M_OFF = 0, M_STATUS = 1, M_MANUAL = 2 };
static const int N_MODES = 3;
const char* modeName(int m);           // "off" | "status" | "manual"
int parseMode(const char* s);          // -1 if unknown

// 0 is "off"; the rest are lit.
enum Colour : uint8_t { C_OFF = 0, C_WHITE, C_RED, C_GREEN, C_BLUE, C_YELLOW, C_CYAN, C_MAGENTA, C_ORANGE };
static const int N_COLOURS = 9;
const char* colourName(int c);         // "off", "white", ...
int parseColour(const char* s);        // -1 if unknown

struct Rgb {
  uint8_t r, g, b;
  bool operator==(const Rgb& o) const { return r == o.r && g == o.g && b == o.b; }
  bool operator!=(const Rgb& o) const { return !(*this == o); }
  bool dark() const { return !r && !g && !b; }
};
static const Rgb BLACK = {0, 0, 0};

// A full-scale colour scaled to `level` (0-255). A lit channel never rounds down to 0.
Rgb scale(Rgb full, uint8_t level);
Rgb colourRgb(int c, uint8_t level);

// ---- identify -----------------------------------------------------------------------------------
// POST /zigmon/v1/identify, the CLI `identify [s]`, the web UI button: a bright white/cyan
// blink for N seconds, then the LED goes back to what it showed.
static const uint32_t ID_MIN_S = 1, ID_MAX_S = 240, ID_DEFAULT_S = 10;   // (1.7.3) 240: ZIGMon's toggle, 4 min at most
static const uint32_t ID_HALF_MS = 250;   // white 250 ms, cyan 250 ms, ...
inline bool identifySecondsOk(long s) { return s >= (long)ID_MIN_S && s <= (long)ID_MAX_S; }

class Identify {
 public:
  void start(uint32_t nowMs, uint32_t seconds);
  void stop() { on_ = false; }
  bool active(uint32_t nowMs) const;     // millis() wrap-safe
  uint32_t remainingS(uint32_t nowMs) const;
  Rgb colour(uint32_t nowMs) const;      // white / cyan, full brightness
  // True once, at the first call after it ran out (or was stopped): the caller restores.
  bool ended(uint32_t nowMs);

 private:
  bool on_ = false;
  bool told_ = true;
  uint32_t start_ = 0, dur_ = 0;
};

// ---- the save debounce ---------------------------------------------------------------------------
// Settings changed from ZIGMon (a brightness slider being dragged) are written to NVS at most
// once every GAP_MS, and always after the last change.
class SaveDebounce {
 public:
  static const uint32_t GAP_MS = 2000;
  void changed() { pending_ = true; }
  bool pending() const { return pending_; }
  bool due(uint32_t nowMs) const { return pending_ && (!saved_ || nowMs - last_ >= GAP_MS); }
  void saved(uint32_t nowMs) { pending_ = false; saved_ = true; last_ = nowMs; }

 private:
  bool pending_ = false, saved_ = false;
  uint32_t last_ = 0;
};

// ---- status signals -------------------------------------------------------------------------------
struct StatusIn {
  bool httpsUp = true;          // a certificate and the HTTPS server running
  bool pairingOpen = false;     // a pairing code is shown
  uint32_t jobFailAgoMs = 0xFFFFFFFFu;  // since a job last failed (0xFFFFFFFF = never)
  bool wifiConnected = false;
  bool bleBusy = false;         // a BLE job is running
  bool paired = false;
  uint32_t zigmonAgoS = 0xFFFFFFFFu;    // since ZIGMon's last signed request
};

// In order of priority: the first that applies is shown.
enum Signal : uint8_t {
  S_HTTPS_DOWN = 0,   // red, solid
  S_PAIRING,          // white pulse
  S_JOB_FAILED,       // amber blink, for JOB_FAIL_MS after the failure
  S_WIFI_CONNECTING,  // blue blink
  S_BLE_BUSY,         // a short magenta flash
  S_NOT_PAIRED,       // slow cyan breath
  S_PAIRED_QUIET,     // dim green, slow breath: paired, ZIGMon not heard for ZIGMON_RECENT_S
  S_PAIRED_OK,        // dim green, solid
};
static const int N_SIGNALS = 8;
static const uint32_t JOB_FAIL_MS = 4000;
static const uint32_t ZIGMON_RECENT_S = 120;
const char* signalName(int s);
Signal statusSignal(const StatusIn& in);
Rgb signalRgb(Signal s, uint32_t nowMs, uint8_t brightness);

// ---- what the LED shows ------------------------------------------------------------------------------
struct View {
  uint8_t mode = M_OFF;
  uint8_t colour = C_WHITE;     // manual mode's colour
  uint8_t brightness = BRIGHT_DEFAULT;
};
// Identify wins; then the mode: off = dark, manual = its colour, status = the signal.
Rgb render(const View& v, const Identify& id, const StatusIn& in, uint32_t nowMs);

// ---- the second LED: a plain GPIO LED (1.0.2) ------------------------------------------------------
// Many boards have a single-colour LED besides the RGB one. On the ESP32-S3-DevKitC-1 and most
// N16R8 clones the red one is the POWER LED, wired to 3V3: no GPIO switches it. Some clones put a
// user LED on a GPIO (often 2, sometimes 21). This output drives such a LED, active-high or low.
enum Mode2 : uint8_t { M2_OFF = 0, M2_ON = 1, M2_STATUS = 2, M2_IDENTIFY = 3 };
static const int N_MODES2 = 4;
const char* mode2Name(int m);          // "off" | "on" | "status" | "identify"
int parseMode2(const char* s);         // -1 if unknown

// nullptr when `pin` may drive the second LED, else why not: the same rules as pinProblem()
// (no board-pin exception: that pin is the RGB LED's), and never the RGB LED's own pin.
const char* pin2Problem(int pin, Target t, int rgbPin);

// Whether the plain LED is lit for a status signal at nowMs. One LED, no colour, so patterns:
//   error (HTTPS down, a job failed)  fast blink, 150 ms on / 150 ms off
//   pairing code open                 blink, 500 / 500
//   Wi-Fi connecting                  slow blink, 1 s / 1 s
//   a BLE job running                 a 60 ms flash every 600 ms
//   not paired                        a 100 ms blip every 3 s
//   paired, ZIGMon quiet              on, with a 150 ms dip every 4 s
//   paired, ZIGMon talking            on
bool signalLit(Signal s, uint32_t nowMs);

// Identify blinks it 250 ms on / 250 ms off.
bool identifyLit(const Identify& id, uint32_t nowMs);

// What the second LED shows. off: dark, always (even during identify); on: lit; status: the
// signal; identify: dark except while identify runs. Identify wins over on and status too.
// A test blink (TEST2_MS, 200 ms on / 200 ms off) wins over everything but the pin finder.
static const uint32_t TEST2_MS = 3000;
bool render2(uint8_t mode2, const Identify& id, const StatusIn& in, uint32_t nowMs);
bool testLit(uint32_t sinceMs);        // the test blink, sinceMs after it started

// ---- the pin finder ------------------------------------------------------------------------------------
// `led red find` and the web UI's "Find the pin": every GPIO the second LED may use (pin2Problem()
// says nullptr), one after the other, each blinked for STEP_MS (250 ms high, 250 ms low, so either
// polarity blinks), so the user sees which one drives the LED. Nothing is changed until they set it.
class PinFinder {
 public:
  static const uint32_t STEP_MS = 2000, HALF_MS = 250;
  static const int MAX_PINS = 64;
  // Fills the candidates; false (and inactive) when there are none. (1.1.0) taken(pin): true for a
  // GPIO another module uses (the pin registry), which is skipped; nullptr = none.
  bool start(uint32_t nowMs, Target t, int rgbPin, bool (*taken)(int pin) = nullptr);
  void stop() { on_ = false; }
  // The step at nowMs: the index of the candidate being tried, or -1 once all were tried (it
  // then turns inactive). Call it from the loop; compare with the last index to see a change.
  int step(uint32_t nowMs);
  int at(uint32_t nowMs) const;        // the same index, without ending it (-1 when inactive or over)
  bool active() const { return on_; }
  int pinAt(int i) const { return i >= 0 && i < n_ ? pins_[i] : -1; }
  int count() const { return n_; }
  bool high(uint32_t nowMs) const;     // the level to drive the current pin to
  uint32_t leftMs(uint32_t nowMs) const;

 private:
  bool on_ = false;
  uint32_t start_ = 0;
  int n_ = 0;
  int8_t pins_[MAX_PINS];
};

}  // namespace led
}  // namespace gw
