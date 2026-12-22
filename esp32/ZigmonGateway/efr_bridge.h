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

// (1.3.6) What went over the wire, read as it passes and never changed: frames between 0x7E flags (ASH for the
// Zigbee coordinator, Spinel/HDLC for the Thread RCP), byte stuffing (0x7D) undone; for ASH each frame by its control
// byte - DATA, ACK, NAK, RST, RSTACK, ERROR - so a page can say how the coordinator and its host get on.
// (1.8.0) a TI coordinator speaks Z-Stack MT (0xFE len cmd0 cmd1 data fcs): its frames counted by type - data the AREQs
// (what the radio says by itself), ack the SRSPs (answers), other the SREQs (requests), error a bad FCS.
struct FrameTally {
  uint32_t frames, data, ack, nak, rst, rstack, error, other, cancelled;
};
enum Framing : uint8_t { FR_ASH = 0, FR_HDLC = 1, FR_ZNP = 2 };
class FrameScan {
 public:
  void begin(bool ash) { begin(ash ? FR_ASH : FR_HDLC); }
  void begin(Framing f) { fr_ = f; ash_ = f == FR_ASH; t_ = FrameTally(); len_ = 0; esc_ = false; first_ = 0; mt_ = 0; }
  void feed(const uint8_t* p, size_t n);
  const FrameTally& tally() const { return t_; }

 private:
  void end();
  void feedMt(uint8_t b);
  FrameTally t_ = {};
  Framing fr_ = FR_ASH;
  uint8_t mt_ = 0, mtLen_ = 0, mtCmd0_ = 0, mtFcs_ = 0;   // the MT scanner: its step, the frame's length, cmd0, FCS
  bool ash_ = true, esc_ = false;
  size_t len_ = 0;
  uint8_t first_ = 0;
};

// (1.3.6) What happened at the bridge, the newest last: a client in, taken over, gone (with what it moved), refused,
// the radio reset under it, an XOFF that never ended, bytes dropped. Kept LOG_N; the clock is the caller's (Unix s).
enum BridgeEventKind : uint8_t { EV_CONNECT = 1, EV_HANDOVER, EV_LEAVE, EV_REFUSED, EV_RESET, EV_XOFF_TIMEOUT, EV_OVERFLOW };
struct BridgeEvent {
  uint32_t atS;
  uint8_t kind;
  uint32_t ip;
  uint32_t a, b;          // EV_LEAVE: bytes to the client, to the radio in its session; EV_REFUSED: a = Admit
};
const char* bridgeEventName(uint8_t kind);
// (1.3.6) bytes each way per minute, the last HIST_MIN minutes
struct BridgeMinute {
  uint32_t toClient, toRadio;
};

class Bridge {
 public:
  static const size_t LOG_N = 32;
  static const size_t HIST_MIN = 60;
  // (1.3.6) the caller's clock (Unix s) for the log and the minutes; set before attach/step
  void now(uint32_t s) { nowS_ = s; }
  size_t logCount() const { return logN_; }
  // i = 0 the oldest kept
  const BridgeEvent& logAt(size_t i) const { return log_[(logHead_ + LOG_N - logN_ + i) % LOG_N]; }
  // the minute m back from the current one (0: this minute) - zero for a minute nothing went or not yet reached
  BridgeMinute minuteAgo(size_t m) const;
  const FrameTally& framesFromRadio() const { return fromRadio_.tally(); }
  const FrameTally& framesToRadio() const { return toRadio_.tally(); }

  static const uint32_t XOFF_MAX_MS = 1000;
  static const size_t CHUNK = 512;

  void begin(uint8_t* ring, size_t cap, bool swFlow);
  // (1.8.0) the frames counted as fr (the TI coordinator: FR_ZNP); after begin
  void framing(Framing fr) { fromRadio_.begin(fr); toRadio_.begin(fr); }
  void setSwFlow(bool on) { swFlow_ = on; xoff_ = false; }
  // A client in: the ring is cleared (a handover drops what was for the one before).
  void attach(uint32_t ip, uint32_t nowS, bool handover, uint16_t port = 0);
  void detach();                                  // the client is gone (or closed by us)
  void refused(uint32_t ip, Admit why);
  // the radio was reset under it (said in the log)
  void flush() { st_.flushed += (uint32_t)ring_.size(); ring_.clear(); xoff_ = false; note(EV_RESET, st_.clientIp); }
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
  void note(uint8_t kind, uint32_t ip, uint32_t a = 0, uint32_t b = 0);
  void count(uint32_t toClient, uint32_t toRadio);
  BridgeEvent log_[LOG_N] = {};
  size_t logN_ = 0, logHead_ = 0;
  BridgeMinute hist_[HIST_MIN] = {};
  uint32_t histMin_ = 0;
  uint32_t nowS_ = 0;
  uint32_t sessClient_ = 0, sessRadio_ = 0;
  bool overflowSaid_ = false;
  FrameScan fromRadio_, toRadio_;
  ByteRing ring_;
  BridgeStats st_ = {};
  bool swFlow_ = false, xoff_ = false, haveClient_ = false;
  uint32_t xoffAt_ = 0;
};

}  // namespace efr
}  // namespace gw
