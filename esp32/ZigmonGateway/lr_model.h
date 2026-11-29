// ZIGMon ESP32 Gateway - the Light remotes module's model (firmware 1.2.0, PROTOCOL.md 11.9): the
// remotes and their zones, learned raw keys, the assumed state of each light, the settings, and
// their NVS records. Portable, unit-tested natively (esp32/tests/test_lightremote.cpp).
//
// These lamps never say what they do: a light's state is ASSUMED - from what the gateway sent and
// from what it heard the lamp's own remote send (the original remote keeps working beside the
// gateway). Relative keys (brightness up/down, warmer/cooler) move the assumed value in steps.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lr_proto.h"

namespace gw {
namespace lr {

static const size_t MAX_REMOTES = 8;
static const size_t MAX_ZONES = 8;
static const size_t MAX_KEYS = 40;
static const size_t ID_LEN = 17;      // [a-z0-9_], 1-16
static const size_t NAME_LEN = 33;
static const size_t ZNAME_LEN = 25;

// ---- the assumed state of one light ------------------------------------------------------------------
enum LMode : uint8_t { LM_WHITE = 0, LM_COLOR, LM_NIGHT };
const char* modeName(int m);          // "white" "color" "night"
enum Source : uint8_t { SRC_NONE = 0, SRC_SENT, SRC_HEARD };
struct Light {
  bool on;
  uint8_t bright;       // 0-100 %
  uint16_t mired;       // MIRED_MIN..MIRED_MAX
  uint16_t hue;         // 0-359
  uint8_t sat;          // 0-100
  uint8_t mode;         // LMode
  uint8_t source;       // what the state last came from
  uint32_t heard;       // Unix s the lamp's own remote was last heard for it (0 = never)
};
Light lightDefaults();
// A key, sent or heard, into a light's assumed state. False when nothing changed.
bool apply(Light* l, const Key& k);
// The step of a relative key.
static const int BRIGHT_STEP = 10;
int ctStep();                         // (MIRED_MAX - MIRED_MIN) / 10

// ---- what a light can do ------------------------------------------------------------------------------
struct Feat {
  bool onoff, toggle, bright, brightStep, ct, ctStep, color, sat, night, white, full, half, modes, pair;
};
// A Mi-Light family's lights.
Feat featOf(int proto);

// ---- learned raw keys -------------------------------------------------------------------------------------
// B_RF002: a key of an SN-RF002 remote (lr_rf002.h): data[0..1] its key, heard only - never sent
enum Backend : uint8_t { B_NRF24 = 0, B_BLE = 1, B_RF002 = 2 };
const char* backendName(int b);       // "nrf24" | "ble" | "rf002"
enum Rate : uint8_t { RATE_1M = 0, RATE_2M = 1, RATE_250K = 2 };
const char* rateName(int r);          // "1M" "2M" "250k"
int parseRate(const char* s);

struct RawKey {
  char id[ID_LEN];
  char name[NAME_LEN];
  char remote[ID_LEN];   // the remote (proto raw) it belongs to
  uint8_t backend;       // Backend
  uint8_t nch;           // nrf24: 1-3 channels
  uint8_t ch[3];
  uint8_t rate;          // nrf24: Rate
  uint8_t aw;            // nrf24: the address width 2-5 (2: the bytes after a preamble-like address)
  uint8_t addr[5];       // nrf24: register order
  uint8_t len;           // payload bytes: nrf24 1-32, ble the advertisement 1-31
  uint8_t data[32];
  int8_t ctr;            // the offset of a counting byte, -1 = none
  uint8_t ctrStep;       // 1-4
  uint8_t zone;          // 0 = all, 1-8
  uint8_t func;          // Op: what it does to the light (OP_NONE: a plain button)
  uint8_t repeats;       // 0 = the module's
  uint8_t ck;            // a checksum recomputed after the counter moves (lr_diag.h Check), 0 = none
  uint8_t ckFrom, ckAt;  // ... over data[ckFrom..ckAt), at ckAt
};
// Funcs a raw key may be given.
bool funcOk(int op);
// "nrf24 ch 9/40/71 1M aw 4 addr 8b257a14 len 13" / "ble 26 bytes"; out at least 64
void keyCode(const RawKey& k, char* out, size_t cap);
// The data to send: the counting byte advanced by `presses` steps (its checksum recomputed).
void keyData(const RawKey& k, uint32_t presses, uint8_t out[32]);
// The NVS record: [ver 1][...] (+ [C5 ck from at] when it has a checksum); false for a bad record.
size_t encodeKey(const RawKey& k, uint8_t* out, size_t cap);
bool decodeKey(const uint8_t* in, size_t n, RawKey* k);
static const size_t KEY_BYTES_MAX = 1 + 3 * (ID_LEN + 1) + NAME_LEN + 16 + 32 + 8 + 4;
// Two captures that are the same key (the counting byte and its checksum aside).
bool sameKey(const RawKey& a, const RawKey& b);

// ---- remotes ------------------------------------------------------------------------------------------------
struct Remote {
  char id[ID_LEN];       // the entity id part: lightremote.<id>_<zone>
  char name[NAME_LEN];
  uint8_t proto;         // Proto (P_RAW: its keys are learned)
  uint32_t rid;          // the remote's id: Mi-Light 16 bits, a BLE lamp 32 bits; 0 for raw
  uint8_t variant;       // P_BLE: the encoding variant (lr_ble.h)
  uint8_t zones;         // 1..caps.zones
  bool all;              // a light for "all zones" (zone 0) too
  bool cloned;           // its id is the original remote's (rid read-only)
  uint8_t repeats;       // 0 = the module's
  uint8_t seq;           // the next sequence number
  uint8_t tlen;          // a packet heard from the real remote (unscrambled), its template
  uint8_t tmpl[9];
  char zname[MAX_ZONES][ZNAME_LEN];   // "" = "<name> <n>"
  uint8_t xid[10];       // P_RF002: the remote's 10-byte ID (rid: a hash of it); never a rolling code
};
Remote remoteDefaults();
size_t encodeRemote(const Remote& r, uint8_t* out, size_t cap);
bool decodeRemote(const uint8_t* in, size_t n, Remote* r);
static const size_t REMOTE_BYTES_MAX = 24 + ID_LEN + NAME_LEN + MAX_ZONES * ZNAME_LEN + 11;
// nullptr when r is fine, else why (the key first: "zones: 1 to 4").
const char* checkRemote(const Remote& r);
// The zone's light id part: "<id>_<n>", "<id>_all" for zone 0; out at least ID_LEN + 5.
void lightId(const Remote& r, uint8_t zone, char* out, size_t cap);
// The zone's name: its own, else "<name> <n>" / "<name> all".
void zoneName(const Remote& r, uint8_t zone, char* out, size_t cap);
// The remote id as text: "0x1a2b" (a BLE lamp's: "0x1a2b3c4d"); parsed from "0x1a2b", "1a2b"
// (four or eight hex digits are hex) or decimal. Mi-Light: 1-0xfffe; a BLE lamp: 1-0xfffffffe.
void ridText(uint32_t rid, char out[12]);
bool parseRid(const char* s, uint32_t* out);
bool ridOk(int proto, uint32_t rid);
// A fresh id of our own from a random number (never 0 or all ones), 16 or 32 bits by family.
uint32_t newRid(int proto, uint32_t random);

// The features of a raw remote's zone: what its keys can do (a key of zone 0 counts for every zone).
Feat featRaw(const RawKey* keys, size_t n, const char* remote, uint8_t zone);
// The key for an op on a raw remote's zone (its own zone first, then zone 0), -1 when none.
int rawKeyFor(const RawKey* keys, size_t n, const char* remote, uint8_t zone, uint8_t op);

// ---- settings ---------------------------------------------------------------------------------------------------
struct Settings {
  bool enabled;          // off by default (PROTOCOL.md 11.1)
  bool nrf;              // the nRF24L01+ on SPI
  bool ble;              // the ESP32's own BLE radio
  int8_t sck, miso, mosi, csn, ce, irq;
  uint8_t pa;            // 0 min, 1 low, 2 high (default), 3 max
  uint8_t repeats;       // packets per command, 1-100 (default 20)
  bool report;           // lr_received events
};
Settings settingsDefaults();
// (1.3.0) The defaults on a board: one without a free GPIO header (board::gpioProblem, the SLZB-06Mg26U)
// gets the BLE backend on, the nRF24 off and no pins at all - nothing is claimed until the user sets them.
Settings settingsDefaults(bool freeGpio);
const char* checkSettings(const Settings& s, char* buf, size_t cap);
// The pins s uses with their roles; shared[i]: a bus line another SPI module may share.
size_t settingsPins(const Settings& s, int8_t pins[6], const char* roles[6], bool inputs[6], bool shared[6]);

}  // namespace lr
}  // namespace gw
