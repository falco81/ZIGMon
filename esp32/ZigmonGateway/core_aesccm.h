// ZIGMon ESP32 Gateway - AES-128 (encryption direction only) and AES-CCM decryption (RFC 3610 /
// NIST SP 800-38C), portable and unit-tested natively (esp32/tests/test_ble.cpp, with the published
// BTHome v2 and Xiaomi MiBeacon v4/v5 example vectors). (1.3.0) What the BLE sensors' encrypted
// advertisements need: a 16-byte key, a 12- or 13-byte nonce, a 4-byte tag, a few dozen bytes.
//
// Written from FIPS-197 and SP 800-38C; the same code runs on the gateway and in the tests (a
// software AES: a packet is a few blocks, the hardware AES would not be faster for that).
// Keys are wiped from the stack after use; nothing here logs.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace gw {
namespace aes {

struct Key128 {
  uint8_t rk[176];     // the expanded key (11 round keys)
};
void expand(const uint8_t key[16], Key128* out);
void encryptBlock(const Key128& k, const uint8_t in[16], uint8_t out[16]);
// (1.4.0) The inverse cipher (FIPS-197 5.3), for AES-CBC decryption (Tuya BLE locks, tuyalock_proto.h).
void decryptBlock(const Key128& k, const uint8_t in[16], uint8_t out[16]);
// (1.4.0) AES-128-CBC without padding: n a multiple of 16; in place is fine (out == in).
bool cbcEncrypt(const uint8_t key[16], const uint8_t iv[16], const uint8_t* in, size_t n, uint8_t* out);
bool cbcDecrypt(const uint8_t key[16], const uint8_t iv[16], const uint8_t* in, size_t n, uint8_t* out);

// AES-CCM decryption and verification. nonce: 7-13 bytes; aad may be nullptr with aadLen 0;
// tagLen 4, 6, 8, 10, 12, 14 or 16. Writes ctLen bytes of plaintext to out (which may be ct itself).
// True only when the tag matches; on a mismatch out is zeroed.
bool ccmDecrypt(const uint8_t key[16], const uint8_t* nonce, size_t nonceLen, const uint8_t* aad, size_t aadLen,
                const uint8_t* ct, size_t ctLen, const uint8_t* tag, size_t tagLen, uint8_t* out);
// The same direction for the tests (and nothing else): ciphertext + tag.
bool ccmEncrypt(const uint8_t key[16], const uint8_t* nonce, size_t nonceLen, const uint8_t* aad, size_t aadLen,
                const uint8_t* pt, size_t ptLen, uint8_t* out, uint8_t* tag, size_t tagLen);

// 32 hex digits -> 16 bytes (spaces, ':' and '-' ignored). False when it is not exactly that.
bool parseKey(const char* hex, uint8_t out[16]);

}  // namespace aes
}  // namespace gw
