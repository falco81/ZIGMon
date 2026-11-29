// ZIGMon ESP32 Gateway - the Light remotes module's IKK / EYLM SN-RF002 remote ("2.4G Smart Light Remote"),
// RECEIVE ONLY (firmware 1.3.0, PROTOCOL.md 11.9.6). Portable: unit-tested natively
// (esp32/tests/test_lightremote.cpp).
//
// What the remote sends (found by a user with an nRF24L01+ on the gateway's own hardware):
//   GFSK 1 Mbps, the standard 0x55/0xAA preamble, a 4-byte address / sync word 41 44 29 54 (first byte first on
//   the air; the same for every remote of the family as far as is known - a setting, in case one differs),
//   hopping over the nRF24 channels 12, 28, 44, ... 124 (2412 + 16 k MHz; a press is heard on any one of them),
//   then 18 bytes:
//     0-9    the remote's ID (constant per remote)
//     10-11  the key (command)
//     12-16  a 40-bit rolling code: new at every press, the same in the repeats of one press (~9 ms apart)
//     17     0x40
// The lamp REJECTS any rolling code it has seen (a frame echoed back within milliseconds is ignored), and new
// codes need the remote's unknown algorithm and key: a gateway can follow the remote (who pressed what) but
// can never send as it. So the module never sends for this family, and never keeps the rolling code: a frame
// is reduced to its ID, its key and a hash of the rolling code that only groups the repeats of one press
// (in RAM, for REPEAT_MS) - nothing of it is stored, logged or reported.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lr_proto.h"

namespace gw {
namespace lr {
namespace rf002 {

static const uint8_t SYNC_DEFAULT[4] = {0x41, 0x44, 0x29, 0x54};
static const uint8_t AW = 4;
static const uint8_t FRAME_LEN = 18;
static const uint8_t ID_BYTES = 10, CMD_AT = 10, ROLL_AT = 12, ROLL_BYTES = 5, TAIL_AT = 17, TAIL = 0x40;
static const uint8_t N_HOP = 8;
inline uint8_t hopChannel(uint8_t i) { return (uint8_t)(12 + 16 * (i % N_HOP)); }
bool isHopChannel(uint8_t ch);
static const uint32_t REPEAT_MS = 150;     // repeats of one press: the same rolling code within this of the last
static const uint32_t PARK_MS = 1500;      // the receiver stays on one channel of the hop set this long

// The nRF24 listening address (register order: least significant byte first) of a sync word as it is sent.
void address(const uint8_t sync[4], uint8_t out[5]);
// "41442954" <-> the 4 bytes; false for anything but 8 hex digits
void syncText(const uint8_t sync[4], char out[9]);
bool parseSync(const char* s, uint8_t out[4]);

struct Frame {
  uint8_t id[ID_BYTES];
  uint16_t cmd;            // byte 10 high, byte 11 low
  uint32_t rollHash;       // a hash of the rolling code: only to group the repeats of one press
};
// A received payload (FRAME_LEN bytes at least, the bytes after the sync word) as a frame: false when it is not
// one (too short, byte 17 not 0x40, an ID of all zeros or all ones - noise).
bool parse(const uint8_t* d, size_t n, Frame* out);
// A frame's payload (for the tests and the webmock: they make up IDs and rolling codes).
void build(const uint8_t id[ID_BYTES], uint16_t cmd, const uint8_t roll[ROLL_BYTES], uint8_t out[FRAME_LEN]);

// The ID as 20 hex digits (lower case) and back.
void idText(const uint8_t id[ID_BYTES], char out[2 * ID_BYTES + 1]);
bool parseId(const char* s, uint8_t out[ID_BYTES]);
uint32_t idHash(const uint8_t id[ID_BYTES]);
// The key as "3222" and back
void cmdText(uint16_t cmd, char out[5]);
bool parseCmd(const char* s, uint16_t* out);

// The repeats of one press as ONE press: fresh() is true for the first frame of a press, false for a repeat
// (the same ID, key and rolling code, within REPEAT_MS of the previous frame of it). A few remotes at once.
struct Presses {
  struct Last {
    uint32_t idh, rollHash, at;
    uint16_t cmd;
    bool used;
  };
  Last l[4];
  void reset();
  bool fresh(const Frame& f, uint32_t nowMs);
};

// Where the receiver listens: one channel of the hop set at a time (a press is heard on any of them), the next
// one every PARK_MS - unless a frame came on this one in the last STAY_MS (it stays where the remote is heard;
// a channel under a busy Wi-Fi is left again).
static const uint32_t STAY_MS = 30000;
struct Park {
  uint8_t i;
  uint32_t at, heardAt;
  bool heardAny;
  void reset(uint32_t nowMs);
  uint8_t channel(uint32_t nowMs);    // the channel to listen on now (it moves on by itself)
  void heard(uint32_t nowMs);         // a frame on the current one
};

// ---- the keys: named by pressing each once ("Name the keys") -------------------------------------------------
static const size_t KEYNAME_LEN = 25;     // [a-z][a-z0-9_]{0,23}: the press as ZIGMon's rules see it
static const size_t MAX_LEARN = 24;
bool keyNameOk(const char* s);
// The user's own key set of this remote, in the order the flow asks for them.
extern const char* const KEY_SET[];
extern const size_t N_KEY_SET;
// What a key so named does to the lamp (its assumed state): on/off (a_on .. d_off: of zone 1-4), full, half,
// sun (white), night, up/down (brightness), left/right (warmer/cooler); OP_NONE for any other name.
void funcOf(const char* name, uint8_t* op, uint8_t* zone);
// The word of a key not named yet: "key_3222".
void unnamed(uint16_t cmd, char out[KEYNAME_LEN]);

enum LearnRes : uint8_t { LR_IDLE = 0, LR_NAMED, LR_TAKEN, LR_DONE };
struct Learner {
  bool active;
  uint8_t n, i;                       // names, the one asked for now
  char names[MAX_LEARN][KEYNAME_LEN];
  uint16_t cmd[MAX_LEARN];
  bool have[MAX_LEARN];
  char taken[KEYNAME_LEN];            // LR_TAKEN: the name the key already has
  void reset();
  // the names to ask for (bad ones and doubles left out); false when none is left
  bool begin(const char* const* nm, size_t count);
  // a press of cmd: the current name gets it (LR_NAMED, or LR_DONE after the last), unless a name of this round
  // already has that key (LR_TAKEN: taken says which; the same name is asked for again)
  uint8_t press(uint16_t cmd);
  void skip();                        // the current name stays unnamed (the next one is asked for)
  const char* current() const;        // nullptr when done / idle
};

}  // namespace rf002
}  // namespace lr
}  // namespace gw
