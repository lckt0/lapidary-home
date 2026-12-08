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
  const char* body = "{\"t\":\"result\",\"rid\":7,\"ok\":true}";
  char tag[33];
  frameTag(session, 'd', 0, body, strlen(body), tag);
  printf("tag-d0 %s\n", tag);
  frameTag(session, 's', 12345, body, strlen(body), tag);
  printf("tag-s12345 %s\n", tag);
  printf("eq %d %d\n", equalConstantTime("abc", "abc", 3), equalConstantTime("abc", "abd", 3));
  return 0;
}
