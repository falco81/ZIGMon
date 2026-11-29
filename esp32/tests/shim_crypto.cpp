// Native test shim: the crypto primitives of core_crypto.h over tests/vendor/mini_sha.h.
#include "../ZigmonGateway/core_crypto.h"

#include <stdio.h>
#include <stdlib.h>
#include <new>

#include "vendor/mini_aes_gcm.h"
#include "vendor/mini_sha.h"

namespace gw {
namespace crypto {

typedef mini::Hmac<mini::Sha256, 32> H256;
typedef mini::Hmac<mini::Sha1, 20> H1;
static_assert(sizeof(H256) <= 512, "shim state too big");

void sha256(const void* data, size_t len, uint8_t out[SHA256_LEN]) {
  mini::Sha256 s;
  s.init();
  s.update(data, len);
  s.final(out);
}

void hmacSha256(const uint8_t* key, size_t keyLen, const void* msg, size_t msgLen,
                uint8_t out[SHA256_LEN]) {
  H256 h;
  h.begin(key, keyLen);
  h.update(msg, msgLen);
  h.final(out);
}

void hmacSha1(const uint8_t* key, size_t keyLen, const void* msg, size_t msgLen,
              uint8_t out[SHA1_LEN]) {
  H1 h;
  h.begin(key, keyLen);
  h.update(msg, msgLen);
  h.final(out);
}

HmacSha256::HmacSha256() { new (state_) H256(); }
HmacSha256::~HmacSha256() {}
void HmacSha256::begin(const uint8_t* key, size_t keyLen) { ((H256*)state_)->begin(key, keyLen); }
void HmacSha256::update(const void* d, size_t n) { ((H256*)state_)->update(d, n); }
void HmacSha256::finish(uint8_t out[SHA256_LEN]) { ((H256*)state_)->final(out); }
void HmacSha256::reset() { ((H256*)state_)->reset(); }

static_assert(sizeof(mini::Sha256) <= 256, "shim sha state too big");
Sha256::Sha256() { new (state_) mini::Sha256(); }
Sha256::~Sha256() {}
void Sha256::begin() { ((mini::Sha256*)state_)->init(); }
void Sha256::update(const void* d, size_t n) { ((mini::Sha256*)state_)->update(d, n); }
void Sha256::finish(uint8_t out[SHA256_LEN]) { ((mini::Sha256*)state_)->final(out); }

void randomBytes(void* out, size_t len) {
  FILE* f = fopen("/dev/urandom", "rb");
  if (!f || fread(out, 1, len, f) != len) abort();
  fclose(f);
}

// (1.3) AES-256-GCM: the vendored implementation (96-bit IVs only, as the firmware uses)
bool aesGcmSeal(const uint8_t key[32], const uint8_t* iv, size_t ivLen, const uint8_t* aad, size_t aadLen,
                const uint8_t* in, size_t n, uint8_t* out, uint8_t tag[16]) {
  if (ivLen != 12) return false;
  mini::gcm(key, iv, aad, aadLen, in, n, out, tag, true);
  return true;
}

bool aesGcmOpen(const uint8_t key[32], const uint8_t* iv, size_t ivLen, const uint8_t* aad, size_t aadLen,
                const uint8_t* in, size_t n, uint8_t* out, const uint8_t tag[16]) {
  if (ivLen != 12) return false;
  uint8_t t[16];
  mini::gcm(key, iv, aad, aadLen, in, n, out, t, false);
  uint8_t d = 0;
  for (int i = 0; i < 16; i++) d |= (uint8_t)(t[i] ^ tag[i]);
  return d == 0;
}

}  // namespace crypto
}  // namespace gw
