// ZIGMon ESP32 Gateway - the TCP serial bridge to the EFR32's UART (PROTOCOL.md 14.8): a Zigbee coordinator (EmberZNet NCP,
// EZSP/ASH) for Zigbee2MQTT / ZHA on tcp://<gateway>:6638, or an OpenThread RCP (Spinel/HDLC) for a border router on
// tcp://<gateway>:6639. The bytes are passed through untouched, both ways. Portable: the ring, the allow-list, who is let in,
// and the pump with its backpressure are unit-tested natively (esp32/tests/test_efr32modes.cpp); core_efr32bridge.cpp is the
// device side (lwIP sockets, the UART driver).
//
// - One client at a time. A new one that is allowed takes over (Zigbee2MQTT restarting before the old socket timed out):
//   the old one is closed, and what the EFR32 sent for the old one is dropped, never handed to the new one.
// - Secure by default: the allow-list is empty, and an empty list lets nobody in. Entries: IPv4 addresses or networks
//   (192.168.1.20, 10.0.0.0/24), at most 8. Optionally only over Ethernet (a connection that came in over Wi-Fi is refused).
// - No byte lost under load: what the EFR32 sends goes into a ring (64 KB in PSRAM) and leaves as fast as the client takes
//   it; the client's bytes are read only as fast as the UART takes them (TCP's own window holds the client back). A ring
//   that is full nonetheless (a client that stopped reading for long) drops and counts what does not fit.
// - Software flow control (the NCP's XON/XOFF, 0x11/0x13: ASH escapes those values in its data, so raw ones are always flow
//   control): after XOFF nothing goes to the EFR32 until XON (or 1 s, so a lost XON never wedges the bridge). They are
//   passed on to the client too, as on a serial line.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace efr {

// ---- a byte ring over a buffer of the caller's (PSRAM) ---------------------------------------------------------------------
class ByteRing {
 public:
  void init(uint8_t* buf, size_t cap) { buf_ = buf; cap_ = cap; head_ = tail_ = used_ = 0; }
  size_t size() const { return used_; }
  size_t capacity() const { return cap_; }
  size_t space() const { return cap_ - used_; }
  size_t push(const uint8_t* p, size_t n);          // as much as fits; how much went in
  size_t peek(const uint8_t** p) const;             // the contiguous bytes at the front
  void drop(size_t n);                              // n bytes off the front
  void clear() { head_ = tail_ = used_ = 0; }

 private:
  uint8_t* buf_ = nullptr;
  size_t cap_ = 0, head_ = 0, tail_ = 0, used_ = 0;
};

// ---- the allow-list -------------------------------------------------------------------------------------------------------------
static const uint8_t ALLOW_MAX = 8;
struct AllowList {
  uint8_t n;
  uint32_t net[ALLOW_MAX];    // host order
  uint8_t bits[ALLOW_MAX];    // the prefix (32: one address)
};
bool parseIp4(const char* s, size_t len, uint32_t* out);   // "192.168.1.2" (host order)
void ip4Text(uint32_t ip, char* out, size_t cap);
// "192.168.1.20, 10.0.0.0/24" (commas or spaces): nullptr, or why not. An empty text is an empty list (nobody).
const char* parseAllow(const char* text, AllowList* out);
bool allowed(const AllowList& a, uint32_t ip);
// The list as text, normalised ("192.168.1.20, 10.0.0.0/24")
void allowText(const AllowList& a, char* out, size_t cap);

// ---- who is let in --------------------------------------------------------------------------------------------------------------
enum Admit : uint8_t {
  ADMIT_NEW = 0,          // nobody was connected: in
  ADMIT_HANDOVER,         // the client before is closed, this one takes over
  ADMIT_REFUSE_EMPTY,     // the allow-list is empty: nobody
  ADMIT_REFUSE_LIST,      // not on the list
  ADMIT_REFUSE_IFACE,     // over Wi-Fi while "only on Ethernet"
  ADMIT_REFUSE_OFF,       // the bridge does not run (the mode's firmware does not answer)
};
const char* admitName(int a);   // "new", "handover", "refused: the allow-list is empty", ...
Admit admit(const AllowList& a, bool ethOnly, bool overEth, bool running, bool haveClient, uint32_t ip);

// ---- the pump ---------------------------------------------------------------------------------------------------------------------
// The device's side (core_efr32bridge.cpp) or the test's. Every call returns at once.
class BridgeIo {
 public:
  virtual ~BridgeIo() {}
  virtual size_t uartRead(uint8_t* p, size_t cap) = 0;          // what the EFR32 sent, at most cap
  virtual size_t uartTxFree() = 0;                              // room in the UART's transmit buffer
  virtual size_t uartWrite(const uint8_t* p, size_t n) = 0;     // to the EFR32 (at most uartTxFree())
  virtual int tcpRead(uint8_t* p, size_t cap) = 0;              // >0 bytes, 0 none now, -1 the client is gone
  virtual int tcpWrite(const uint8_t* p, size_t n) = 0;         // bytes taken (0: its buffer is full), -1 gone
};

struct BridgeStats {
  uint32_t toClient, toRadio;       // bytes passed (since the bridge started)
  uint32_t overflow;                // bytes from the EFR32 dropped: the ring was full
  uint32_t noClient;                // bytes from the EFR32 while nobody was connected (dropped)
  uint32_t flushed;                 // bytes dropped at a handover (they were for the client before)
  uint32_t accepted, handovers, refused, disconnects;
  uint32_t xoffs, xoffTimeouts;     // software flow control: XOFFs seen, XON never came within 1 s
  uint32_t ringPeak;                // the ring's fullest
  uint32_t clientIp;                // 0: none
  uint32_t clientSince;             // the client's connect time (the caller's clock, s)
  uint16_t clientPort;              // (radio modes) its TCP port (0: none / not known)
  uint32_t lastToClientMs, lastToRadioMs;   // the step's clock when bytes last went each way (0: never)
  uint32_t lastRefusedIp;
  uint8_t lastRefused;              // Admit
};

class Bridge {
 public:
  static const uint32_t XOFF_MAX_MS = 1000;
  static const size_t CHUNK = 512;

  void begin(uint8_t* ring, size_t cap, bool swFlow);
  void setSwFlow(bool on) { swFlow_ = on; xoff_ = false; }
  // A client in: the ring is cleared (a handover drops what was for the one before).
  void attach(uint32_t ip, uint32_t nowS, bool handover, uint16_t port = 0);
  void detach();                                  // the client is gone (or closed by us)
  void refused(uint32_t ip, Admit why);
  void flush() { st_.flushed += (uint32_t)ring_.size(); ring_.clear(); xoff_ = false; }   // the radio was reset under it
  bool connected() const { return haveClient_; }
  // One pass both ways. False when the client went away (it is detached then).
  bool step(BridgeIo& io, uint32_t nowMs);
  // Whether a pass would move anything now (the device's task sleeps otherwise)
  bool pending() const { return ring_.size() > 0; }
  bool xoff() const { return xoff_; }
  const BridgeStats& stats() const { return st_; }
  size_t ringUsed() const { return ring_.size(); }
  size_t ringCapacity() const { return ring_.capacity(); }

 private:
  void scanFlow(const uint8_t* p, size_t n, uint32_t nowMs);
  ByteRing ring_;
  BridgeStats st_ = {};
  bool swFlow_ = false, xoff_ = false, haveClient_ = false;
  uint32_t xoffAt_ = 0;
};

}  // namespace efr
}  // namespace gw
