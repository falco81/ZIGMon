// ZIGMon ESP32 Gateway - the policy parts of Auth and Pairing (portable).
#include "core_authlogic.h"

#include <stdio.h>
#include <string.h>

#include "core_crypto.h"
#include "core_proto.h"
#include "core_util.h"

namespace gw {

// ---- SessionTable ---------------------------------------------------------------------------

void SessionTable::clear() { secureZero(s_, sizeof s_); }

void SessionTable::create(uint32_t now, char token[TOKEN_HEX + 1], char csrf[TOKEN_HEX + 1]) {
  int slot = -1;
  for (int i = 0; i < GW_MAX_SESSIONS; i++) {
    if (s_[i].created == 0 || now - s_[i].created >= GW_SESSION_TTL_S) { slot = i; break; }
  }
  if (slot < 0) {  // all live: evict the oldest
    slot = 0;
    for (int i = 1; i < GW_MAX_SESSIONS; i++)
      if (s_[i].created < s_[slot].created) slot = i;
  }
  crypto::randomHex(s_[slot].token, 16);
  crypto::randomHex(s_[slot].csrf, 16);
  s_[slot].created = now ? now : 1;
  memcpy(token, s_[slot].token, TOKEN_HEX + 1);
  memcpy(csrf, s_[slot].csrf, TOKEN_HEX + 1);
}

int SessionTable::find(const char* token, uint32_t now) {
  if (!token || strlen(token) != TOKEN_HEX) return -1;
  int found = -1;
  for (int i = 0; i < GW_MAX_SESSIONS; i++) {
    bool live = s_[i].created != 0 && now - s_[i].created < GW_SESSION_TTL_S;
    bool eq = ctEqual(s_[i].token, token, TOKEN_HEX);  // always compared: constant time
    if (live && eq) found = i;
    if (s_[i].created != 0 && !live) secureZero(&s_[i], sizeof s_[i]);  // expired
  }
  return found;
}

bool SessionTable::csrfOk(int slot, const char* hdr) const {
  if (slot < 0 || slot >= GW_MAX_SESSIONS || !hdr) return false;
  return ctStrEqual(hdr, strlen(hdr), s_[slot].csrf, TOKEN_HEX);
}

void SessionTable::remove(int slot) {
  if (slot >= 0 && slot < GW_MAX_SESSIONS) secureZero(&s_[slot], sizeof s_[slot]);
}

int SessionTable::count(uint32_t now) {
  int n = 0;
  for (int i = 0; i < GW_MAX_SESSIONS; i++)
    if (s_[i].created != 0 && now - s_[i].created < GW_SESSION_TTL_S) n++;
  return n;
}

// ---- LoginThrottle --------------------------------------------------------------------------

void LoginThrottle::failed(uint32_t now) {
  fails_++;
  if (fails_ < GW_LOGIN_FREE_FAILS) return;
  // The 5th failure locks for 60 s; each failure after a lock doubles it, up to 1 h.
  lockS_ = lockS_ == 0 ? GW_LOGIN_LOCK_BASE_S : lockS_ * 2;
  if (lockS_ > GW_LOGIN_LOCK_MAX_S) lockS_ = GW_LOGIN_LOCK_MAX_S;
  lockedUntil_ = now + lockS_;
}

Recheck recheckPassword(LoginThrottle& t, uint32_t now, PasswordCheck check, const char* pw, uint32_t* waitS) {
  uint32_t w = t.waitLeft(now);
  if (waitS) *waitS = w;
  if (w) return Recheck::Locked;
  if (check && check(pw)) return Recheck::Ok;   // a right one does not clear earlier failures: only a login does
  t.failed(now);
  if (waitS) *waitS = t.waitLeft(now);
  return Recheck::Bad;
}

// ---- (1.15.5) SsoTokens ---------------------------------------------------------------------------

void SsoTokens::clear() {
  secureZero(s_, sizeof s_);
  seq_ = 0;
}

void SsoTokens::issue(uint32_t now, const uint8_t random32[32], char out[TOKEN_LEN + 1]) {
  int slot = -1;
  for (int i = 0; i < GW_SSO_MAX && slot < 0; i++)
    if (!live(s_[i], now)) slot = i;
  if (slot < 0) {   // all live: the oldest goes
    slot = 0;
    for (int i = 1; i < GW_SSO_MAX; i++)
      if (s_[i].seq < s_[slot].seq) slot = i;
  }
  base64url(random32, 32, s_[slot].tok);
  s_[slot].created = now;
  if (++seq_ == 0) seq_ = 1;
  s_[slot].seq = seq_;
  memcpy(out, s_[slot].tok, TOKEN_LEN + 1);
}

bool SsoTokens::consume(const char* token, uint32_t now) {
  size_t n = token ? strnlen(token, TOKEN_LEN + 1) : 0;
  int found = -1;
  for (int i = 0; i < GW_SSO_MAX; i++) {
    bool eq = ctStrEqual(token ? token : "", n, s_[i].tok, TOKEN_LEN);   // every slot, every time
    bool ok = live(s_[i], now);
    if (ok && eq && n == TOKEN_LEN) found = i;
    if (s_[i].seq != 0 && !ok) secureZero(&s_[i], sizeof s_[i]);         // expired
  }
  if (found < 0) return false;
  secureZero(&s_[found], sizeof s_[found]);                              // spent
  return true;
}

int SsoTokens::count(uint32_t now) const {
  int c = 0;
  for (int i = 0; i < GW_SSO_MAX; i++) c += live(s_[i], now) ? 1 : 0;
  return c;
}

size_t base64url(const uint8_t* in, size_t n, char* out) {
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  size_t o = 0, i = 0;
  for (; i + 2 < n; i += 3) {
    uint32_t v = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8) | in[i + 2];
    out[o++] = A[(v >> 18) & 63]; out[o++] = A[(v >> 12) & 63]; out[o++] = A[(v >> 6) & 63]; out[o++] = A[v & 63];
  }
  if (n - i == 1) {
    uint32_t v = (uint32_t)in[i] << 16;
    out[o++] = A[(v >> 18) & 63]; out[o++] = A[(v >> 12) & 63];
  } else if (n - i == 2) {
    uint32_t v = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8);
    out[o++] = A[(v >> 18) & 63]; out[o++] = A[(v >> 12) & 63]; out[o++] = A[(v >> 6) & 63];
  }
  out[o] = 0;
  return o;
}

bool ssoTokenShape(const char* s) {
  if (!s) return false;
  size_t i = 0;
  for (; s[i] && i <= SsoTokens::TOKEN_LEN; i++) {
    char c = s[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  }
  return i == SsoTokens::TOKEN_LEN;
}

// ---- PairGate -------------------------------------------------------------------------------

void PairGate::clear() {
  secureZero(code_, sizeof code_);
  expires_ = lockedUntil_ = fails_ = 0;
}

bool PairGate::start(uint32_t now, uint32_t random6) {
  if (lockedFor(now)) return false;
  snprintf(code_, sizeof code_, "%06u", (unsigned)(random6 % 1000000u));
  expires_ = now + GW_PAIR_CODE_TTL_S;
  return true;
}

PairGate::Result PairGate::attempt(const char* proofHex, const char* fingerprintHex,
                                   const char* nonceHex, uint32_t now) {
  if (lockedFor(now)) return LOCKED;
  if (!code_[0]) return NO_CODE;
  bool expired = now >= expires_;
  char ours[65];
  proto::pairProof(code_, fingerprintHex, nonceHex, ours);
  secureZero(code_, sizeof code_);  // spent, whatever happens next
  expires_ = 0;
  if (expired) return EXPIRED;
  if (!proto::sigMatches(proofHex, ours)) {
    if (++fails_ >= GW_PAIR_MAX_FAILS) {
      lockedUntil_ = now + GW_PAIR_LOCK_S;
      fails_ = 0;
    }
    return BAD_PROOF;
  }
  fails_ = 0;
  return OK;
}

// ---- (1.0.3) a generated password ------------------------------------------------------------------

const char PASSWORD_ALPHABET[] = "abcdefghijkmnpqrstuvwxyzACDEFGHJKLMNPQRTUVWXY2346789";

static int classOf(char c) { return (c >= '0' && c <= '9') ? 0 : (c >= 'a' && c <= 'z') ? 1 : 2; }

void generatePassword(char out[GEN_PASSWORD_LEN + 1], RandomBelow rnd) {
  const uint32_t n = (uint32_t)(sizeof PASSWORD_ALPHABET - 1);
  char raw[16];
  bool ok = false;
  // Draw until all three classes are in (nearly always the first time) ...
  for (int attempt = 0; attempt < 64 && !ok; attempt++) {
    bool have[3] = {false, false, false};
    for (int i = 0; i < 16; i++) {
      raw[i] = PASSWORD_ALPHABET[rnd(n) % n];
      have[classOf(raw[i])] = true;
    }
    ok = have[0] && have[1] && have[2];
  }
  if (!ok) {
    // ... else (a broken random source) put one of each where the class is missing.
    static const char kOne[3] = {'7', 'k', 'R'};
    for (int k = 0; k < 3; k++) {
      bool has = false;
      for (int i = 0; i < 16; i++) has = has || classOf(raw[i]) == k;
      if (!has) {
        // a position whose class has another member, so no class goes missing again
        for (int i = 0; i < 16; i++) {
          int cnt = 0;
          for (int j = 0; j < 16; j++) cnt += classOf(raw[j]) == classOf(raw[i]);
          if (cnt > 1) { raw[i] = kOne[k]; break; }
        }
      }
    }
  }
  size_t o = 0;
  for (int i = 0; i < 16; i++) {
    if (i && i % 4 == 0) out[o++] = '-';
    out[o++] = raw[i];
  }
  out[o] = 0;
  for (int i = 0; i < 16; i++) raw[i] = 0;
}

}  // namespace gw
