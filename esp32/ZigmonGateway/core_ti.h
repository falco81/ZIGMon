// ZIGMon ESP32 Gateway - (1.8.0) the TI CC2652P next to the ESP32 (the SMLIGHT SLZB-06U's radio): its RESET and
// bootloader (FLASH) lines, its UART, what runs on it (a Z-Stack coordinator, a router, nothing), installing an image over
// its ROM bootloader, and the coordinator's UART bridged to TCP 6638 for Zigbee2MQTT / ZHA (adapter "zstack").
//
// Built only where the board has one (GW_WITH_TI: the SLZB-06U profile). The tiradio module (mod_tiradio.cpp) starts and
// stops it; while it is stopped the chip is left as the board setting says (held in reset by default) and nothing here
// touches its pins.
//
// What runs is found by looking (detect): the ROM bootloader first (the chip, its IEEE address, the first 64 KB's CRC-32:
// the image's fingerprint - a router says nothing over the UART, so this is how it is told), then the application: a
// coordinator answers SYS_PING. An install is checked before anything is erased (ti::imageCheck: never an image that
// locks the bootloader out), written, CRC-checked by the ROM, and the radio looked at again; the bootloader is in ROM, so
// a failed install can always be done again.
//
// Threading: one task ("tiradio") owns the pins and the UART; everybody else hands it work through the calls below (a mutex
// of this file's own; they never wait for the UART).
#pragma once

#include "core_board.h"

#if GW_WITH_TI

#include <Arduino.h>
#include <ArduinoJson.h>

#include "ti_proto.h"

namespace gw {
namespace tiradio {

struct Wiring {
  int8_t tx, rx;      // the ESP32's side: TX goes to the CC2652P's RX
  int8_t bsl, rst;    // the bootloader's backdoor line (low at reset: the ROM bootloader) and RESET, both active low
};
const Wiring& wiring();

enum State : uint8_t {
  S_OFF = 0,        // not started
  S_LOOKING,        // reset, the bootloader asked, the application asked
  S_RUNNING,        // what the mode wants runs (a coordinator bridged, a router left to run)
  S_NEEDS_IMAGE,    // another firmware runs: install the mode's image (held in reset meanwhile)
  S_EMPTY,          // the flash is empty: install an image
  S_FLASHING,       // an install runs
  S_NO_ANSWER,      // neither the bootloader nor a firmware answers
};
const char* stateName(int s);   // "off", "looking", "running", "needs_image", "empty", "flashing", "no_answer"
static_assert(S_OFF == 0 && S_LOOKING == 1 && S_FLASHING == 5, "ti::efrModeState() takes these numbers");

// An image the gateway knows by its fingerprint (the first 64 KB's CRC-32): the pinned ones of firmware.json and what it
// installed itself. The module sets them.
struct Known {
  uint32_t fingerprint;
  uint8_t mode;          // ti::Mode
  char label[48];        // "Z-Stack router 20250403 (64 children)"
};
static const size_t KNOWN_MAX = 24;   // (1.10.5) the built-in images and the 4 an install kept; was 12, one too few
void setKnown(const Known* k, size_t n);

struct Status {
  State state;
  uint8_t mode;            // ti::Mode wanted
  uint8_t modeState;       // ti::ModeState
  uint8_t found;           // ti::Found
  bool haveChip;
  ti::Chip chip;
  uint8_t ieee[8];
  bool haveFingerprint;
  uint32_t fingerprint;
  char image[48];          // what the fingerprint is (a Known's label), "" when not known
  bool haveZnp;
  ti::ZnpVersion znp;
  char znpText[40];        // "Z-Stack 3.x.0 20250321"
  bool haveRcp;            // (Thread) an OpenThread RCP answered Spinel
  char rcpText[64];        // its NCP version string
  char note[160];          // the last problem, or what is going on
  uint32_t lookedAt;       // unix time of the last look
  uint32_t looks, resets, bslRetries;
  // installing
  uint32_t flashTotal, flashSent;
  char flashPhase[12];     // "erasing", "writing", "checking", "looking", ""
  char flashSource[12];    // "github", "upload", "zigmon"
  char flashLabel[48];     // what is being installed
  bool flashOk;
  char flashResult[160];
  uint32_t flashAt;        // unix time of the last install's end (0: none)
  // the last image this gateway installed and saw run: its fingerprint, for the module to keep (setKnown)
  uint32_t installedFp;
  uint8_t installedMode;
  char installedLabel[48];
  uint32_t installedGen;   // +1 at each one
};
Status status();
State state();

bool available();          // built in and the board has the pins
void start(int mode);      // the module on: the task starts and looks
void stop();               // the module off: the task ends, the chip as the board setting says
bool running();
void setMode(int mode);    // looked at again in the new mode
int mode();
void redetect();           // look again (the page's "Check again")
bool resetRadio(String& err);   // the RESET line pulsed (the coordinator restarts; the bridge's buffer dropped)
// (1.9.0) ZIGMon radio runs and its UART is the ZIGMon radio client's (core_efr32, the efr32radio module): it may start.
// Anything that needs the pins again (a look, an install, a reset, the module off) stops that client first.
bool zigmonHanded();
// (1.10.0) the UART is the client's: ZIGMon radio, or ZIGMon's Z-Stack router build whose console answers (the client reads
// its network, children and neighbours and drives its actions: the same router cards as the EFR32's). handedMode: the
// ti::Mode handed (ti::MODE_OFF: none).
bool handed();
int handedMode();

// An install: data (bigAlloc, taken over and freed here) of n bytes - a whole-flash binary, or Intel hex (converted here).
// Checked first; false with err when refused or busy. mode: what it is (ti::Mode; the mode is set to it once it is in).
bool install(uint8_t* data, size_t n, int mode, const char* source, const char* label, String& err);

// CLI: `ti` and its subcommands (the tiradio module forwards them)
void cliRun(Print& out, int argc, char** argv);

}  // namespace tiradio
}  // namespace gw

#endif  // GW_WITH_TI
