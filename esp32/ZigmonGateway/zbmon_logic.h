// ZIGMon ESP32 Gateway - (1.5.0) the Zigbee monitor's logic: what the EFR32 hears on the Zigbee channel, read into the
// networks (PANs) and devices around, each device's link (RSSI, LQI, retries, the share of its frames acknowledged), the
// channel's load (airtime), and alerts for what deserves a look: a device never seen before, a join attempt, a network
// opened for joining, a device that rejoins again and again, one gone silent, another network with our PAN ID.
// Passive: it never sends, never acknowledges, and never decrypts (the NWK security header names a frame's sender in
// the clear; the payload stays encrypted). Portable, unit-tested natively (esp32/tests/test_zbmon.cpp).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "zb_frame.h"

namespace gw {
namespace zbmon {

static const size_t MAX_DEV = 96;
static const size_t MAX_NET = 16;   // (1.5.6) 16: the networks around, all channels surveyed
static const size_t MAX_ALERTS = 40;
static const size_t MAX_KNOWN = 128;

enum Role : uint8_t { R_UNKNOWN = 0, R_COORDINATOR, R_ROUTER, R_END_DEVICE };
const char* roleName(uint8_t r);   // "unknown", "coordinator", "router", "end device"

// (1.5.4) where a device's unicast frames go (the MAC next hop), counted
struct Peer {
  uint16_t addr;
  uint16_t n;
};
static const size_t PEERS = 4;
static const size_t MINUTES = 30;   // the per-minute ring of a device's frames and signal

struct Dev {
  uint16_t pan, addr;      // the PAN and the short (NWK) address
  uint64_t ieee;           // 0: not learned yet
  uint8_t role;
  bool known;              // in the known list (or learned while learning)
  uint32_t frames, bytes, retries, ackReq, acked;
  uint32_t firstS, lastS;
  int16_t rssi8;           // dBm x 8, smoothed
  uint8_t lqi;             // smoothed
  int8_t rssiMin, rssiMax;
  uint32_t joins;          // association / rejoin requests seen
  uint32_t joinWinS;       // the start of the join window
  uint8_t joinWin;         // ... and the joins in it
  bool stormSaid, silentSaid;
  uint8_t lastSeq;
  uint32_t lastUs;         // the radio time of its last frame (a retry: the same seq soon after)
  // (1.5.4) what else its frames tell, all from what the radio heard (never from ZIGMon):
  uint32_t nData, nCmd, nBeacon, nPoll, nBcast;   // MAC frame types; data requests (an end device polling its parent)
  uint32_t nSecured, nPlain, nRelayed;            // NWK: secured / not, and frames it passed on for another device
  uint32_t nwkCounter;     // the NWK security frame counter last heard (it only grows: a reset device starts over)
  uint8_t keySeq;          // the network key's sequence number it uses
  bool haveCounter;
  uint16_t pollTo;         // the device it polls: its parent (0xFFFF not heard)
  Peer peer[PEERS];        // its next hops, the busiest first
  uint8_t cap;             // the capability byte of its association request (haveCap)
  bool haveCap;
  bool haveBeacon, routerRoom, endRoom;   // its beacon: room for routers / end devices to join, its depth
  uint8_t depth;
  uint32_t gapSumS, gapN;  // the seconds between its frames: the average gap
  uint32_t minAt;          // the minute (unix s / 60) the ring's newest slot holds
  uint8_t minFrames[MINUTES];   // frames each minute (255 at most), slot = minute % MINUTES
  int8_t minRssi[MINUTES];      // their average signal (dBm), 0 no frame
};
// the capability byte, in words
inline bool capFfd(uint8_t c) { return c & 0x02; }        // a full-function device (it can route)
inline bool capMains(uint8_t c) { return c & 0x04; }      // mains powered
inline bool capRxIdle(uint8_t c) { return c & 0x08; }     // its receiver is on when idle (not sleepy)
inline bool capSecure(uint8_t c) { return c & 0x40; }

struct Net {
  uint16_t pan;
  uint64_t extPan;         // 0 unknown (no beacon heard)
  uint8_t ch;
  uint32_t frames, beacons, lastS;
  bool permitJoin;         // the last beacon allowed joining
  uint32_t permitS;        // since when
  uint8_t stackProfile;
  bool hasCoordinator;     // 0x0000 heard
  uint8_t kind;            // (1.7.0) NK_*: what its frames carry
};
// (1.7.0) a network's kind: Zigbee (a Zigbee beacon or NWK frame heard), Thread (6LoWPAN frames: Matter over Thread,
// Apple, Google, IKEA border routers), else not known yet
enum NetKind : uint8_t { NK_UNKNOWN = 0, NK_ZIGBEE = 1, NK_THREAD = 2 };
const char* netKindName(uint8_t k);   // "unknown" | "zigbee" | "thread"
// (1.7.0) a device heard only by its long (IEEE) MAC address - Thread devices, a Zigbee device rejoining - kept under
// this short address with its IEEE address (several of them on one PAN: told apart by the IEEE address)
static const uint16_t ADDR_LONG = 0xFFFD;
// 6LoWPAN (RFC 4944 / 6282): the first byte of an 802.15.4 data frame's payload says IPv6 header compression, a mesh or
// a fragment header - what Thread sends, never a Zigbee NWK frame (whose first byte has protocol version 2 or 3 in it)
bool isLowpan(const uint8_t* p, size_t n);

enum Kind : uint8_t {
  K_NEW_DEVICE = 1,        // an IEEE address not in the known list
  K_JOIN,                  // an association request
  K_REJOIN,                // an unsecured NWK rejoin request
  K_STORM,                 // a device joins / rejoins again and again
  K_PERMIT,                // our network allows joining
  K_PAN_CONFLICT,          // another network has our PAN ID
  K_SILENT,                // a known device has not been heard for a while
  K_SCAN,                  // a beacon request (something looks for networks)
  K_FOREIGN,               // another network on the channel
};
const char* kindName(uint8_t k);   // "new_device", "join", "rejoin", "storm", "permit_join", "pan_conflict", "silent", "scan", "foreign_network"
bool kindIsWarning(uint8_t k);

struct Alert {
  uint32_t seq, atS;
  uint8_t kind;
  uint16_t pan, addr;
  uint64_t ieee;
  char text[112];
};

struct Cfg {
  uint16_t myPan = 0xFFFF;     // 0xFFFF: the busiest network with a coordinator
  uint8_t stormJoins = 5;      // joins in stormWindowS that make a storm
  uint16_t stormWindowS = 600;
  uint16_t silentH = 24;       // 0: never
  bool alertScan = false;      // beacon requests (noisy: every phone app that looks for networks)
  bool alertForeign = true;
  uint16_t learnS = 600;       // the first minutes after a start with no known list: every device is learned
  // (1.5.4) a device on this other list counts as known too (ZIGMon's Zigbee devices); nullptr: none
  bool (*alsoKnown)(uint64_t ieee) = nullptr;
};

struct Frame {
  uint8_t ch;
  int8_t rssi;
  uint8_t lqi;
  bool fcsOk;
  uint32_t us;             // the radio's clock
  uint32_t s;              // unix time (or seconds since start)
  const uint8_t* d;
  uint8_t n;
};

class Monitor {
 public:
  void reset(uint32_t nowS);
  Cfg& cfg() { return cfg_; }

  // A frame heard. Alerts it raises go into the ring (alertsAfter).
  void feed(const Frame& f);
  // Once a second or so: the silent devices, the airtime window, the learning period.
  void tick(uint32_t nowS);

  // the known list (persisted by the module): IEEE addresses
  bool addKnown(uint64_t ieee);
  bool removeKnown(uint64_t ieee);
  bool isKnown(uint64_t ieee) const;
  size_t knownCount() const { return nKnown_; }
  uint64_t known(size_t i) const { return i < nKnown_ ? known_[i] : 0; }
  void learnAll();          // every device with an IEEE address seen becomes known
  void startLearning(uint32_t nowS) { learnUntil_ = nowS + cfg_.learnS; }
  bool learning(uint32_t nowS) const { return nowS < learnUntil_; }

  size_t devCount() const { return nDev_; }
  const Dev& dev(size_t i) const { return dev_[i]; }
  const Dev* findIeee(uint64_t ieee) const;
  const Dev* find(uint16_t pan, uint16_t addr) const;   // (1.5.4)
  const Dev* findLong(uint16_t pan, uint64_t ieee) const;   // (1.7.0) a device heard by its long address only
  // (1.5.4) a device's frames and signal for each of the last `n` (<= MINUTES) minutes up to nowS, oldest first
  static void minutes(const Dev& d, uint32_t nowS, size_t n, uint8_t* frames, int8_t* rssi);
  // (1.5.4) a known device again after alsoKnown changed (ZIGMon sent its list): devices it holds become known, and
  // their "not seen before" alerts go
  void recheckKnown();
  // (1.5.6) the channel of our network (0: not known yet): the networks surveyed on other channels never become
  // "ours", count no traffic or airtime of ours and raise no "another network on the channel"
  void setMyChannel(uint8_t ch) { myCh_ = ch; }
  uint8_t myChannel() const { return myCh_; }
  size_t netCount() const { return nNet_; }
  const Net& net(size_t i) const { return net_[i]; }
  uint16_t myPan() const;   // the effective one (0xFFFF: none yet)

  // the alerts with seq > after, oldest first; returns how many were copied
  size_t alertsAfter(uint32_t after, Alert* out, size_t max) const;
  uint32_t alertSeq() const { return alertSeq_; }
  void clearAlerts() { nAlert_ = 0; }

  // counters
  uint32_t frames() const { return frames_; }
  uint32_t fcsBad() const { return fcsBad_; }
  uint32_t byType(uint8_t t) const { return t < 6 ? byType_[t] : 0; }
  uint32_t perMinute() const { return perMin_; }   // frames in the last full minute
  uint8_t airtimePct() const { return airPct_; }  // the channel's busy time from frames heard, last full minute (x1 %)
  uint32_t greenPower() const { return gp_; }

 private:
  Dev* devOf(uint16_t pan, uint16_t addr, uint32_t s, bool make);
  Dev* devOfLong(uint16_t pan, uint64_t ieee, uint32_t s);   // (1.7.0) by its IEEE address: the short one if known
  Dev* alloc(uint16_t pan, uint16_t addr, uint32_t s);
  Net* netOf(uint16_t pan, uint8_t ch, uint32_t s, bool make);
  void learnIeee(Dev* d, uint64_t ieee, uint32_t s);
  void alert(uint8_t kind, uint32_t s, uint16_t pan, uint16_t addr, uint64_t ieee, const char* text);
  void join(Dev* d, uint32_t s, const char* how);

  Cfg cfg_;
  Dev dev_[MAX_DEV];
  size_t nDev_ = 0;
  Net net_[MAX_NET];
  uint8_t myCh_ = 0;
  size_t nNet_ = 0;
  Alert alerts_[MAX_ALERTS];
  size_t nAlert_ = 0, alertHead_ = 0;
  uint32_t alertSeq_ = 0;
  uint64_t known_[MAX_KNOWN];
  size_t nKnown_ = 0;
  uint32_t learnUntil_ = 0;
  uint32_t frames_ = 0, fcsBad_ = 0, gp_ = 0;
  uint32_t byType_[6] = {0};
  // the frame that asked for an ack: its seq, sender, time
  bool ackWait_ = false;
  uint8_t ackSeq_ = 0;
  uint16_t ackPan_ = 0, ackAddr_ = 0;
  uint32_t ackUs_ = 0;
  // the minute window
  uint32_t winS_ = 0, winFrames_ = 0;
  uint64_t winAirUs_ = 0;
  uint32_t perMin_ = 0;
  uint8_t airPct_ = 0;
  uint32_t lastTickS_ = 0;
};

// (1.6.1) The survey of the other channels: the next channel after c that is not ours (11 after 26, and after anything
// outside 11-26); 0 when there is none. And how long a step of the rotating survey lasts: a round of the 15 other
// channels in roundMin minutes, at least twice the dwell (as long home as away).
uint8_t nextOtherChannel(uint8_t c, uint8_t ours);
uint32_t surveyStepMs(uint16_t roundMin, uint32_t dwellMs);

}  // namespace zbmon
}  // namespace gw
