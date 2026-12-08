# Lapidary Home over the internet (cloud v1)

Three parts work together:

| Part | Where | Role |
|------|-------|------|
| **Bridge node** | One ESP8266 in the mesh (`src/cloud.*`) | Joins the home Wi-Fi and keeps one WebSocket to the origin. Relays the device list up and commands down. |
| **Origin** | A server (`origin/`, Go). Default `https://home.lapidary.me`, anyone can run their own. | Pairs homes with phones, relays commands, pushes live state. Keeps no history. |
| **App** | Android (`lapidary-home-android`) | Sets the bridge up on the local mesh AP, then controls every home through the origin. |

A **home** is one mesh. It is identified by `home` (16 lowercase hex characters) and secured by a
32-byte secret `key` (64 lowercase hex characters). Whoever knows the key owns the home: the app
learns it during setup and gives it to the origin when it claims the home. The key itself is never
sent by the bridge. The bridge's link is plain WebSocket (TLS does not fit in the ESP8266's heap
next to the mesh and the web server), so the protocol secures it itself: the handshake proves both
sides know the key and every later frame is encrypted and authenticated with a per-connection key.
Someone on the path can see frame sizes and timing, but can neither read, forge nor replay frames.

All MACs are HMAC-SHA256, written as lowercase hex. `K` is the 32 raw bytes of the key.

## 1. Local setup API (on every node, `http://<node>/`)

Phone on the mesh AP (`LapidaryHome` / `lapidary-home` by default). The AP address is
`10.x.y.1`, i.e. the DHCP gateway / server of that Wi-Fi network.

### `GET /api/devices`

Unchanged (see `protocol.md`). Each device's `node` object now also has:

| Field | Meaning |
|-------|---------|
| `origin` | Origin URL configured on this node, `""` if none. |
| `home` | Home id configured on this node, `""` if none. |
| `cloud` | Cloud link state of this node: `off` (no origin or not a bridge), `wifi` (waiting for the home Wi-Fi), `connecting`, `online`, `rejected` (origin refused the home: not claimed, or wrong key). |

### `POST /api/cmd` with `cmd=bridge` (extended)

Form fields: `id` (target node, may be any node of the mesh), `cmd=bridge`, `ssid`, `password`,
and optionally `origin`, `home`, `key`.

- `ssid` empty → the node stops being a bridge (cloud off too).
- `origin` given and non-empty → `home` (16 hex) and `key` (64 hex) are required; they are stored
  with the origin. `origin` must start with `https://` or `http://`, max 95 characters, no path
  (a trailing `/` is dropped).
- `origin` given and empty → cloud off, home/key cleared.
- `origin` absent → cloud settings unchanged.
- Errors: `bad_args`. On success the node restarts after 2 s.
- **Only accepted from the local web/HTTP API or the mesh, never from the origin.**

### `GET /api/cloud`

Answered by the node the phone is talking to, about itself:

```json
{ "bridge": true, "ssid": "EvWifi", "origin": "https://home.lapidary.me",
  "home": "3f9a0c1d2b4e5f60", "key": "…64 hex…", "cloud": "online" }
```

`key` is only included when the request arrives over the node's own mesh AP (not over the home
Wi-Fi side of a bridge). It lets the web UI show a pairing code and lets the app add a home that
was set up from the web UI.

### Pairing code

Text form used by the web UI, QR codes and "add home" in the app:

```
lhome:1:<home>:<key>:<origin>
```

e.g. `lhome:1:3f9a0c1d2b4e5f60:7c…e1:https://home.lapidary.me`. The origin is the rest of the
string after the fourth `:`.

## 2. Bridge ↔ origin

`GET /api/v1/hub` upgraded to a plain WebSocket (`ws://`, no TLS). For an `https://<host>` origin
the bridge connects to `<host>:80`; for `http://<host>[:port]` to that port. The reverse proxy in
front of the origin must therefore pass `/api/v1/hub` on port 80 through instead of redirecting it
to HTTPS. The handshake uses text messages, everything after it binary messages.

### Handshake

1. Origin → `{"t":"challenge","nonce":"<Sn>"}` — `Sn` 32 hex characters (16 random bytes).
2. Bridge → `{"t":"hello","home":"<home>","nonce":"<Dn>","fw":"1.1.0","mac":"<m1>"}`
   - `Dn` 32 hex characters, random.
   - `m1 = HMAC(K, "lh1|dev|" + Sn + "|" + Dn)`
3. Origin checks the home exists and `m1`. On failure it sends `{"t":"reject","reason":"unknown_home"|"bad_mac"}`
   and closes. Otherwise → `{"t":"welcome","mac":"<m2>"}` with `m2 = HMAC(K, "lh1|srv|" + Dn + "|" + Sn)`.
4. Bridge checks `m2`; on mismatch it closes and retries later.
5. Both derive the session key `S = HMAC(K, "lh1|session|" + Sn + "|" + Dn)` (32 raw bytes).

### Sealed frames

Every later message is binary: `tag || ciphertext` (encrypt-then-MAC).

- `dir` is `d` for bridge → origin and `s` for origin → bridge.
- `counter` is the count of frames already sent in that direction on this connection, starting
  at `0`.
- `ciphertext` is the JSON encrypted with ChaCha20 (RFC 7539, block counter 0), key
  `HMAC(S, "lh1|enc|" + dir)`, nonce = 4 zero bytes followed by `counter` as 64-bit little endian.
- `tag` is the first 16 raw bytes of `HMAC(S, dir + ":" + counter + ":" + ciphertext)`, with
  `counter` written in decimal.

A frame with a bad tag, or a text message, closes the connection. A new connection starts from a
new handshake, so a key/nonce pair is never reused.

### Bridge → origin

| `t` | Fields | When |
|-----|--------|------|
| `devices` | `self`, `devices` — exactly the `GET /api/devices` body | Right after the handshake, whenever a device's state/name/online flag changes (at most every 500 ms), and every 60 s. |
| `result` | `rid`, `ok`, `error`? | Answer to a `cmd`. Error codes are those of `protocol.md`, plus `forbidden` (command not allowed from the origin) and `timeout` (the target node did not answer in 10 s). |

### Origin → bridge

| `t` | Fields | Meaning |
|-----|--------|---------|
| `cmd` | `rid` (origin's number), `id` (node id, never `0`), `cmd`, `args` | Run a command. Allowed commands: every device command (`open`, `close`, `stop`, `toggle`, `move`, `jog`, `set_closed`, `set_open`, `settings`), plus `rename` and `restart`. `bridge` and `mesh` are refused with `forbidden`. |
| `sync` | – | Send a `devices` frame now. |

The origin sends a WebSocket ping every 30 s and drops a bridge that has not sent anything for
90 s. The bridge reconnects with a back-off of 5 s doubling to 60 s and never starts a
(blocking) connect while a motor is moving.

## 3. App ↔ origin (`<origin>/api/v1`)

JSON bodies. Errors: `{"error":{"code":"…","message":"…"}}`.

| HTTP | code | meaning |
|------|------|---------|
| 400 | `bad_request` | Malformed request. |
| 401 | `unauthorized` | Missing / revoked token. Forget this home's token. |
| 403 | `wrong_key` | Claim: the home exists with another key. |
| 404 | `not_found` | Unknown device. |
| 409 | `offline` | The bridge is not connected. |
| 429 | `rate_limited` | Too many requests (`Retry-After`). |
| 504 | `timeout` | The bridge did not answer in 15 s. |

Commands that reach the device but fail answer `200 {"ok": false, "error": "<device error>"}`.

### `POST /claim` (no auth)

```json
{"home": "3f9a0c1d2b4e5f60", "key": "…64 hex…", "name": "Ev", "device_name": "Galaxy S24"}
```

Creates the home if it is new (with `name`, default `Ev`), or checks the key if it exists. Returns a
token for this phone:

```json
200 {"token": "lht_…", "home": { …home object… }}
```

Rate limited per IP (10 per minute).

### Bearer calls

`Authorization: Bearer lht_…`. A token belongs to one home; an app with several homes keeps one
token per home.

| Method & path | Body / answer |
|---------------|---------------|
| `GET /home` | The home object (below). |
| `PATCH /home` | `{"name": "Yazlık"}` → home object. |
| `POST /home/cmd` | `{"id": 2874244179, "cmd": "move", "args": {"percent": 40}}` → `{"ok": true}` or `{"ok": false, "error": "not_calibrated"}`. Waits up to 15 s for the device's result. |
| `GET /home/live` | WebSocket (the token may also be given as `?token=`). The origin sends `{"t":"home","home":{…}}` at once and after every change. The app sends nothing; it reconnects on close. |
| `DELETE /session` | Revokes this token (sign out of this home on this phone). `204`. |

Home object:

```json
{
  "id": "3f9a0c1d2b4e5f60",
  "name": "Ev",
  "online": true,
  "last_seen": 1765200000000,
  "fw": "1.1.0",
  "self": 2874244179,
  "devices": [
    { "id": 2874244179, "type": "curtain", "name": "Salon perdesi", "fw": "1.1.0",
      "online": true, "local": true,
      "state": { "position": 5120, "target": 5120, "travel": 10240, "percent": 50,
                 "moving": false, "calibrated": true, "lastDirection": 1,
                 "speed": 800, "accel": 600, "invert": false },
      "node": { "bridge": true, "cloud": "online", "…": "…" } }
  ]
}
```

`last_seen` is Unix time in milliseconds. `devices` is the bridge's last list; when `online` is
false it is the last known list and every device's `online` is reported `false`.

## 4. App setup flow

1. Connect the phone to the mesh AP (Android `WifiNetworkSpecifier`, SSID/password editable,
   default `LapidaryHome` / `lapidary-home`) and bind requests to that network. The node is the
   network's gateway.
2. `GET /api/devices` and `GET /api/cloud`. If this node already has a home, offer to add it
   (pairing code from `/api/cloud`). Otherwise let the user pick the bridge node (default: the
   connected node; ideally the one closest to the router).
3. Ask for the home Wi-Fi (scan list from the phone + manual entry), its password and the origin
   (default `https://home.lapidary.me`).
4. Generate `home` (8 random bytes → 16 hex) and `key` (32 random bytes → 64 hex), store them,
   `POST /api/cmd` `id=<bridge> cmd=bridge ssid=… password=… origin=… home=… key=…`.
5. Release the AP network. When the phone has internet: `POST <origin>/api/v1/claim`.
6. Watch `GET /home` (or `/home/live`) until `online` is true (allow ~90 s: the bridge restarts
   and may move the mesh to the router's channel, which restarts every node once more).
