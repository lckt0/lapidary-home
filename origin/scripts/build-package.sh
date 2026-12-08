#!/bin/bash
# build-package.sh — builds the lapidary-home origin server package on this machine.
#   → ~/Yedekler/lapidarydev-packages/packages/lapidary-home/   (compose, .env.example, post-install.sh, src/)
# Send: ~/Yedekler/lapidarydev-packages/deploy/deploy.sh [--update] lapidary-home
set -euo pipefail
cd "$(dirname "$0")/.."
DEST_ROOT=${DEST_ROOT:-$HOME/Yedekler/lapidarydev-packages}
P=$DEST_ROOT/packages/lapidary-home
mkdir -p "$P"
cp package/compose.yaml package/package.yaml package/README.md package/.env.example "$P/"
install -m 755 package/post-install.sh "$P/post-install.sh"
rm -rf "$P/src"; mkdir -p "$P/src"
git -C "$(git rev-parse --show-toplevel)" archive --format=tar HEAD:origin Dockerfile .dockerignore go.mod go.sum cmd internal | tar -x -C "$P/src"
rev=$(git rev-parse --short HEAD)
echo "$rev" > "$P/src/SOURCE-VERSION"
echo "$rev" > "$P/SOURCE-VERSION"
chmod -R a+rX "$P"
echo "ready: $P (source: $rev)"
