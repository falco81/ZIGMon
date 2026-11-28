// ZIGMon ESP32 Gateway - learned IR and 433 MHz codes: what is stored and how (firmware 1.1.0).
// Portable, unit-tested natively (esp32/tests/test_irrf.cpp); no library types in here.
//
// An IR code is one of three kinds:
//   proto  a protocol the library decodes (NEC, SONY, RC5, SAMSUNG, ...): name, bits, value;
//   state  an AC remote's whole state (GREE, DAIKIN, ...): name and the state bytes (<= 53);
//   raw    an unknown protocol: the marks and spaces, packed (packRaw) and capped.
// A 433 MHz code is rc-switch's: protocol, bits, value, pulse length.
//
// Raw timings are packed one of two ways, whichever is smaller:
//   dict    [1][nb][nb x u16 LE µs][u16 count][a nibble per timing, high nibble first]: the
//           timings are clustered (each within ~15 % of its cluster) into at most 15 values. A
//           remote's code uses 3-6 different lengths, so a 100-timing TV code takes ~60 bytes.
//   varint  [2][u16 count][each timing in 8 µs units, LEB128]: when there are more clusters.
// Unpacked, every timing is within 15 % + 40 µs of what was captured (IR receivers and decoders
// tolerate 25 %+). Codes longer than RAW_MAX timings, or packing to more than RAW_BYTES_MAX
// bytes, are refused: an AC remote's long frames belong to its protocol (state), not raw.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace irrf {

// ---- raw timings -------------------------------------------------------------------------------
static const size_t RAW_MAX = 400;          // marks and spaces in one raw code
static const size_t RAW_BYTES_MAX = 256;    // its packed form
static const uint32_t RAW_US_MAX = 65000;   // one mark or space (longer = a gap, the code ended)
static const size_t RAW_BUCKETS = 15;
enum RawFormat : uint8_t { RAW_DICT = 1, RAW_VARINT = 2 };

// Packs n timings (µs) into out[cap]. Returns the bytes written, or 0 with *why.
size_t packRaw(const uint16_t* us, size_t n, uint8_t* out, size_t cap, const char** why);
// Unpacks into us[cap]. Returns the number of timings, 0 for bad data (or more than cap).
size_t unpackRaw(const uint8_t* in, size_t len, uint16_t* us, size_t cap);
// The number of timings in packed data without unpacking (0 if bad).
size_t rawCount(const uint8_t* in, size_t len);
// A 32-bit FNV-1 hash of a raw code's shape: each timing compared with the one two after it
// (shorter, about the same, longer). A capture and its packed copy hash the same. It is the value
// an ir_received event reports for an unknown protocol.
uint32_t rawHash(const uint16_t* us, size_t n);
// Same count and every timing within 25 % (or 150 µs) of the other's.
bool rawSimilar(const uint16_t* a, size_t na, const uint16_t* b, size_t nb);

// ---- IR codes ----------------------------------------------------------------------------------
enum Kind : uint8_t { K_NONE = 0, K_PROTO = 1, K_STATE = 2, K_RAW = 3 };
static const size_t PROTO_LEN = 24;         // the library's protocol name ("SAMSUNG", "MITSUBISHI_AC")
static const size_t STATE_MAX = 53;         // IRremoteESP8266's kStateSizeMax
static const size_t DATA_MAX = RAW_BYTES_MAX;
static const uint8_t KHZ_DEFAULT = 38;

struct IrCode {
  uint8_t kind;
  uint8_t khz;             // raw: the carrier to send it with
  uint16_t bits;           // proto: bits; state: bits (8 x bytes)
  uint64_t value;          // proto
  char proto[PROTO_LEN];   // proto, state: the library's name; raw: ""
  uint16_t len;            // state: bytes; raw: packed bytes
  uint8_t data[DATA_MAX];
};
void clearCode(IrCode* c);
// The same code: proto, bits and value; the same state bytes; raw codes of similar timings.
bool sameCode(const IrCode& a, const IrCode& b);
// A protocol name as the library spells it: [A-Z0-9_], 2-23 characters.
bool protoNameOk(const char* s);

// Text form, used by GET/POST /zigmon/v1/config (the "buttons" list) and the web UI:
//   proto  "NEC:32:0x20DF10EF"
//   state  "GREE:state:<hex of the bytes>"
//   raw    "raw:38:#97"      (97 timings, kept as stored: raw codes are learned, not typed)
void codeText(const IrCode& c, char* out, size_t cap);
// Parses the forms above, plus "raw:<kHz>:<µs>,<µs>,..." (a raw code typed in). A "raw:...#..."
// text sets *keep (the caller keeps the stored code) and returns true without filling c.
bool parseCode(const char* s, IrCode* c, bool* keep, const char** why);

// ---- IR buttons (NVS records) ------------------------------------------------------------------
static const size_t ID_LEN = 17;            // [a-z0-9_], 1-16: the entity is ir.<id>
static const size_t NAME_LEN = 33;
static const size_t GROUP_LEN = 25;         // the "remote" a button belongs to ("" = none)
bool idOk(const char* s);                   // [a-z0-9_], 1-16
struct IrButton {
  char id[ID_LEN];
  char name[NAME_LEN];
  char remote[GROUP_LEN];
  uint8_t repeat;          // extra repeats when sent (0-5)
  IrCode code;
};
// [ver 1][kind][khz][repeat][bits u16][value u64][id][name][remote][proto] (each u8 length +
// bytes) [len u16][data]. Returns the bytes written, 0 if cap is too small.
size_t encodeButton(const IrButton& b, uint8_t* out, size_t cap);
bool decodeButton(const uint8_t* in, size_t len, IrButton* b);
static const size_t BUTTON_BYTES_MAX = 18 + ID_LEN + NAME_LEN + GROUP_LEN + PROTO_LEN + DATA_MAX;

// ---- 433 MHz codes -----------------------------------------------------------------------------
static const uint8_t RF_PROTO_MAX = 12;     // rc-switch 2.6.4 knows protocols 1-12
struct RfCode {
  uint8_t proto;           // 1..RF_PROTO_MAX
  uint8_t bits;            // 1..32
  uint16_t pulse;          // µs, 50..2000
  uint32_t value;
};
bool rfValid(const RfCode& c, const char** why);
// "1:24:5393:350"  (protocol:bits:value:pulse; the value decimal as rc-switch prints it)
void rfText(const RfCode& c, char* out, size_t cap);
// The form above; the value may also be 0x-hex. The pulse may be left out (the protocol's).
bool rfParse(const char* s, RfCode* c, const char** why);
// Protocol, bits and value equal (the measured pulse length varies from press to press).
inline bool rfSame(const RfCode& a, const RfCode& b) {
  return a.proto == b.proto && a.bits == b.bits && a.value == b.value;
}
// rc-switch's nominal pulse length of a protocol (350 for protocol 1), 0 if unknown.
uint16_t rfDefaultPulse(uint8_t proto);

enum RfKind : uint8_t { RK_BUTTON = 0, RK_SWITCH = 1, RK_SENSOR = 2 };
const char* rfKindName(uint8_t k);           // "button" | "switch" | "sensor"
int rfParseKind(const char* s);              // -1 if unknown
static const uint16_t HOLD_DEFAULT_S = 5, HOLD_MAX_S = 3600;
struct RfEntry {
  char id[ID_LEN];
  char name[NAME_LEN];
  uint8_t kind;
  RfCode on;               // button: its code; switch: on; sensor: the code it sends
  RfCode off;              // switch only
  uint16_t holdS;          // sensor: true this long after the code (1..HOLD_MAX_S)
};
size_t encodeRf(const RfEntry& e, uint8_t* out, size_t cap);
bool decodeRf(const uint8_t* in, size_t len, RfEntry* e);
static const size_t RF_BYTES_MAX = 2 + 2 + ID_LEN + NAME_LEN + 2 * 8 + 2;

}  // namespace irrf
}  // namespace gw
