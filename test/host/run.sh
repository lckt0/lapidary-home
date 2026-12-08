#!/bin/sh
# Builds src/cloud_crypto.h on this PC against the BearSSL sources shipped with
# the ESP8266 framework and checks it against Python's hmac module.
set -eu
cd "$(dirname "$0")"
B=${BEARSSL:-$HOME/.platformio/packages/framework-arduinoespressif8266/tools/sdk/ssl/bearssl}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
mkdir -p "$out/inc/bearssl"
for h in "$B"/inc/*.h; do ln -s "$h" "$out/inc/bearssl/"; done
cc -O1 -c -I"$B/inc" -I"$B/src" "$B/src/mac/hmac.c" "$B/src/hash/sha2small.c" "$B/src/codec/dec32be.c" "$B/src/codec/enc32be.c"
mv ./*.o "$out/"
c++ -std=c++17 -O1 -I"$out/inc" -I"$B/inc" cloud_crypto_test.cpp "$out"/*.o -o "$out/test"
"$out/test" > "$out/got"
python3 -I - "$out/got" <<'PY'
import hmac, hashlib, sys
key = bytes.fromhex("7c" * 32)
sn, dn = "00112233445566778899aabbccddeeff", "ffeeddccbbaa99887766554433221100"
h = lambda k, m: hmac.new(k, m.encode(), hashlib.sha256).digest()
session = h(key, "lh1|session|" + sn + "|" + dn)
body = '{"t":"result","rid":7,"ok":true}'
want = {
    "dev": h(key, "lh1|dev|" + sn + "|" + dn).hex(),
    "srv": h(key, "lh1|srv|" + dn + "|" + sn).hex(),
    "session": session.hex(),
    "tag-d0": h(session, "d:0:" + body).hex()[:32],
    "tag-s12345": h(session, "s:12345:" + body).hex()[:32],
    "eq": "1 0",
}
got = dict(line.split(" ", 1) for line in open(sys.argv[1]).read().splitlines())
bad = [k for k in want if got.get(k) != want[k]]
for k in bad:
    print(f"MISMATCH {k}: got {got.get(k)} want {want[k]}")
print("cloud crypto: " + ("FAIL" if bad else "ok (%d values)" % len(want)))
sys.exit(1 if bad else 0)
PY
