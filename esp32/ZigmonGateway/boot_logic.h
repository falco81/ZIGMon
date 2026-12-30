// ZIGMon Gateway - boot crumbs and rescue mode (core_bootcrumb.cpp). Portable, unit-tested in esp32/tests/test_boot.cpp.
//
// Each step of setup() and loop() leaves a crumb (its stage number) in memory that survives a watchdog reset (the
// Pico 2 W: the watchdog's scratch registers). A start after a crash or a watchdog reset reads where the last one
// stopped; two such starts in a row that stopped at the same stage make the next start skip that stage and what
// needs it (rescue mode): the USB console stays alive to look and repair. A power cycle or a restart that was asked
// for starts normally again.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace bootcrumb {

// The stages, in setup()'s order, then loop()'s. A setup stage's bit (1 << stage) is its bit in the skip mask, so the
// setup stages stay below 32.
enum Stage : uint8_t {
  S_NONE = 0,
  S_EARLY,      // board::earlyInit
  S_LED,        // ledEarlyOff (reads the LED's settings: the file system's first mount)
  S_MEM,        // mem::begin
  S_SERIAL,     // Serial.begin and the wait for the host
  S_LOG,        // lockInit, log::begin, the banner
  S_CONFIG,     // config::begin (NVS)
  S_HEALTH,     // health::begin (safe mode's count)
  S_WIFIMULTI,  // wifimulti::begin
  S_DATAFS,     // datafs::begin
  S_BOARD,      // board::begin
  S_CORE2,      // core2hw::begin
  S_OTA,        // ota::begin
  S_GHUPDATE,   // ghupdate::begin
  S_EVENTS,     // events::begin
  S_AUTH,       // auth::begin
  S_WORKER,     // worker::begin
  S_ANNOUNCE,   // announce::begin
  S_MODULES,    // registerModules, registry::beginAll (Bluetooth)
  S_FALLBACK,   // fallback::begin
  S_NET,        // net::begin (Wi-Fi)
  S_CERT,       // cert::ensure (the key pair made on the first start)
  S_HTTPS,      // https::begin
  S_CLI,        // cli::begin
  S_SETUP_LAST = S_CLI,
  S_L_CLI = 32, // loop(): each step
  S_L_NET,
  S_L_BOARD,
  S_L_OTA,
  S_L_MODULES,
  S_L_CORE2,
  S_L_FALLBACK,
  S_L_HEALTH,
  S_L_DATAFS,
  S_L_ANNOUNCE,
  S_L_DEFERRED,
  S_L_MEM,
  S_L_IDLE,
  S_COUNT
};

const char* stageName(uint8_t s);   // "net::begin (Wi-Fi)", "loop: network"...; "?" for an unknown number
const char* stageKey(uint8_t s);    // "net", "loop.net"...: for JSON
bool isSetupStage(uint8_t s);
// The setup stage a loop stage belongs to (S_L_NET -> S_NET); a setup stage itself; S_NONE when none (the CLI's loop,
// idle: a crash there was another task's, nothing in particular to skip).
uint8_t owner(uint8_t s);
// The skip mask when stage s is skipped: s and every stage that needs it. 0: s is never skipped (the console's own
// stages, the banner).
uint32_t skipMaskFor(uint8_t s);

static const uint8_t RESCUE_AFTER = 2;   // starts in a row that stopped at the same stage

enum StartKind : uint8_t { SK_POWER = 0, SK_SOFTWARE, SK_CRASH };   // how the last start ended

// What survives the reset: two 32-bit words. w0: 0xB0 magic (8 bits), the stage reached (8), the stage the last
// stopped start stopped at (8), that count (4), flags (4); w1: the skip mask.
struct Crumbs {
  uint8_t cur = S_NONE;        // the stage this start is in
  uint8_t lastStop = S_NONE;   // the stage the last crashed start stopped at
  uint8_t repeat = 0;          // how many crashed starts in a row stopped there
  uint32_t skip = 0;           // stages skipped (rescue mode when not 0)
};
static const uint32_t MAGIC = 0xB0u;
uint32_t packW0(const Crumbs& c);
bool unpack(uint32_t w0, uint32_t w1, Crumbs* out);   // false: not ours (power-on, another program)

struct Decision {
  Crumbs now;                  // to be written back at once (cur = S_NONE)
  uint8_t stoppedAt = S_NONE;  // where the last start stopped (a crash or a watchdog), else S_NONE
  uint8_t repeat = 0;          // how many starts in a row stopped there
  bool rescue = false;         // something is skipped
  uint32_t newlySkipped = 0;   // added to the skip mask by this start
};
// From what the last start left (valid: unpack() took it) and how it ended.
Decision onStart(bool valid, const Crumbs& last, StartKind kind);

// The skipped stages' names, comma-separated, into buf.
void skippedNames(uint32_t mask, char* buf, size_t n);

}  // namespace bootcrumb
}  // namespace gw
