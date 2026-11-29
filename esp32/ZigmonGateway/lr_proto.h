// ZIGMon ESP32 Gateway - the Light remotes module's radio formats (firmware 1.2.0, PROTOCOL.md 11.9).
// Portable (no Arduino, no RF24, no NimBLE): unit-tested natively (esp32/tests/test_lightremote.cpp).
//
// 1. Mi-Light / LimitlessLED 2.4 GHz remotes. Their radio chip is a PL1167 (LT8900): GFSK at
//    1 Mbps, a preamble, a 32-bit sync word, a 4-bit trailer, the packet (a length byte, the bytes,
//    a CRC-16), every byte least significant bit first. An nRF24L01+ hears and sends the same
//    frame when its address is the sync word with each byte's bits reversed, CRC and auto-ack are
//    off and its payload is the rest, bit-reversed and shifted by the trailer's 4 bits. The remote
//    families differ in the sync word, the three channels and the packet:
//      rgbw   (FUT096 older / FUT095 style)  7 bytes  B0 id id colour bright|zone key seq
//      cct    (FUT007 / FUT091 v1)            7 bytes  5A id id zone key seq seq
//      rgb    (the RGB-only remote)           6 bytes  A4 id id colour key seq
//      rgb_cct (FUT092 / FUT096 RGB+CCT), fut089 (8 zones), fut091 (CCT v2): 9 bytes, "V2":
//             key type id id cmd arg seq zone check, bytes 1-8 scrambled with the key byte.
//    The layouts, command numbers, sync words, channels, the V2 scrambling (an xor key made from
//    byte 0 and a table of per-byte offsets) and the checksum follow the community's public
//    descriptions of these remotes (the LimitlessLED v4/v6 documentation and the formats the
//    esp8266_milight_hub / openmili projects document); this file is our own implementation of
//    them. The test vectors in tests/test_lightremote.cpp come from this description, not from
//    captures: a cloned remote also keeps the last packet heard as a template (lr_model.h), so
//    bytes this description gets wrong are taken from the real remote.
// 2. Unknown 2.4 GHz remotes (the sniffer): an nRF24 with a 2-byte address that matches the
//    preamble hears everything on a channel ("promiscuous" mode); classify() looks in such a
//    capture for a PL1167 frame of a known family, an XN297 frame (its preamble 71 0F 55; the
//    bytes after it descrambled with the XN297's published table, the payload's bit-reversed) or a Nordic Enhanced
//    ShockBurst frame (3-5 byte address, 9-bit control field, CRC-16/CCITT over the bits).
// 3. BLE-advertisement lamp remotes: bleFamily() recognises the common header bytes; such a
//    remote is learned and replayed raw (lr_model.h), its counter advanced when one is found.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace lr {

uint8_t rev8(uint8_t b);

// PL1167's CRC: CRC-16 with the polynomial 0x1021 taken least significant bit first (0x8408),
// start 0xFFFF, no final xor (CRC-16/MCRF4XX), over the length byte and the packet.
uint16_t crcPl(const uint8_t* p, size_t n);
// Nordic's: CRC-16/CCITT-FALSE (0x1021, start 0xFFFF, MSB first) over `bits` bits of p.
uint16_t crcEsbBits(const uint8_t* p, size_t bits);

// ---- the remote families ----------------------------------------------------------------------
// (P_BLE: a BLE-advertisement lamp, its encoding variant kept per remote: lr_ble.h)
// (1.3.0) P_RF002: the IKK / EYLM SN-RF002 remote - receive only (a rolling code with anti-replay: lr_rf002.h)
enum Proto : uint8_t { P_NONE = 0, P_RGB_CCT, P_RGBW, P_CCT, P_FUT089, P_FUT091, P_RGB, P_BLE, P_RAW, P_RF002, P_COUNT };
const char* protoName(int p);    // "milight_rgb_cct", ... "raw"
const char* protoLabel(int p);   // "Mi-Light RGB+CCT (FUT092/FUT096)"
int parseProto(const char* s);   // -1 if unknown
bool isMilight(int p);

struct Radio {
  uint16_t sync0, sync3;   // the PL1167 sync word (registers 36 and 39)
  uint8_t ch[3];           // the PL1167 channels the remote sends on (2402 + n MHz: the nRF24's n + 2, dg::plToNrf)
  uint8_t len;             // packet bytes (without the length byte and the CRC)
};
// The radio of a Mi-Light family (rgb_cct, fut089 and fut091 share one); nullptr for others.
const Radio* radioOf(int p);
static const int N_RADIOS = 4;   // distinct radios: rgb_cct/fut089/fut091, rgbw, cct, rgb
const Radio* radioAt(int i);
int radioProtoAt(int i);          // the family a radio's packets are tried as first

// What a family can do.
struct Caps {
  uint8_t zones;           // 4, or 8 (fut089); 1 (rgb); a raw remote: up to 8
  bool brightAbs;          // brightness set directly (else in steps: cct)
  bool ct;                 // a colour temperature
  bool ctAbs;
  bool color;              // hue
  bool sat;                // saturation
  bool night, white;       // a night mode; white (an RGB lamp's white)
  bool modes;              // effect modes (next/speed)
};
Caps capsOf(int p);

// ---- PL1167 frames on an nRF24 ---------------------------------------------------------------
// The nRF24's address for a radio, in register order (least significant byte first, as RF24's
// openReadingPipe/openWritingPipe take it): 4 bytes.
static const uint8_t PL_AW = 4;
void plAddress(const Radio& r, uint8_t out[5]);
// The bytes of the nRF24 payload a frame takes: the trailer, the length byte, the packet, the CRC.
size_t plFrameLen(const Radio& r);
// The packet (r.len bytes) into the nRF24's payload; returns its length (<= 32).
size_t plWrap(const Radio& r, const uint8_t* pkt, uint8_t* out, size_t cap);
// The nRF24's payload back into the packet: false when the length byte or the CRC is wrong.
bool plUnwrap(const Radio& r, const uint8_t* rx, size_t n, uint8_t* pkt);

// ---- Mi-Light packets -------------------------------------------------------------------------
// A command as the packet carries it, unscrambled.
struct Msg {
  uint8_t proto;           // Proto
  uint16_t id;             // the remote's id
  uint8_t zone;            // 0 = all, 1-4 (1-8 fut089)
  uint8_t cmd;             // the family's key / command byte
  uint8_t arg;             // V2: the argument; rgbw: the brightness code; rgb/rgbw: the colour
  uint8_t arg2;            // rgbw: the colour byte
  uint8_t seq;
  uint8_t key;             // V2: byte 0 (the scrambling key)
};
// The packet bytes of m (scrambled for V2), radioOf(m.proto)->len of them. 0 for a bad proto.
size_t encode(const Msg& m, uint8_t* out, size_t cap);
// A packet of a family's radio as a message: the family is told by the packet's type byte (so a
// V2 packet says which of rgb_cct/fut089/fut091 it is). False for a packet of no family.
bool decode(const uint8_t* pkt, size_t n, Msg* out);
// The same against a template (tmpl: an unscrambled packet heard from the real remote): where
// the real remote repeats a field the command does not set (rgbw/rgb: the colour, rgbw: the
// brightness) or a byte this description only guesses (cct: the last byte), the template's.
size_t encodeLike(const Msg& m, const uint8_t* tmpl, size_t tlen, uint8_t* out, size_t cap);
// V2 scrambling (exposed for the tests).
uint8_t v2XorKey(uint8_t key);
void v2Encode(uint8_t pkt[9]);   // in place: bytes 1-7 scrambled, byte 8 the checksum
bool v2Decode(uint8_t pkt[9]);   // in place; false when the checksum is wrong

// ---- what a key means -------------------------------------------------------------------------
enum Op : uint8_t {
  OP_NONE = 0, OP_ON, OP_OFF, OP_TOGGLE, OP_BRIGHT, OP_BRIGHT_UP, OP_BRIGHT_DOWN, OP_CT, OP_WARMER, OP_COOLER,
  OP_HUE, OP_SAT, OP_NIGHT, OP_WHITE, OP_MODE, OP_SPEED_UP, OP_SPEED_DOWN, OP_FULL, OP_HALF, OP_PAIR, OP_UNPAIR,
  OP_COUNT
};
const char* opName(int op);      // "on", "bright_up", ...
int parseOp(const char* s);

// A decoded message as what it does: op, zone, value (OP_BRIGHT 0-100, OP_CT mired, OP_HUE 0-359,
// OP_SAT 0-100). False for a key this module does not follow (it is still reported).
struct Key {
  uint8_t op;
  uint8_t zone;
  int16_t value;
};
bool interpret(const Msg& m, Key* out);

// The colour temperature range the module speaks, in mired (ZIGMon's and Zigbee's unit):
// 153 mired = 6500 K (cold) ... 370 mired = 2700 K (warm).
static const uint16_t MIRED_MIN = 153, MIRED_MAX = 370;
inline uint16_t kelvinOf(uint16_t mired) { return mired ? (uint16_t)((1000000UL + mired / 2) / mired) : 0; }
inline uint16_t miredOf(uint16_t kelvin) { return kelvin ? (uint16_t)((1000000UL + kelvin / 2) / kelvin) : 0; }

// The messages a command takes (in order), for family p: an absolute brightness or colour
// temperature on a remote that only steps (cct) becomes the steps from `fromValue` (the assumed
// value; -1 = unknown: all the way down first). seq is advanced per message. Returns the count.
size_t plan(int p, uint16_t id, uint8_t zone, uint8_t op, int value, int fromValue, uint8_t* seq, Msg* out, size_t cap);
// The steps of a stepping family: brightness in 10 steps of 10 %, the temperature in 10 steps.
static const int CCT_STEPS = 10;

// ---- the sniffer ---------------------------------------------------------------------------------
enum Kind : uint8_t { K_NOISE = 0, K_PL1167, K_ESB, K_XN297 };
const char* kindName(int k);     // "noise", "pl1167", "esb", "xn297"
struct Guess {
  uint8_t kind;
  uint8_t proto;           // K_PL1167: the family whose sync word it is
  uint8_t aw;              // the address width found (K_ESB 3-5, K_PL1167 4, K_XN297 5)
  uint8_t addr[5];         // the address as it is on the air (first byte first)
  uint8_t len;             // payload bytes after the address
  uint8_t payload[32];     // K_PL1167: the packet; K_ESB: the payload; K_XN297: descrambled bytes
  bool crcOk;
};
// A promiscuous capture (the bytes after a 2-byte preamble-like address, as the nRF24 hands
// them): a frame of a known kind in it, at any bit offset. False when nothing is recognised.
bool classify(const uint8_t* buf, size_t n, Guess* out);
// The XN297's scrambling table (public; the bytes after its preamble are xored with it).
uint8_t xn297Scramble(size_t i);

// The byte that counts up from press to press: the first offset where every capture's byte is
// the one before plus the same small step (1..4), in at least 3 captures of the same length.
// -1 when there is none. *step: the step found.
int findCounter(const uint8_t* const* pkts, const uint8_t* lens, size_t n, uint8_t* step);

// ---- BLE-advertisement lamp remotes -------------------------------------------------------------
enum BleFam : uint8_t { BF_NONE = 0, BF_LAMPSMART, BF_FANLAMP, BF_ZHIJIA, BF_OTHER };
const char* bleFamName(int f);   // "lampsmart", ...
const char* bleFamLabel(int f);  // "LampSmart Pro style"
// The family an advertisement looks like (by its header bytes), BF_NONE when it is not one.
BleFam bleFamily(const uint8_t* adv, size_t n);

// Hex helpers: "a1b2..." (lower case) into out[2n+1]; parsed back, false on a bad string.
void hexOut(const uint8_t* p, size_t n, char* out);
bool hexIn(const char* s, uint8_t* out, size_t cap, size_t* n);

}  // namespace lr
}  // namespace gw
