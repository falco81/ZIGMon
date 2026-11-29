// ZIGMon ESP32 Gateway - telling ZIGMon that the gateway's address changed (PROTOCOL.md 15), the portable
// part: when to tell it (IpWatch), the notice and its signature, ZIGMon's URL, ZIGMon's signed answer.
//
// Opt-in, off by default: the gateway otherwise never opens a connection to ZIGMon (ZIGMon always asks).
// The notice carries nothing secret - the gateway's id, its address, its mDNS name - and ZIGMon takes the
// address it names only after it has connected there and seen the pinned certificate and a signed hello.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace announce {

static const size_t URL_MAX = 120;
static const char* const DEFAULT_PATH = "/index.php?api=esp-announce";

// When to tell ZIGMon: an address (IPv4 in network order, 0 = none) held for SETTLE_S that ZIGMon has not
// been told yet - on boot (nothing told yet) and whenever it changes (Wi-Fi or Ethernet, a DHCP renewal
// with another address). At most one try per MIN_GAP_S; after a failure the next waits 60, 120, 240, 480,
// 600 s; after MAX_TRIES failures for one address it gives up until the address changes (or kick()).
class IpWatch {
 public:
  static const uint32_t SETTLE_S = 5;
  static const uint32_t MIN_GAP_S = 60;
  static const uint32_t MAX_TRIES = 8;
  static const uint32_t KICK_GAP_S = 10;

  IpWatch() { reset(); }
  void reset();
  void feed(uint32_t ip, uint32_t now);       // the address now; now = monotonic seconds (never 0)
  bool due(uint32_t now) const;               // a notice should go out now
  void started(uint32_t now);                 // one goes out (for the address ip())
  void done(bool ok, uint32_t now);           // ZIGMon answered it, signed (ok), or not
  void kick(uint32_t now);                    // "Send now": tell it again, soon
  uint32_t ip() const { return cur_; }
  uint32_t told() const { return told_; }     // the address ZIGMon confirmed last
  uint32_t tries() const { return tries_; }
  bool inFlight() const { return inFlight_; }
  bool gaveUp() const { return cur_ && cur_ != told_ && tries_ >= MAX_TRIES; }
  uint32_t nextIn(uint32_t now) const;        // seconds until the next try (0: now or none waiting)

 private:
  uint32_t cur_, since_, told_, tries_, nextAt_, lastTry_;
  bool inFlight_;
};

// "a.b.c.d" of an IPv4 address in network order (the first byte the lowest).
void ipText(uint32_t ip, char out[16]);
bool parseIp(const char* s, uint32_t* ip);

// ZIGMon's address as set on the gateway's ZIGMon page: "https://host[:port][/path]" or "http://...";
// a bare "host[:port]" is taken as https. No path (or "/") means DEFAULT_PATH; a path ending in index.php
// gets "?api=esp-announce". False (why into err) when it is not one.
struct Url {
  bool tls;
  char host[64];
  uint16_t port;
  char path[96];
};
bool parseUrl(const char* text, Url* u, const char** err);

// The notice's body: {"v":1,"id","ip","port","hostname","net","fw","boot","why"} - every value checked to be
// plain (no quote, no backslash, no control character). 0 when it does not fit or a value is not plain.
size_t buildBody(char* out, size_t cap, const char* id, uint32_t ip, uint16_t port, const char* hostname,
                 const char* net, const char* fw, const char* boot, const char* why);

// X-Gw-Sig = hex(HMAC-SHA256(device key, "zigmon-gw-announce-v1\n" + id + "\n" + ts + "\n" + nonce + "\n" +
//            hex(SHA256(body)))).
void sign(const uint8_t key[32], const char* id, const char* ts, const char* nonce, const void* body, size_t len,
          char out[65]);

// ZIGMon's answer is {"ok":true,"result":"checking"|"same","sig":"<64 hex>"} with
// sig = hex(HMAC-SHA256(device key, "zigmon-announce-resp\n" + nonce + "\n" + result)). True when it is so;
// result (up to 15 characters) into result.
bool answerOk(const uint8_t key[32], const char* nonce, const char* json, size_t len, char result[16]);

// An HTTP/1.0 answer as read off the socket: its status and where its body starts. False when it is not one.
bool parseHttp(const char* buf, size_t len, int* status, size_t* bodyAt);

}  // namespace announce
}  // namespace gw
