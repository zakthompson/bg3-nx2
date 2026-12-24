#!/bin/bash
# Presses buttons in the game that tools/run_mac.sh is running, one after the other: pad.sh down down a "y 2000" (held for 2 s)
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
printf '%s\n' "$@" >> "$BG3NX_FAST/mac-run/pad.txt"
