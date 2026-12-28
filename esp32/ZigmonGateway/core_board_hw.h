// ZIGMon ESP32 Gateway - the board's own hardware at run time (see core_board.h for the profiles):
// the radio chip kept quiet, the link and RJ45 LEDs, the pins claimed for "board" and "eth", and the
// board settings (section "board" of GET /zigmon/v1/config, the System page, the CLI `board`).
//
// Settings (NVS namespace zgw, keys b_*): the W5500's pins (eth_sck, eth_miso, eth_mosi, eth_cs,
// eth_int, eth_rst), what the radio does (radio: "reset" holds the EFR32 in reset - the default -,
// "run" releases it; this firmware never flashes it or talks to it), the RJ45 LEDs (rj45_leds) and
// the link LED's pin (link_led). The pins take effect at the next start; the radio and the LEDs at once.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "core_board.h"

namespace gw {
namespace board {

// The very first thing in setup(), before the serial port: the radio held in reset (or released),
// the board's LEDs dark, the RJ45 LEDs as set. Reads its own settings from NVS.
void earlyInit();
// After config::begin(), with the gateway lock: the board's pins claimed (core_pins.h).
void begin();
// From loop(): the link LED follows the Ethernet link.
void loop();
// (1.3.0) The led module's say over the link LED (its "LED2 mode"): -1 = it follows the Ethernet link
// (the default), 0 dark, 1 lit.
void setLinkOverride(int8_t lit);
// (1.6.3) Writes the RJ45 LEDs again and the link LED at the next loop() (silent mode changed).
void ledsApply();
int8_t linkPin();
// (1.7.2) The polarity of the board's own LEDs - "led1" (the status LED), "led2" (the link LED), "rj45" (the jack's
// LEDs' enable line): lit (enabled) while the pin is LOW, or HIGH. The profile's guess until set (NVS b_ledpol); the
// led module and the link LED read it on every write, so a change shows at once.
bool statusLedLow();
bool linkLedLow();
bool rj45LedLow();
// [{key, name, pin, lit_at: "low"|"high", guess}] of this board's LEDs that have a polarity (none on a WS2812 board).
void ledPolarityJson(JsonArray a);
// key "led1" | "led2" | "rj45", lit_at "low" | "high": saved and applied; 0 or 400 with err.
int ledPolaritySet(const char* key, const char* litAt, const char* source, String& err);
// The board's LED dark (or lit) at its polarity, the level written before the pin turns output (no flash).
void ledLevel(int8_t pin, bool low, bool lit);

Settings& settings();            // as loaded (what runs)
// (EFR32) The radio's RESET line as the setting says, again: the efr32radio module hands it back here
// when it stops (while it runs, it owns the line and a change of the setting waits for it).
void radioApply();
bool restartNeeded();            // the saved pins differ from the running ones

// The flat section for ZIGMon's remote configuration and the System page.
void settingsGet(JsonObject o);
// A partial object of the keys above; 0 or the HTTP status, with err (the key first: "eth_cs: ...").
int settingsSet(JsonObjectConst in, const char* source, String& err);
// Everything the System page shows: id, name, what the board has, the PSRAM it should have, the pins
// and where they come from, the settings.
void infoJson(JsonObject o);
// (Pico) board::unavailable() of this board as [{id, name, why}]
void unavailableJson(JsonArray a);

// CLI: `board`, `board radio reset|run`, `board rj45 on|off`, `board link <gpio|-1>`,
// `board eth <sck> <miso> <mosi> <cs> [int] [rst]`.
void command(int argc, char** argv);

}  // namespace board
}  // namespace gw
