// A small, slow, public-domain style AES-256 and GCM (NIST SP 800-38D) for the native tests only:
// tests/shim_crypto.cpp implements core_crypto.h's aesGcmSeal/aesGcmOpen with it, where the firmware
// uses mbedTLS. test_generic.cpp checks it against the GCM specification's test cases 13-16 (AES-256)
// before it trusts it.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace mini {

class Aes256 {
 public:
  void setKey(const uint8_t key[32]) {
    memcpy(rk_, key, 32);
    uint8_t t[4];
    int i = 8;
    uint8_t rcon = 1;
    while (i < 60) {
      memcpy(t, rk_ + (i - 1) * 4, 4);
      if (i % 8 == 0) {
        uint8_t x = t[0];
        t[0] = sbox(t[1]) ^ rcon;
        t[1] = sbox(t[2]);
        t[2] = sbox(t[3]);
        t[3] = sbox(x);
        rcon = xt(rcon);
      } else if (i % 8 == 4) {
        for (int k = 0; k < 4; k++) t[k] = sbox(t[k]);
      }
      for (int k = 0; k < 4; k++) rk_[i * 4 + k] = rk_[(i - 8) * 4 + k] ^ t[k];
      i++;
    }
  }
  void encrypt(const uint8_t in[16], uint8_t out[16]) const {
    uint8_t s[16];
    memcpy(s, in, 16);
    addKey(s, 0);
    for (int r = 1; r < 14; r++) {
      subShift(s);
      mix(s);
      addKey(s, r);
    }
    subShift(s);
    addKey(s, 14);
    memcpy(out, s, 16);
  }

 private:
  uint8_t rk_[240];
  static uint8_t xt(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1B : 0)); }
  static uint8_t mul(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    while (b) {
      if (b & 1) p ^= a;
      a = xt(a);
      b >>= 1;
    }
    return p;
  }
  static uint8_t inv(uint8_t a) {
    if (!a) return 0;
    uint8_t r = 1;
    // a^254 = a^-1 in GF(2^8)
    uint8_t base = a;
    int e = 254;
    while (e) {
      if (e & 1) r = mul(r, base);
      base = mul(base, base);
      e >>= 1;
    }
    return r;
  }
  static uint8_t sbox(uint8_t a) {
    uint8_t x = inv(a), s = x;
    for (int i = 0; i < 4; i++) {
      x = (uint8_t)((x << 1) | (x >> 7));
      s ^= x;
    }
    return (uint8_t)(s ^ 0x63);
  }
  void addKey(uint8_t s[16], int r) const {
    for (int i = 0; i < 16; i++) s[i] ^= rk_[r * 16 + i];
  }
  static void subShift(uint8_t s[16]) {
    uint8_t t[16];
    for (int i = 0; i < 16; i++) t[i] = sbox(s[i]);
    // column-major state: byte (row r, col c) at 4c + r; row r shifts left by r
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++) s[4 * c + r] = t[4 * ((c + r) % 4) + r];
  }
  static void mix(uint8_t s[16]) {
    for (int c = 0; c < 4; c++) {
      uint8_t* a = s + 4 * c;
      uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
      a[0] = (uint8_t)(mul(a0, 2) ^ mul(a1, 3) ^ a2 ^ a3);
      a[1] = (uint8_t)(a0 ^ mul(a1, 2) ^ mul(a2, 3) ^ a3);
      a[2] = (uint8_t)(a0 ^ a1 ^ mul(a2, 2) ^ mul(a3, 3));
      a[3] = (uint8_t)(mul(a0, 3) ^ a1 ^ a2 ^ mul(a3, 2));
    }
  }
};

// GF(2^128) multiplication of GCM (the bit order of SP 800-38D)
inline void gfmul(const uint8_t x[16], const uint8_t y[16], uint8_t out[16]) {
  uint8_t z[16] = {0}, v[16];
  memcpy(v, y, 16);
  for (int i = 0; i < 128; i++) {
    if (x[i / 8] & (0x80 >> (i % 8)))
      for (int k = 0; k < 16; k++) z[k] ^= v[k];
    bool lsb = v[15] & 1;
    for (int k = 15; k > 0; k--) v[k] = (uint8_t)((v[k] >> 1) | (v[k - 1] << 7));
    v[0] >>= 1;
    if (lsb) v[0] ^= 0xE1;
  }
  memcpy(out, z, 16);
}

inline void ghashBlocks(const uint8_t h[16], uint8_t y[16], const uint8_t* d, size_t n) {
  for (size_t i = 0; i < n; i += 16) {
    uint8_t b[16] = {0};
    memcpy(b, d + i, n - i < 16 ? n - i : 16);
    for (int k = 0; k < 16; k++) y[k] ^= b[k];
    gfmul(y, h, y);
  }
}

// GCM with a 96-bit IV. enc: in -> out encrypted, tag computed over the ciphertext.
inline void gcm(const uint8_t key[32], const uint8_t iv[12], const uint8_t* aad, size_t aadLen, const uint8_t* in,
                size_t n, uint8_t* out, uint8_t tag[16], bool enc) {
  Aes256 a;
  a.setKey(key);
  uint8_t h[16] = {0}, j0[16], ctr[16], ks[16], y[16] = {0};
  a.encrypt(h, h);
  memcpy(j0, iv, 12);
  j0[12] = j0[13] = j0[14] = 0;
  j0[15] = 1;
  memcpy(ctr, j0, 16);
  // GHASH over the AAD and the ciphertext (which is `in` when decrypting)
  ghashBlocks(h, y, aad, aadLen);
  if (!enc) ghashBlocks(h, y, in, n);
  for (size_t i = 0; i < n; i += 16) {
    for (int k = 15; k >= 12; k--)
      if (++ctr[k]) break;
    a.encrypt(ctr, ks);
    size_t m = n - i < 16 ? n - i : 16;
    for (size_t k = 0; k < m; k++) out[i + k] = in[i + k] ^ ks[k];
  }
  if (enc) ghashBlocks(h, y, out, n);
  uint8_t lens[16] = {0};
  uint64_t ab = (uint64_t)aadLen * 8, cb = (uint64_t)n * 8;
  for (int k = 0; k < 8; k++) {
    lens[7 - k] = (uint8_t)(ab >> (8 * k));
    lens[15 - k] = (uint8_t)(cb >> (8 * k));
  }
  for (int k = 0; k < 16; k++) y[k] ^= lens[k];
  gfmul(y, h, y);
  a.encrypt(j0, ks);
  for (int k = 0; k < 16; k++) tag[k] = y[k] ^ ks[k];
}

}  // namespace mini
