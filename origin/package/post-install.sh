#!/bin/bash
# Post-install hook: the package tooling runs post-install.sh in the package directory on the server after
# every transfer. Running it again is harmless.
set -euo pipefail
cd "$(dirname "$0")"
[ -f .env ] || install -m 600 .env.example .env
chmod 600 .env
set_env() { if grep -q "^$1=" .env; then sed -i "s|^$1=.*|$1=$2|" .env; else echo "$1=$2" >> .env; fi; }
get_env() { sed -n "s/^$1=//p" "${2:-.env}" | tail -1; }

# Cloudflare ranges: same list Traefik trusts
if [ -z "$(get_env CF_IP_RANGES)" ] && [ -f ../traefik/.env ]; then
  set_env CF_IP_RANGES "$(get_env CF_IP_RANGES ../traefik/.env)"
fi
[ -n "$(get_env CF_IP_RANGES)" ] || echo "WARNING: CF_IP_RANGES is empty — copy it from ../traefik/.env"

install -d -m 700 -o 10070 -g 10070 data/origin
