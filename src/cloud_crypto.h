// HMAC and hex helpers of the cloud protocol (docs/cloud.md §2). Only needs
// BearSSL, so test/host can build it on a PC and check it against the origin.
#pragma once

#include <bearssl/bearssl_block.h>
#include <bearssl/bearssl_hmac.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace cloudcrypto {

class Hmac {
 public:
  Hmac(const uint8_t* key, size_t len) {
    br_hmac_key_init(&kc_, &br_sha256_vtable, key, len);
    br_hmac_init(&ctx_, &kc_, 0);
  }
  Hmac& add(const char* s) { return add(s, strlen(s)); }
  Hmac& add(const char* s, size_t len) {
    br_hmac_update(&ctx_, s, len);
    return *this;
  }
  void finish(uint8_t out[32]) { br_hmac_out(&ctx_, out); }

 private:
  br_hmac_key_context kc_;
  br_hmac_context ctx_;
};

inline void toHex(const uint8_t* data, size_t len, char* out) {
  static const char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < len; i++) {
    out[2 * i] = digits[data[i] >> 4];
    out[2 * i + 1] = digits[data[i] & 15];
  }
  out[2 * len] = '\0';
}

inline int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

inline bool fromHex(const char* hex, uint8_t* out, size_t len) {
  for (size_t i = 0; i < len; i++) {
    int hi = hexValue(hex[2 * i]), lo = hexValue(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)(hi << 4 | lo);
  }
  return true;
}

inline bool equalConstantTime(const char* a, const char* b, size_t len) {
  uint8_t diff = 0;
  for (size_t i = 0; i < len; i++) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0;
}

constexpr size_t FRAME_TAG = 16;

// Per-direction encryption key: HMAC(session, "lh1|enc|" dir).
inline void directionKey(const uint8_t session[32], char dir, uint8_t out[32]) {
  char label[10] = "lh1|enc|";
  label[8] = dir;
  label[9] = '\0';
  Hmac(session, 32).add(label).finish(out);
}

// ChaCha20 (RFC 7539) with nonce = 4 zero bytes + counter (64-bit LE), block
// counter 0; encrypts or decrypts in place.
inline void chacha(const uint8_t key[32], uint64_t counter, uint8_t* data, size_t len) {
  uint8_t iv[12] = {0};
  for (int i = 0; i < 8; i++) iv[4 + i] = (uint8_t)(counter >> (8 * i));
  br_chacha20_ct_run(key, iv, 0, data, len);
}

// Frame tag: first 16 bytes of HMAC(session, dir ":" counter ":" ciphertext).
inline void frameTag(const uint8_t session[32], char dir, uint32_t counter, const uint8_t* ciphertext,
                     size_t len, uint8_t out[FRAME_TAG]) {
  char prefix[16];
  snprintf(prefix, sizeof(prefix), "%c:%u:", dir, (unsigned)counter);
  uint8_t mac[32];
  Hmac(session, 32).add(prefix).add(reinterpret_cast<const char*>(ciphertext), len).finish(mac);
  memcpy(out, mac, FRAME_TAG);
}

// Handshake values; `out` receives 32 raw bytes.
inline void handshakeMac(const uint8_t key[32], const char* label, const char* first, const char* second,
                         uint8_t out[32]) {
  Hmac(key, 32).add(label).add(first).add("|").add(second).finish(out);
}

}  // namespace cloudcrypto
