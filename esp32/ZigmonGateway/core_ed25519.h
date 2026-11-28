// ZIGMon ESP32 Gateway - Ed25519 signature verification (RFC 8032), for the release key's
// signature over esp32/dist/firmware.json (updates from GitHub, core_ghupdate.h).
//
// mbedTLS has no Ed25519, so this is the verify half of TweetNaCl (Bernstein, Janssen, Lange,
// Schwabe; public domain, https://tweetnacl.cr.yp.to/) with its SHA-512, made C++-clean (no
// shifts of negative numbers) and strict: a signature's s must be below the group order L, as
// OpenSSL and RFC 8032 require. Portable and unit-tested natively against OpenSSL signatures
// (esp32/tests/test_ghupdate.cpp). Verification only, of public data: no secret, so no
// constant-time concerns. Slow but small (a few hundred ms on an ESP32-S3), ~3 KB of stack.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace ed25519 {

// SHA-512, streaming.
struct Sha512 {
  uint64_t h[8];
  uint8_t buf[128];
  uint64_t total;
  size_t fill;
};
void sha512Begin(Sha512* s);
void sha512Update(Sha512* s, const uint8_t* p, size_t n);
void sha512Finish(Sha512* s, uint8_t out[64]);

// True when sig (64 bytes) is pub's (32 bytes) signature over msg.
bool verify(const uint8_t sig[64], const uint8_t pub[32], const uint8_t* msg, size_t len);

}  // namespace ed25519
}  // namespace gw
