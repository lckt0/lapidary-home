#!/bin/sh
# Builds src/cloud_crypto.h on this PC against the BearSSL sources shipped with
# the ESP8266 framework and checks it against Python's hmac module and the
# cryptography package (an independent ChaCha20).
set -eu
cd "$(dirname "$0")"
B=${BEARSSL:-$HOME/.platformio/packages/framework-arduinoespressif8266/tools/sdk/ssl/bearssl}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
mkdir -p "$out/inc/bearssl"
for h in "$B"/inc/*.h; do ln -s "$h" "$out/inc/bearssl/"; done
cc -O1 -c -I"$B/inc" -I"$B/src" "$B/src/mac/hmac.c" "$B/src/hash/sha2small.c" "$B/src/codec/dec32be.c" "$B/src/codec/enc32be.c" \
  "$B/src/codec/dec32le.c" "$B/src/codec/enc32le.c" "$B/src/symcipher/chacha20_ct.c"
mv ./*.o "$out/"
c++ -std=c++17 -O1 -I"$out/inc" -I"$B/inc" cloud_crypto_test.cpp "$out"/*.o -o "$out/test"
"$out/test" > "$out/got"
python3 -I - "$out/got" <<'PY'
import hmac, hashlib, struct, sys
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms
key = bytes.fromhex("7c" * 32)
sn, dn = "00112233445566778899aabbccddeeff", "ffeeddccbbaa99887766554433221100"
h = lambda k, m: hmac.new(k, m.encode(), hashlib.sha256).digest()
session = h(key, "lh1|session|" + sn + "|" + dn)
def seal(d, counter, body):
    k = h(session, "lh1|enc|" + d)
    nonce = struct.pack("<I", 0) + b"\0" * 4 + struct.pack("<Q", counter)  # block counter + RFC 7539 nonce
    ct = Cipher(algorithms.ChaCha20(k, nonce), None).encryptor().update(body.encode())
    return (hmac.new(session, f"{d}:{counter}:".encode() + ct, hashlib.sha256).digest()[:16] + ct).hex()
want = {
    "dev": h(key, "lh1|dev|" + sn + "|" + dn).hex(),
    "srv": h(key, "lh1|srv|" + dn + "|" + sn).hex(),
    "session": session.hex(),
    "seal-d0": seal("d", 0, '{"t":"result","rid":7,"ok":true}'),
    "seal-s5": seal("s", 5, '{"t":"sync"}'),
    "eq": "1 0",
}
got = dict(line.split(" ", 1) for line in open(sys.argv[1]).read().splitlines())
bad = [k for k in want if got.get(k) != want[k]]
for k in bad:
    print(f"MISMATCH {k}: got {got.get(k)} want {want[k]}")
print("cloud crypto: " + ("FAIL" if bad else "ok (%d values)" % len(want)))
sys.exit(1 if bad else 0)
PY
