// ZIGMon ESP32 Gateway - (1.5.0) IEEE 802.15.4 and Zigbee frames as the EFR32 radio receives them (EV_ZB), read for
// the Zigbee monitor and Green Power submodules: the MAC header, a beacon's Zigbee payload, the NWK header and its
// security header (which names the sender's IEEE address in the clear), a Green Power frame's header. Nothing here
// decrypts a network's traffic: a NWK frame's payload stays as it came (encrypted with the network key).
// Portable, unit-tested natively (esp32/tests/test_zbmon.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace zb {

// CRC-16/KERMIT, 802.15.4's FCS (the radio checks it; the pcap export appends it)
uint16_t fcs(const uint8_t* p, size_t n);

enum FrameType : uint8_t { F_BEACON = 0, F_DATA = 1, F_ACK = 2, F_CMD = 3, F_MULTIPURPOSE = 5 };
enum Addr : uint8_t { A_NONE = 0, A_SHORT = 2, A_EXT = 3 };
static const uint16_t BROADCAST = 0xFFFF;

struct Mac {
  uint8_t type;            // FrameType
  bool security, pending, ackReq, panComp;
  uint8_t version;         // 0 2003, 1 2006, 2 2015
  uint8_t seq;
  uint8_t dstMode, srcMode;   // Addr
  uint16_t dstPan, srcPan;    // srcPan = dstPan with PAN ID compression; 0xFFFF none
  uint16_t dst16, src16;      // A_SHORT
  uint64_t dst64, src64;      // A_EXT
  uint8_t hdrLen;          // the payload starts here
  uint8_t cmd;             // F_CMD: the command id (0x01 association request, 0x04 data request, 0x07 beacon request, ...)
};
// false: too short, an unknown frame type / addressing mode, or a header past the frame
bool parseMac(const uint8_t* p, size_t n, Mac* m);
const char* frameTypeName(uint8_t t);   // "beacon", "data", "ack", "command", "multipurpose", "reserved"
const char* macCmdName(uint8_t c);      // "association request", "data request", "beacon request", ... ; "command"

// A beacon's payload: the superframe spec and, for Zigbee (protocol id 0), the network's details
struct Beacon {
  bool permitJoin;         // association permit (superframe spec bit 15)
  bool panCoordinator;     // bit 14
  bool zigbee;             // a Zigbee beacon payload follows
  uint8_t stackProfile, protocolVersion;
  bool routerCapacity, endDeviceCapacity;
  uint8_t depth;
  uint64_t extPan;
  uint8_t updateId;
};
bool parseBeacon(const Mac& m, const uint8_t* p, size_t n, Beacon* b);

// The NWK header of a MAC data frame's payload
enum NwkType : uint8_t { N_DATA = 0, N_CMD = 1, N_INTERPAN = 3 };
struct Nwk {
  uint8_t type;            // NwkType (3 with protocol version 3: Green Power, see isGreenPower)
  uint8_t protocol;        // 2 Zigbee 2006/PRO, 3 Green Power
  bool security, sourceRoute, multicast, hasDst64, hasSrc64, discoverRoute;
  uint16_t dst16, src16;
  uint8_t radius, seq;
  uint64_t dst64, src64;
  // the NWK security header (security set): the frame counter, the sender's IEEE address (extended nonce), the key
  bool secParsed;
  uint8_t keyId;           // 1 the network key, 0 a link key, 2 key-transport, 3 key-load
  uint32_t counter;
  bool hasSecSrc64;
  uint64_t secSrc64;
  uint8_t keySeq;
  uint8_t hdrLen;          // the NWK payload (encrypted when security is set) starts here
  uint8_t cmd;             // an unsecured NWK command's id (0x06 rejoin request, 0x04 leave, ...), 0 otherwise
};
bool parseNwk(const uint8_t* p, size_t n, Nwk* w);
const char* nwkCmdName(uint8_t c);
// A MAC data frame whose payload is a Green Power frame (NWK frame type 3, protocol version 3)
bool isGreenPower(const uint8_t* p, size_t n);

// "00:12:4b:00:1c:aa:bb:cc" (most significant byte first, as Zigbee tools print it)
void ieeeStr(uint64_t a, char out[24]);
bool parseIeee(const char* s, uint64_t* out);

// ---- pcap (libpcap, LINKTYPE_IEEE802_15_4_WITHFCS 195) ----
static const size_t PCAP_HEADER = 24, PCAP_RECORD = 16;
void pcapHeader(uint8_t out[PCAP_HEADER]);
// a record header for a frame of n bytes (with its FCS) at unix time s + us
void pcapRecord(uint8_t out[PCAP_RECORD], uint32_t s, uint32_t us, uint32_t n);

// 802.15.4 at 250 kbit/s: a frame of n MPDU bytes keeps the channel for (6 + n) * 32 us (preamble, SFD, PHR)
inline uint32_t airtimeUs(size_t n) { return (uint32_t)(6 + n) * 32u; }

}  // namespace zb
}  // namespace gw
