#!/usr/bin/env bash
# Downloads BG3's Linux data depot (127.8 GB over the network, 155 GB on disk) into $BG3NX_STORE/game-linux.
# Safe to stop with Ctrl+C and run again: finished parts are checked and kept.
# Shows a QR code for the Steam mobile app.
set -euo pipefail
BG3NX_FOREGROUND=1
. "$(dirname "$0")/env.sh"
out="$BG3NX_STORE/game-linux"; mkdir -p "$out"
have=$(du -sk "$out" | awk '{print $1}'); free=$(df -k "$out" | awk 'NR==2{print $4}')
if [ $((have + free)) -lt $((165 * 1000 * 1000)) ]; then
  echo "Not enough space on the store's disk: needs about 165 GB, $((free / 1000 / 1000)) GB is free." >&2; exit 1
fi
echo "Connecting to Steam; the QR code should appear within a few seconds."
"$BG3NX_FAST/depotdownloader-3.4.0/DepotDownloader" -app 1086940 -depot 2378501 \
  -manifest 2237837045496325922 -os linux -osarch 64 -qr -remember-password -validate -dir "$out"
echo "Done: $out"
