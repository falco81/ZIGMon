// ZIGMon ESP32 Gateway - the EFR32 radio chip next to the ESP32 (the SMLIGHT SLZB-06Mg26U's
// EFR32MG26) as a second radio: its reset and boot lines, its UART, what firmware it runs, installing
// a .gbl over its Gecko bootloader, and - when it runs the ZIGMon radio firmware (efr32/) - the BLE
// receiver and transmitter, the raw GFSK radio and the 2.4 GHz energy scan (PROTOCOL.md section 14).
//
// Built only where the board has an EFR32 (GW_WITH_EFR32: the SLZB-06Mg26U profile). The efr32radio
// module (mod_efr32radio.cpp) starts and stops it; while it is stopped the chip is left as the board
// setting says (core_board_hw.h: held in reset by default) and nothing here touches its pins.
//
// Threading: one task ("efr32") owns the pins and the UART. Everything else hands it work through
// the calls below (they lock a mutex of this file's own, never block for the UART, and may be called
// with or without the gateway lock). Advertisements go to the shared BLE scanner (blescan::inject),
// GFSK packets to the Light remotes module (gfskLink()), sweeps into the spectrum.
#pragma once

#include "core_board.h"

#if GW_WITH_EFR32

#include <Arduino.h>
#include <ArduinoJson.h>

#include "efr_boot.h"
#include "efr_link.h"
#include "efr_modes.h"
#include "efr_spectrum.h"
#include "efr_update.h"
#include "lr_radio.h"

namespace gw {
namespace efr32 {

// The wiring of this board's EFR32 (from the profile: core_board.cpp, README section 16)
struct Wiring {
  int8_t tx, rx, rts, cts;   // the ESP32's side: TX goes to the EFR32's RX
  int8_t boot, rst;          // BOOT low at reset = the Gecko bootloader; RESET active low
};
const Wiring& wiring();

enum State : uint8_t {
  S_OFF = 0,        // not started (the module is off)
  S_STARTING,       // reset, pin discovery, looking for our firmware
  S_READY,          // ZIGMon radio answers
  S_FOREIGN,        // another firmware (held in reset again; install ours to use the radio)
  S_BOOTLOADER,     // only the bootloader answers (no application)
  S_FLASHING,       // installing a .gbl
  S_NO_ANSWER,      // nothing answers at all
  S_BRIDGE,         // (radio modes) a Zigbee coordinator / Thread RCP answers: its UART is bridged to TCP (efr32bridge)
  S_ROUTER,         // (radio modes) a Zigbee router image runs on its own (or is assumed to: it says nothing over the UART)
};
// "off", "starting", "ready", "foreign", "bootloader", "flashing", "no_answer", "bridge", "router"
const char* stateName(int s);

// What the efr32radio module wants the chip to do (applied by the task whenever it changes).
struct Want {
  bool bleRx;               // receive BLE advertisements into the shared scanner
  uint8_t bleMask;          // 37/38/39
  uint16_t bleDwellMs;
  int8_t rssiMin;
  uint16_t dedupMs;
  uint8_t nf;
  uint8_t flen[efr::MAX_FILTERS];
  uint8_t fpre[efr::MAX_FILTERS][6];
  bool spectrum;            // sweep the band
  uint8_t sweepStep;        // 1 or 2 MHz (2400..2483); every 4th sweep also the 16 Zigbee centres
  uint16_t sweepDwellUs;
  uint16_t sweepPeriodMs;
  int16_t txDdbm;           // TX power, deci-dBm
  uint8_t antenna;          // (ZIGMon radio 1.0.1) the 2.4 GHz RF path, 0 or 1 (RAIL_ConfigAntenna)
  // (1.5.0, ZIGMon radio 1.1.0: sent only when the radio says it can - INFO's caps) what the submodules ask
  uint16_t zbMask;          // 802.15.4 channels received: bit k - 11 for channel k (0: none)
  uint16_t zbDwellMs;       // per channel, each turn
  bool zbBadFcs;            // frames whose FCS failed too
  uint8_t bleExt;           // bit 0 extended advertising followed, bit 1 the coded PHY too
  int8_t busyDbm;           // the sweeps' busy threshold (0: none)
};
Want defaults();

struct Status {
  // (1.3.2) the UART's layout now: the ESP32 GPIOs of its TX / RX (swapped: a third-party image whose TX is on the EFR32 pin
  // wired to the ESP32's TX - the SLZB-06Mg26U's community images, built for the SLZB-06Mg26)
  bool uartSwapped;
  int8_t uartTx, uartRx;
  State state;
  efr::Firmware firmware;   // what was found
  bool haveInfo;
  efr::Info info;           // the last INFO answer (state READY)
  char bootloader[16];      // the Gecko bootloader's version, when read
  char note[176];           // the last problem, or what is going on
  uint32_t advs, gfsk, sweeps, lost, badFrames, requests, timeouts, resets;
  uint32_t bootRequests, bootTimeouts;   // (1.3.0) while it started (resets, pin discovery): not losses
  uint8_t pins[4];          // the EFR32's UART pins it reported (rx, tx, rts, cts)
  bool drovePins[4];        // which lines the ESP32 drove for pin discovery (tx->rx, rx<-tx, rts, cts)
  // installing
  uint32_t flashTotal, flashSent;
  uint8_t flashKind;        // efr::GblKind
  bool flashOk;
  char flashResult[200];
  uint32_t flashAt;         // unix time of the last install's end (0: none)
  // (1.3.0) the radio firmware updates (efr_update.h): where the install is, what it was, what happened
  char flashPhase[12];      // "writing", "checking", "restoring", "" when none runs
  char flashSource[12];     // "builtin", "upload", "github", "zigmon"
  char flashVersion[12];    // the ZIGMon radio version installed ("" for another firmware)
  char flashFrom[12];       // the ZIGMon radio version that ran before ("" for another firmware)
  bool flashRestored;       // it did not come up: the one before was put back
  // the last good image (kept for the next update to go back to)
  char keptVersion[12];     // "" when none is kept (the built-in one is the fallback then)
  uint32_t keptSize;
  bool keptOnData;          // also on the data partition (survives a restart)
  // (1.3.0) the link test (N pings) and the radio self-test (SELFTEST)
  bool pingRunning;
  efr::PingStats ping;
  uint32_t pingAt;
  bool selfTestRunning, haveSelfTest;
  efr::SelfTest selfTest;
  char selfTestVerdict[160];
  uint32_t selfTestAt;
  // (radio modes, PROTOCOL.md 14.8)
  uint8_t mode;             // efr::Mode the gateway runs the EFR32 in
  uint8_t modeState;        // efr::ModeState: what runs against what the mode wants
  bool cli;                 // a text console answered (a router image's CLI)
  char detail[64];          // what detection read of a foreign firmware: the RCP's version, the NCP's ASH reset code
  uint32_t radioResets;     // "Reset radio" (the RESET line pulsed under the bridge)
  int8_t switchTo;          // a switch of mode going on (its install): the mode, -1 none
  int8_t switchFrom;        // ... and the mode before
  uint32_t zbFrames, extAdvs, rangeEvents;   // (1.5.0) the new receivers' events
};
Status status();
State state();   // (1.5.0) the state alone (status() copies all of it)

bool available();           // built in and the board has the pins
void start(const Want& w);  // the module on: the task starts, the chip boots, our firmware looked for
void stop();                // the module off: the task ends, the chip as the board setting says
bool running();
void setWant(const Want& w);
void redetect();            // reset the chip and look again (the web UI's "Check again")
void readBootloader();      // enter the bootloader, read its banner, boot the application again

// Installing a .gbl: the built-in ZIGMon radio (data = nullptr) or one uploaded (data allocated with
// bigAlloc; taken over and freed here). Checked first (efr::gblCheck): false with err when it is
// refused or the chip is busy. Runs in the task: status().state is S_FLASHING until it ends.
bool install(uint8_t* data, size_t n, String& err);
// (1.3.0) ... saying where it came from ("builtin", "upload", "github", "zigmon"; static strings). The install goes
// through efr::installSafe: a ZIGMon radio image must answer within efr::VERIFY_MS, else the one before goes back.
bool installFrom(uint8_t* data, size_t n, const char* source, String& err);
const uint8_t* builtinImage(size_t* n, const char** version);
// (radio modes, PROTOCOL.md 14.8) The mode, set (the module's setting; the chip is looked at again in it) and read.
void setMode(int mode);
int mode();
// A switch of mode: the mode's image installed (data: the third-party .gbl, bigAlloc, taken over; nullptr for ZIGMon radio:
// the built-in one) and verified by detection (the coordinator must answer ASH, the RCP Spinel). One that does not come up
// gets the one before back (ZIGMon radio: the kept or the built-in one) and the mode ZIGMon radio. False with err when it
// cannot start (checked first: the GBL, the image's kind against the mode).
bool switchMode(int mode, uint8_t* data, size_t n, const char* source, String& err);
// The RESET line pulsed (the chip restarts in the application; the bridge stays, its buffer dropped). False when off.
bool resetRadio(String& err);

// (radio modes) The Zigbee router image's console (efr_router.h), driven by the task one command at a time: a job asked
// (RT_CONSOLE with its line: one line of printable ASCII; its answer only in routerJson, never in the log) - false with err
// when the router does not run, its console does not answer or a job is still running. A refresh asked more often than
// every 15 s is a no-op. routerJson: what the last refresh read (network, children, neighbors, counters), the last action.
// RT_CONSOLE and RT_LISTEN (diagnostics: what the EFR32 sends for 5 s, raw, after a RESET when line is "reset") are taken
// with the console silent too: the admin's way to see what the image says, if anything (a console line that is answered
// makes the console "answering" again).
enum RouterJob : uint8_t { RT_NONE = 0, RT_REFRESH, RT_JOIN, RT_LEAVE, RT_IDENTIFY, RT_CONSOLE, RT_LISTEN };
bool routerRequest(int job, const char* line, String& err);
void routerJson(JsonObject o);

// The ZIGMon radio version answering now ("" when another firmware or nothing runs)
void runningVersion(char* out, size_t cap);
// (1.3.0) N pings and their round trips (the link test), and the radio self-test: started here, the result in status()
bool linkTest(uint16_t n, String& err);
bool radioSelfTest(String& err);

// The spectrum (a copy, under the mutex)
void spectrumJson(JsonObject out, bool waterfall);
void zigbeeNoise(int8_t out[16]);   // channels 11..26, Spectrum::FLOOR where not measured
// (PROTOCOL.md 18.6) the band's quiet floor (Spectrum::quietFloor) and how many sweeps made it - for the Wi-Fi
// sniffer's jamming detector, which takes a value only when the count moved. False: no sweep yet.
bool quietFloor(int8_t* dbm, uint32_t* sweeps);

// (1.5.0) The capabilities of the ZIGMon radio answering (INFO's caps; 0 when none answers yet)
uint16_t caps();
// (1.5.0) What the radio's new receivers caught, in rings the submodules read with their own cursor (start it at 0:
// the first read takes what is there; *lost: what went past the ring before it was read). Never blocks for long.
size_t zbRead(uint32_t* cursor, efr::Zb* out, size_t max, uint32_t* lost = nullptr);
size_t extRead(uint32_t* cursor, efr::AdvExt* out, size_t max, uint32_t* lost = nullptr);
size_t rangeRead(uint32_t* cursor, efr::RangeEv* out, size_t max, uint32_t* lost = nullptr);
// (1.6.1) The active survey: one standard 802.15.4 beacon request on ch (11..26), sent by the task (ZIGMon radio 1.1.4,
// CAP_BEACON_REQ). False with err when the radio cannot; at most one waits, a newer one replaces it.
bool beaconRequest(uint8_t ch, String& err);
// (1.5.0) The range test (ZR_RANGE): mode 0 off, 1 send, 2 answer, 3 listen. Sent by the task; false with err when
// ZIGMon radio does not run or cannot (an older one).
bool range(uint8_t mode, uint8_t ch, uint16_t count, uint16_t intervalMs, const uint8_t id[4], const uint8_t peer[4],
           String& err);
// (1.5.0) the spectrum's busy % (Spectrum::NO_BUSY where not measured)
void zigbeeBusy(uint8_t out[16]);

// BLE advertising from the EFR32: slot 0 for the Light remotes module, 1 for beacons. False when the
// EFR32 cannot do it now (not READY).
bool bleAdvertise(uint8_t slot, const uint8_t* adv, uint8_t n, uint16_t intervalMs, uint16_t count, bool randomAddr,
                  const uint8_t mac[6]);
bool bleAdvStop(uint8_t slot);
bool bleTxReady();

// The Light remotes module's link (lr_radio.h)
lr::GfskLink* gfskLink();

// CLI: `efr32` and its subcommands (the efr32radio module forwards them)
void cliRun(Print& out, int argc, char** argv);

}  // namespace efr32
}  // namespace gw

#endif  // GW_WITH_EFR32
