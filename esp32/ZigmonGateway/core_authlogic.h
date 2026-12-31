// ZIGMon ESP32 Gateway - the policy parts of Auth and Pairing (portable, unit-tested).
//
// Time is injected (monotonic seconds since boot), so the rules are testable off-device and
// don't depend on the wall clock, which may not be set.
#pragma once
#include <string.h>

#include <stdint.h>
#include <stddef.h>

#include "gw_config.h"

namespace gw {

// ---- Web sessions: 4 slots, 128-bit token, own CSRF token, 12 h expiry --------------------
class SessionTable {
 public:
  static const size_t TOKEN_HEX = 32;  // 128 bits
  SessionTable() { clear(); }
  void clear();
  // New session; evicts the oldest if all slots are taken. Writes 32-hex token and csrf.
  void create(uint32_t now, char token[TOKEN_HEX + 1], char csrf[TOKEN_HEX + 1]);
  // Slot index of a live session with this token, or -1. Constant time over all slots.
  int find(const char* token, uint32_t now);
  bool csrfOk(int slot, const char* hdr) const;
  const char* csrf(int slot) const { return s_[slot].csrf; }
  void remove(int slot);
  int count(uint32_t now);
  // (Pi) the table as bytes, kept in a file so web logins survive the service's restart
  const void* raw() const { return s_; }
  size_t rawSize() const { return sizeof s_; }
  bool setRaw(const void* p, size_t n) {
    if (n != sizeof s_) return false;
    memcpy(s_, p, n);
    for (auto& x : s_) { x.token[TOKEN_HEX] = 0; x.csrf[TOKEN_HEX] = 0; }
    return true;
  }

 private:
  struct Slot {
    char token[TOKEN_HEX + 1];
    char csrf[TOKEN_HEX + 1];
    uint32_t created;  // 0 = free
  };
  Slot s_[GW_MAX_SESSIONS];
};

// ---- Login brute-force throttle: 5 free failures, then 60 s, doubling up to 1 h ---------
class LoginThrottle {
 public:
  LoginThrottle() { reset(); }
  void reset() { fails_ = 0; lockedUntil_ = 0; lockS_ = 0; }
  // 0 if a login may be tried now, else the seconds left to wait.
  uint32_t waitLeft(uint32_t now) const { return now < lockedUntil_ ? lockedUntil_ - now : 0; }
  void failed(uint32_t now);
  void succeeded() { reset(); }
  uint32_t fails() const { return fails_; }

 private:
  uint32_t fails_, lockedUntil_, lockS_;
};

// ---- the admin password asked again by a logged-in session -------------------------------------------------------------------
// Before a secret leaves or a dangerous change is made (a plain backup, a flash download, the factory reset, SSH and root on
// the Pi, a new password) the page asks for the password again. That check honours the login throttle and a wrong password
// counts as a failed login: before, it did neither, so whoever held a session (a stolen cookie, a browser left logged in)
// could try passwords there at full speed, never locked out.
enum class Recheck : uint8_t { Ok, Bad, Locked };
typedef bool (*PasswordCheck)(const char* pw);
// *waitS: the seconds of the lockout (0 when none).
Recheck recheckPassword(LoginThrottle& t, uint32_t now, PasswordCheck check, const char* pw, uint32_t* waitS);

// ---- (1.15.5, PROTOCOL.md 27) single sign-on from ZIGMon: one-time tokens, in RAM only ------------
// ZIGMon asks for a token over its signed API (POST /zigmon/v1/sso) and opens the web page with it in the URL's
// fragment; the page trades it for a session (POST /api/sso). A token is 32 random bytes as base64url (43 characters,
// no padding), valid GW_SSO_TTL_S, used once; at most GW_SSO_MAX are outstanding (a new one evicts the oldest).
class SsoTokens {
 public:
  static const size_t TOKEN_LEN = 43;
  SsoTokens() { clear(); }
  void clear();
  // A new token from `random32` (32 bytes the caller drew from the RNG); writes 43 characters and the NUL.
  void issue(uint32_t now, const uint8_t random32[32], char out[TOKEN_LEN + 1]);
  // true once for a live token, which is spent; false for anything else. Compares every slot (constant time) and
  // wipes the expired ones.
  bool consume(const char* token, uint32_t now);
  int count(uint32_t now) const;

 private:
  struct Slot {
    char tok[TOKEN_LEN + 1];
    uint32_t created;
    uint32_t seq;   // 0 = free; the order they were issued in (the oldest is evicted)
  };
  bool live(const Slot& s, uint32_t now) const { return s.seq != 0 && now - s.created < GW_SSO_TTL_S; }
  Slot s_[GW_SSO_MAX];
  uint32_t seq_;
};

// base64url without padding (RFC 4648 section 5); `out` holds 4 * ceil(n / 3) + 1 bytes at least.
size_t base64url(const uint8_t* in, size_t n, char* out);
// A string that may be an SSO token: 43 characters of the base64url alphabet.
bool ssoTokenShape(const char* s);

// ---- Pairing: 6-digit code, 10 min, single use; 5 wrong proofs lock 15 min --------------
class PairGate {
 public:
  enum Result : uint8_t { OK, NO_CODE, EXPIRED, LOCKED, BAD_PROOF };
  PairGate() { clear(); }
  void clear();
  // Starts a new code (digits from `random6`, which the caller draws from the RNG).
  // Fails (returns false) while locked.
  bool start(uint32_t now, uint32_t random6);
  const char* code() const { return code_; }
  bool active(uint32_t now) const { return code_[0] && now < expires_; }
  uint32_t expiresIn(uint32_t now) const { return active(now) ? expires_ - now : 0; }
  uint32_t lockedFor(uint32_t now) const { return now < lockedUntil_ ? lockedUntil_ - now : 0; }
  // Checks a proof. The code is spent whatever the outcome.
  Result attempt(const char* proofHex, const char* fingerprintHex, const char* nonceHex,
                 uint32_t now);

 private:
  char code_[7];
  uint32_t expires_, lockedUntil_, fails_;
};

// ---- (1.0.3) a generated admin password (POST /zigmon/v1/password {"generate": true}) ----------
// 16 characters of PASSWORD_ALPHABET (no look-alikes: no 0 O o 1 l I 5 S B Z) with at least one
// digit, one lower-case and one upper-case letter, grouped xxxx-xxxx-xxxx-xxxx (PROTOCOL.md 10.4).
extern const char PASSWORD_ALPHABET[];
static const size_t GEN_PASSWORD_LEN = 19;
typedef uint32_t (*RandomBelow)(uint32_t bound);   // uniform in [0, bound)
void generatePassword(char out[GEN_PASSWORD_LEN + 1], RandomBelow rnd);

}  // namespace gw
