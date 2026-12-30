// ZIGMon ESP32 Gateway - the board's own hardware at run time (see core_board_hw.h).
#include "core_json.h"
#include "core_board_hw.h"

#include <Preferences.h>

#include "core_cli.h"
#include "core_core2.h"
#include "core_efr32.h"
#include "core_ti.h"
#include "core_eth.h"
#include "core_log.h"
#include "core_memdiag.h"
#include "core_pins.h"
#include "core_signal.h"
#include "core_silent.h"
#include "core_sys.h"
#include "core_util.h"
#include "gw_config.h"
#include "led_logic.h"
#include "led_write.h"

namespace gw {
namespace board {

namespace {

const char* const K_ETH = "b_eth";      // 6 bytes: sck, miso, mosi, cs, int, rst
const char* const K_RADIO = "b_radio";
const char* const K_RJ45 = "b_rj45";
const char* const K_LINK = "b_link";
const char* const K_LINKLOW = "b_linklow";
const char* const K_LEDPOL = "b_ledpol";   // (1.7.2) bit 0 LED1 low, bit 1 LED2 low, bit 2 RJ45 low; bit 7 = set

Settings g_run;      // what runs (loaded at boot)
Settings g_saved;    // what NVS holds (pins: from the next start)
bool g_loaded = false;
int8_t g_linkOut = -1;
int8_t g_linkLit = -1;   // -1 unknown
uint8_t g_pol = 0;       // (1.7.2) the LEDs' polarity: K_LEDPOL's bits, the profile's guess when unset

uint8_t polGuess(const Profile& p) {
  return (uint8_t)((p.statusLedLow ? 1 : 0) | (p.linkLedLow ? 2 : 0) | (p.rj45LedLow ? 4 : 0));
}

void load() {
  if (g_loaded) return;
  g_loaded = true;
  const Profile& p = current();
  Settings s = defaults(p);
  Preferences pr;
  if (pr.begin(GW_NVS_NAMESPACE, true)) {
    uint8_t b[6];
    if (pr.getBytesLength(K_ETH) == 6 && pr.getBytes(K_ETH, b, 6) == 6) {
      s.eth = EthPins{(int8_t)b[0], (int8_t)b[1], (int8_t)b[2], (int8_t)b[3], (int8_t)b[4], (int8_t)b[5]};
    }
    s.radio = pr.getUChar(K_RADIO, RADIO_RESET);
    s.rj45Leds = pr.getBool(K_RJ45, true);
    if (pr.isKey(K_LINK)) s.linkLed = pr.getChar(K_LINK, p.linkLed);
    if (pr.isKey(K_LINKLOW)) s.linkLedLow = pr.getBool(K_LINKLOW, p.linkLedLow);
    uint8_t pol = pr.getUChar(K_LEDPOL, 0);
    g_pol = (pol & 0x80) ? (uint8_t)(pol & 7) : polGuess(p);
    pr.end();
  } else {
    g_pol = polGuess(p);
  }
  // the board's own link LED: its polarity is the LED's (b_ledpol), not what 1.3-1.7.1 saved with its pin
  if (p.linkLed >= 0 && s.linkLed == p.linkLed) s.linkLedLow = (g_pol & 2) != 0;
  if (settingsProblem(p, s, (uint8_t)led::buildTarget())) s = defaults(p);   // a broken record: the board's defaults
  g_run = g_saved = s;
}

bool save(const Settings& s) {
  Preferences pr;
  if (!pr.begin(GW_NVS_NAMESPACE, false)) return false;
  uint8_t b[6] = {(uint8_t)s.eth.sck, (uint8_t)s.eth.miso, (uint8_t)s.eth.mosi,
                  (uint8_t)s.eth.cs, (uint8_t)s.eth.irq, (uint8_t)s.eth.rst};
  bool ok = pr.putBytes(K_ETH, b, 6) == 6;
  pr.putUChar(K_RADIO, s.radio);
  pr.putBool(K_RJ45, s.rj45Leds);
  pr.putChar(K_LINK, s.linkLed);
  pr.putBool(K_LINKLOW, s.linkLedLow);
  pr.end();
  return ok;
}

// The radio chip: in reset (RESET driven to its active level) or released (an input again: its own
// pull-up lets it run). Its BOOT line is never driven: an input, so it boots its application.
void applyRadio(uint8_t radio) {
  const Profile& p = current();
  if (p.radioRst < 0) return;
  if (radio == RADIO_RESET) {
    digitalWrite((uint8_t)p.radioRst, p.radioRstLow ? LOW : HIGH);
    pinMode((uint8_t)p.radioRst, OUTPUT);
    digitalWrite((uint8_t)p.radioRst, p.radioRstLow ? LOW : HIGH);
  } else {
    pinMode((uint8_t)p.radioRst, INPUT);
  }
  if (p.radioBoot >= 0) pinMode((uint8_t)p.radioBoot, INPUT);
}

void applyRj45(bool on) {
  const Profile& p = current();
  if (p.rj45Led < 0) return;
  if (silent::dark(silent::K_RJ45)) on = false;   // (1.6.3) silent mode: the jack's LEDs dark too (1.6.4: unless kept)
  ledLevel(p.rj45Led, (g_pol & 4) != 0, on);
}

void writeLink(bool lit) {
  if (g_linkOut < 0) return;
  if (g_linkLit == (lit ? 1 : 0)) return;
  digitalWrite((uint8_t)g_linkOut, lit != g_run.linkLedLow ? HIGH : LOW);
  g_linkLit = lit ? 1 : 0;
}

// (1.7.0) The board's own plain LEDs (its status and link LED) are never left as inputs: on the
// SLZB-06Mg26U they sit on GPIO 45/46, strapping pins with a pull-down at reset, and are active
// low, so an input there lights the LED. Not driven by anyone: an output, dark.
bool boardLedPin(int8_t pin) {
  const Profile& p = current();
  return pin >= 0 && (pin == p.statusLed || pin == p.linkLed);
}
void holdDark(int8_t pin) {
  const Profile& p = current();
  if (pin < 0) return;
  ledLevel(pin, pin == p.statusLed ? (g_pol & 1) != 0 : (g_pol & 2) != 0, false);
}

void setLinkPin(int8_t pin, bool low) {
  if (g_linkOut >= 0 && g_linkOut != pin) {
    digitalWrite((uint8_t)g_linkOut, g_run.linkLedLow ? HIGH : LOW);
    if (!boardLedPin(g_linkOut)) pinMode((uint8_t)g_linkOut, INPUT);
  }
  g_linkOut = pin;
  g_run.linkLed = pin;
  g_run.linkLedLow = low;
  g_linkLit = -1;
  if (pin >= 0) {
    ledLevel(pin, low, false);       // (1.7.2) the level first, then the output: no flash
    g_linkLit = 0;
  }
}

void claim() {
  const Profile& p = current();
  pins::Claim c[24];
  size_t n = 0;
  for (size_t i = 0; i < p.nReserved && n < 20; i++) c[n++] = pins::Claim{p.reserved[i].pin, false, p.reserved[i].role};
  if (p.radioRst >= 0) c[n++] = pins::Claim{p.radioRst, false, "radio RESET"};
  if (p.rj45Led >= 0) c[n++] = pins::Claim{p.rj45Led, false, "RJ45 LEDs"};
  if (g_run.linkLed >= 0 && n < 24) c[n++] = pins::Claim{g_run.linkLed, false, "link LED"};
  pins::set("board", c, n);
}

bool restartDiffers() {
  return memcmp(&g_run.eth, &g_saved.eth, sizeof g_run.eth) != 0;
}

void pinsOut(JsonArray a, const char* role, int pin, const char* note = nullptr) {
  JsonArray r = a.add<JsonArray>();
  r.add(role);
  r.add(pin);
  if (note) r.add(note);
}

}  // namespace

void earlyInit() {
  load();
  applyRadio(g_run.radio);
  const Profile& p = current();
  // The board's plain LEDs dark until their owners light them (the status LED: the led module).
  holdDark(p.statusLed);
  holdDark(p.linkLed);   // (1.7.0) also when the link LED is set to none (or moved): dark, not an input
  setLinkPin(g_run.linkLed, g_run.linkLedLow);
  applyRj45(g_run.rj45Leds);
}

// ---- (1.7.3) identify with the board's own LEDs, when the led module does not run ----------------------
// They blink fast together - the RGB LED white, the plain LEDs (on the SLZB-06Mg26U its blue and its second
// side LED) - in silent mode too, until stopped or run out (signal::IDENTIFY_MAX_S at most).
static bool g_idOn = false;
static uint32_t g_idStart = 0, g_idDur = 0;
static int8_t g_idPh = -1;
static int idRgb() { const Profile& p = current(); return p.rgbLed == -2 ? led::defaultPin() : p.rgbLed; }
// (1.14.0) the M5Stack Core2: its green LED (the power chip's), the screen flashing (mod_screen.cpp watches
// signal::identifyLeftS()) and a buzz of its motor at the start
static bool idAvail() {
  const Profile& p = current();
  return p.statusLed >= 0 || g_linkOut >= 0 || idRgb() >= 0 || core2hw::ready();
}
static void idShow(bool lit) {
  const Profile& p = current();
  if (core2hw::ready()) core2hw::led(lit ? 255 : 0);
  ledLevel(p.statusLed, (g_pol & 1) != 0, lit);
  if (g_linkOut >= 0) ledLevel(g_linkOut, g_run.linkLedLow, lit);
  const int rp = idRgb();
  if (rp >= 0) led::hwWrite(rp, lit ? 160 : 0, lit ? 160 : 0, lit ? 160 : 0);
}
static void idEnd() {
  g_idOn = false;
  g_idPh = -1;
  idShow(false);       // dark: nothing else drives them while the led module is off
  g_linkLit = -1;      // the link LED back to what it shows
  ledsApply();
}
static bool idRun(uint32_t seconds, String& err) {
  if (seconds == 0) { if (g_idOn) idEnd(); return true; }
  if (!idAvail()) { err = "this board has no LED of its own: set a pin on the Status LED page"; return false; }
  g_idOn = true;
  g_idStart = millis();
  g_idDur = seconds * 1000u;
  g_idPh = -1;
  if (core2hw::ready()) core2hw::vibrate(250);
  return true;
}
static void idTick() {
  const uint32_t gone = millis() - g_idStart;
  if (gone >= g_idDur) { idEnd(); return; }
  const int8_t ph = (int8_t)((gone / 125) & 1);
  if (ph == g_idPh) return;
  g_idPh = ph;
  idShow(ph == 0);
}

// (1.15.10) the PSRAM the chip can use: the board's, but at most 4 MB on the classic ESP32, which maps no more (the
// M5Stack Core2's 8 MB chip shows 4 MB - not a fault to warn about)
uint32_t psramUsable() {
  uint32_t b = current().psramBytes;
#if CONFIG_IDF_TARGET_ESP32
  if (b > 4096u * 1024u) b = 4096u * 1024u;
#endif
  return b;
}

void begin() {
  load();
  claim();
  signal::setIdentifyFallback(&idRun, &idAvail);
  const Profile& p = current();
  if (p.radioRst >= 0)
    LOGI("board", "%s: the radio chip is %s (GPIO %d)", p.name, g_run.radio == RADIO_RESET ? "held in reset" : "released",
         p.radioRst);
  else
    LOGI("board", "%s", p.name);
  uint32_t ps = mem::stats().psramTotal;
  uint32_t want = psramUsable();
  if (want && ps + 512u * 1024u < want)
    LOGW("board", "PSRAM: %lu KB found, the board has %lu KB (Tools > PSRAM: %s)", (unsigned long)(ps / 1024),
         (unsigned long)(p.psramBytes / 1024), p.psramOctal ? "OPI PSRAM" : "QSPI PSRAM");
}

void radioApply() {
  load();
  applyRadio(g_run.radio);
}
static volatile int8_t g_linkOverride = -1;

void setLinkOverride(int8_t lit) { g_linkOverride = lit; }
int8_t linkPin() { return g_linkOut; }

void loop() {
  silent::tick();   // (1.6.4) a silent time window starting or ending
  if (g_idOn) { idTick(); return; }   // (1.7.3) identify: the board's LEDs are its own while it blinks
  if (g_linkOut < 0) return;
  const int8_t o = g_linkOverride;
  // (1.6.3) silent mode: the link LED dark unless the led module asks for it (identify, a test)
  writeLink(o < 0 ? eth::linkUp() && !silent::dark(silent::K_LINK) : o == 1);
}

bool statusLedLow() { load(); return (g_pol & 1) != 0; }
bool linkLedLow() { load(); return (g_pol & 2) != 0; }
bool rj45LedLow() { load(); return (g_pol & 4) != 0; }

void ledLevel(int8_t pin, bool low, bool lit) {
  if (pin < 0) return;
  const uint8_t v = lit != low ? HIGH : LOW;
  digitalWrite((uint8_t)pin, v);     // into the output register while the pin is still an input
  pinMode((uint8_t)pin, OUTPUT);
  digitalWrite((uint8_t)pin, v);
}

void ledPolarityJson(JsonArray a) {
  load();
  const Profile& p = current();
  const uint8_t guess = polGuess(p);
  auto one = [&](const char* key, const char* name, int8_t pin, uint8_t bit) {
    if (pin < 0) return;
    JsonObject o = a.add<JsonObject>();
    o["key"] = key;
    o["name"] = name;
    o["pin"] = pin;
    o["lit_at"] = (g_pol & bit) ? "low" : "high";
    o["guess"] = (guess & bit) ? "low" : "high";
  };
  one("led1", statusLedName(p), p.statusLed, 1);
  one("led2", linkLedName(p), p.linkLed, 2);
  one("rj45", "Ethernet jack LEDs (their enable line)", p.rj45Led, 4);
}

int ledPolaritySet(const char* key, const char* litAt, const char* source, String& err) {
  load();
  const Profile& p = current();
  uint8_t bit = 0;
  int8_t pin = -1;
  if (key && strcmp(key, "led1") == 0) { bit = 1; pin = p.statusLed; }
  else if (key && strcmp(key, "led2") == 0) { bit = 2; pin = p.linkLed; }
  else if (key && strcmp(key, "rj45") == 0) { bit = 4; pin = p.rj45Led; }
  if (!bit || pin < 0) { err = String("led: this board has no ") + (key ? key : "?"); return 400; }
  bool low;
  if (litAt && strcmp(litAt, "low") == 0) low = true;
  else if (litAt && strcmp(litAt, "high") == 0) low = false;
  else { err = "lit_at: low or high"; return 400; }
  g_pol = (uint8_t)((g_pol & ~bit) | (low ? bit : 0));
  Preferences pr;
  if (pr.begin(GW_NVS_NAMESPACE, false)) {
    pr.putUChar(K_LEDPOL, (uint8_t)(0x80 | g_pol));
    pr.end();
  }
  if (bit == 2 && g_linkOut == p.linkLed) {
    g_run.linkLedLow = g_saved.linkLedLow = low;
    g_linkLit = -1;                  // loop() writes it again at the new polarity
  }
  if (bit == 1) holdDark(p.statusLed);   // the led module writes it again at its next frame
  if (bit == 4) applyRj45(g_run.rj45Leds);
  LOGI("board", "%s (GPIO %d): lit while the pin is %s (by %s)", bit == 4 ? "the RJ45 LEDs' enable line" : bit == 1 ?
       statusLedName(p) : linkLedName(p), pin, low ? "LOW" : "HIGH", source);
  return 0;
}

void ledsApply() {
  load();
  applyRj45(g_run.rj45Leds);
  g_linkLit = -1;   // loop() writes the link LED again
}

Settings& settings() {
  load();
  return g_run;
}

bool restartNeeded() { return restartDiffers(); }

void settingsGet(JsonObject o) {
  load();
  const Settings& s = g_saved;
  o["radio"] = radioName(s.radio);
  o["rj45_leds"] = s.rj45Leds;
  o["link_led"] = s.linkLed;
  o["eth_sck"] = s.eth.sck;
  o["eth_miso"] = s.eth.miso;
  o["eth_mosi"] = s.eth.mosi;
  o["eth_cs"] = s.eth.cs;
  o["eth_int"] = s.eth.irq;
  o["eth_rst"] = s.eth.rst;
}

// "-1" or "0".."99" as typed in the CLI.
static bool pinText(const char* s, long* out) {
  if (!s) return false;
  if (strcmp(s, "-1") == 0) { *out = -1; return true; }
  uint32_t u;
  if (!parseU32(s, &u) || u > 99) return false;
  *out = (long)u;
  return true;
}

static bool pinArg(JsonObjectConst in, const char* key, int8_t* out, String& err) {
  JsonVariantConst v = in[key];
  if (v.isNull()) return true;
  long x;
  if (v.is<int>()) x = v.as<int>();
  else if (v.is<const char*>() && pinText(v.as<const char*>(), &x)) {}
  else { err = String(key) + ": a GPIO number, or -1"; return false; }
  if (x < -1 || x > 48) { err = String(key) + ": -1 (none) or a GPIO 0-48"; return false; }
  *out = (int8_t)x;
  return true;
}

int settingsSet(JsonObjectConst in, const char* source, String& err) {
  load();
  Settings s = g_saved;
  const char* r = in["radio"].as<const char*>();
  if (!in["radio"].isNull() && !parseRadio(r, &s.radio)) { err = "radio: reset or run"; return 400; }
  if (!in["rj45_leds"].isNull()) {
    if (!in["rj45_leds"].is<bool>()) { err = "rj45_leds: true or false"; return 400; }
    s.rj45Leds = in["rj45_leds"].as<bool>();
  }
  if (!pinArg(in, "link_led", &s.linkLed, err) || !pinArg(in, "eth_sck", &s.eth.sck, err) ||
      !pinArg(in, "eth_miso", &s.eth.miso, err) || !pinArg(in, "eth_mosi", &s.eth.mosi, err) ||
      !pinArg(in, "eth_cs", &s.eth.cs, err) || !pinArg(in, "eth_int", &s.eth.irq, err) ||
      !pinArg(in, "eth_rst", &s.eth.rst, err))
    return 400;
  const char* why = settingsProblem(current(), s, (uint8_t)led::buildTarget());
  if (why) {
    // "W5500 CS: ..." -> "eth_cs: ..." (the key first, PROTOCOL.md 10.4.13)
    static const struct { const char* role; const char* key; } kMap[] = {
        {"W5500 SCK", "eth_sck"}, {"W5500 MISO", "eth_miso"}, {"W5500 MOSI", "eth_mosi"}, {"W5500 CS", "eth_cs"},
        {"W5500 INT", "eth_int"}, {"W5500 RST", "eth_rst"},   {"link LED", "link_led"},   {"radio", "radio"}};
    err = why;
    for (const auto& m : kMap)
      if (strncmp(why, m.role, strlen(m.role)) == 0) { err = String(m.key) + (why + strlen(m.role)); break; }
    return 400;
  }
  // The new link LED must be free (another module may hold the pin).
  if (s.linkLed >= 0 && s.linkLed != g_run.linkLed) {
    const char* role = nullptr;
    const char* other = pins::ownerOf(s.linkLed, "board", &role);
    if (other) {
      err = String("link_led: GPIO ") + s.linkLed + " is used by " + other + (role ? String(" (") + role + ")" : String(""));
      return 400;
    }
  }
  if (!save(s)) { err = "could not save"; return 500; }
  g_saved = s;
  // At once: the radio, the RJ45 LEDs, the link LED. The W5500's pins: at the next start.
  if (s.radio != g_run.radio) {
    g_run.radio = s.radio;
#if GW_WITH_EFR32
    if (!efr32::running())   // the efr32radio module owns the line while it runs
#endif
#if GW_WITH_TI
    if (!tiradio::running())   // (1.8.0) as the tiradio module does
#endif
      applyRadio(s.radio);
  }
  if (s.rj45Leds != g_run.rj45Leds) {
    g_run.rj45Leds = s.rj45Leds;
    applyRj45(s.rj45Leds);
  }
  if (s.linkLed != g_run.linkLed || s.linkLedLow != g_run.linkLedLow) {
    setLinkPin(s.linkLed, s.linkLedLow);
    claim();
  }
  LOGI("board", "settings changed (%s): radio %s, RJ45 LEDs %s, link LED %d%s", source, radioName(s.radio),
       s.rj45Leds ? "on" : "off", s.linkLed, restartDiffers() ? "; the W5500's pins at the next start" : "");
  return 0;
}

void unavailableJson(JsonArray a) {
  size_t n = 0;
  const Unavailable* u = unavailable(current(), &n);
  for (size_t i = 0; i < n; i++) {
    JsonObject o = a.add<JsonObject>();
    o["id"] = u[i].id;
    o["name"] = u[i].name;
    o["why"] = u[i].why;
  }
}

void infoJson(JsonObject o) {
  load();
  const Profile& p = current();
  o["id"] = p.key;
  o["name"] = p.name;
  o["ethernet"] = p.ethernet;
  o["gpio_header"] = p.gpioHeader;
  o["psram_expected"] = p.psramBytes;
  o["psram_mode"] = p.psramBytes ? (p.psramOctal ? "octal" : "quad") : "";
  o["console"] = p.consoleUsb ? "usb" : "uart";
  o["source"] = p.pinSource;
  o["restart_needed"] = restartDiffers();
  settingsGet(o["settings"].to<JsonObject>());
  JsonArray a = o["pins"].to<JsonArray>();
  if (g_run.eth.cs >= 0) {
    pinsOut(a, "W5500 SCK", g_run.eth.sck);
    pinsOut(a, "W5500 MISO", g_run.eth.miso);
    pinsOut(a, "W5500 MOSI", g_run.eth.mosi);
    pinsOut(a, "W5500 CS", g_run.eth.cs);
    pinsOut(a, "W5500 INT", g_run.eth.irq);
    pinsOut(a, "W5500 RST", g_run.eth.rst);
  }
  if (p.statusLed >= 0) pinsOut(a, "status LED", p.statusLed, p.statusLedLow ? "active low" : "active high");
  if (g_run.linkLed >= 0) pinsOut(a, "link LED", g_run.linkLed, g_run.linkLedLow ? "active low" : "active high");
  if (p.rj45Led >= 0) pinsOut(a, "RJ45 LEDs", p.rj45Led, p.rj45LedLow ? "enabled low" : "enabled high");
  if (p.radioRst >= 0) pinsOut(a, "radio RESET", p.radioRst, g_run.radio == RADIO_RESET ? "held in reset" : "released");
  for (size_t i = 0; i < p.nReserved; i++) pinsOut(a, p.reserved[i].role, p.reserved[i].pin);
}

void command(int argc, char** argv) {
  Guard g;
  load();
  const Profile& p = current();
  String err;
  JsonDocument d(jsonAlloc());   // (1.3.0, RAM) PSRAM
  const char* sub = argc >= 2 ? argv[1] : "";
  if (argc == 1) {
    cli::out().printf("board     %s (%s)%s\n", p.name, p.key, p.gpioHeader ? "" : ", no free GPIO header");
    if (p.radioRst >= 0) cli::out().printf("radio     %s (GPIO %d)\n", g_run.radio == RADIO_RESET ? "held in reset" : "released", p.radioRst);
    cli::out().printf("W5500     SCK %d MISO %d MOSI %d CS %d INT %d RST %d%s\n", g_saved.eth.sck, g_saved.eth.miso,
                  g_saved.eth.mosi, g_saved.eth.cs, g_saved.eth.irq, g_saved.eth.rst,
                  restartDiffers() ? "  (saved; from the next start)" : "");
    if (p.rj45Led >= 0) cli::out().printf("RJ45 LEDs %s\n", g_saved.rj45Leds ? "on" : "off");
    cli::out().printf("link LED  %d\n", g_saved.linkLed);
    if (p.pinSource[0]) cli::out().printf("pins from %s\n", p.pinSource);
    return;
  }
  if (strcmp(sub, "radio") == 0 && argc == 3) d["radio"] = argv[2];
  else if (strcmp(sub, "rj45") == 0 && argc == 3 && (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0))
    d["rj45_leds"] = strcmp(argv[2], "on") == 0;
  else if (strcmp(sub, "link") == 0 && argc == 3) d["link_led"] = argv[2];
  else if (strcmp(sub, "eth") == 0 && argc >= 6 && argc <= 8) {
    const char* keys[] = {"eth_sck", "eth_miso", "eth_mosi", "eth_cs", "eth_int", "eth_rst"};
    for (int i = 2; i < argc; i++) d[keys[i - 2]] = argv[i];
    for (int i = argc; i < 8; i++) d[keys[i - 2]] = -1;
  } else {
    cli::out().println("board | board radio reset|run | board rj45 on|off | board link <gpio|-1> |");
    cli::out().println("  board eth <sck> <miso> <mosi> <cs> [int] [rst]   (the W5500's pins: from the next start)");
    return;
  }
  int st = settingsSet(d.as<JsonObjectConst>(), "CLI", err);
  if (st) cli::out().println(err);
  else cli::out().println(restartDiffers() ? "saved: the W5500's pins take effect after `reboot`" : "saved");
}

}  // namespace board
}  // namespace gw
