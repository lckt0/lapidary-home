# lapidary-home

Lapidary Home origin at `home.lapidary.me`. Every Lapidary Home mesh has one bridge node (ESP8266) on the
home Wi-Fi; it keeps a WebSocket to this server (`/api/v1/hub`), and the Lapidary Home Android app controls
the home through the app API (`/api/v1/home…`). Protocol: `docs/cloud.md` in the lapidary-home repository.

- No accounts: a home is claimed with its 32-byte key (the app generates it during setup); each phone gets
  its own `lht_` token. Tokens unused for a year are dropped.
- Data: `data/origin` (SQLite: homes, keys, last device list, token hashes), owned by uid 10070.
  The keys are secrets — the backup must stay private.
- DNS: `home.lapidary.me`, proxied (orange) by Cloudflare. WebSockets must stay enabled in Cloudflare, and
  "Always Use HTTPS" must stay off for this host.
- Bridges connect over plain `ws://home.lapidary.me/api/v1/hub` (port 80; TLS does not fit in the ESP8266's
  memory, the protocol encrypts and authenticates the frames itself). Router `lhome-hub` serves that path on
  the `web` entrypoint; Traefik's HTTP→HTTPS entrypoint redirect must run at
  `--entrypoints.web.http.redirections.entrypoint.priority=1` so the router wins over it.
- Health: `GET /healthz`. Logs: `docker compose logs -f origin` (bridge online/offline, claims).
