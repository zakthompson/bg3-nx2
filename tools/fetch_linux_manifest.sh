#!/usr/bin/env bash
# Fetches only the file list of BG3's Linux data depot (no game data).
# Shows a QR code: scan it with the Steam mobile app. The login stays in DepotDownloader's own storage.
set -euo pipefail
. "$(dirname "$0")/env.sh"
out="$BG3NX_STORE/manifests"; mkdir -p "$out"; cd "$out"
"$BG3NX_STORE/tools/depotdownloader-3.4.0/DepotDownloader" -app 1086940 -depot 2378501 \
  -os linux -osarch 64 -qr -remember-password -manifest-only -dir "$out"
ls -l "$out"
