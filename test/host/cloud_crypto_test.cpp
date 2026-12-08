// Prints the cloud protocol values computed by the firmware's own code
// (src/cloud_crypto.h, BearSSL) for fixed inputs; run.sh compares them with
// an independent HMAC implementation.
#include <cstdio>

#include "../../src/cloud_crypto.h"

using namespace cloudcrypto;

int main() {
  uint8_t key[32];
  if (!fromHex("7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c7c", key, 32)) return 1;
  const char* sn = "00112233445566778899aabbccddeeff";
  const char* dn = "ffeeddccbbaa99887766554433221100";
  uint8_t mac[32], session[32];
  char hex[65];
  handshakeMac(key, "lh1|dev|", sn, dn, mac);
  toHex(mac, 32, hex);
  printf("dev %s\n", hex);
  handshakeMac(key, "lh1|srv|", dn, sn, mac);
  toHex(mac, 32, hex);
  printf("srv %s\n", hex);
  handshakeMac(key, "lh1|session|", sn, dn, session);
  toHex(session, 32, hex);
  printf("session %s\n", hex);
  // Sealed frames: tag || ChaCha20 ciphertext.
  auto seal = [&](char dir, uint32_t counter, const char* body) {
    uint8_t buf[256], dirKey[32], tag[FRAME_TAG];
    size_t len = strlen(body);
    memcpy(buf, body, len);
    directionKey(session, dir, dirKey);
    chacha(dirKey, counter, buf, len);
    frameTag(session, dir, counter, buf, len, tag);
    char out[2 * (FRAME_TAG + sizeof(buf)) + 1];
    toHex(tag, FRAME_TAG, out);
    toHex(buf, len, out + 2 * FRAME_TAG);
    printf("seal-%c%u %s\n", dir, (unsigned)counter, out);
  };
  seal('d', 0, "{\"t\":\"result\",\"rid\":7,\"ok\":true}");
  seal('s', 5, "{\"t\":\"sync\"}");
  printf("eq %d %d\n", equalConstantTime("abc", "abc", 3), equalConstantTime("abc", "abd", 3));
  return 0;
}
