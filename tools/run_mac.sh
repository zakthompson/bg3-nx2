#!/bin/bash
# Runs the game in the Mac test harness for a limited time.
#   tools/run_mac.sh <seconds> [arguments for the game]
# Output goes to $BG3NX_FAST/mac-run/log.txt and, with BG3_SHOT_EVERY=<seconds>, pictures of its frames beside it.
set -uo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
out="$BG3NX_FAST/mac-run"
user="$BG3NX_FAST/mac-user"
mkdir -p "$out" "$user"
rm -f "$out"/shot-*.bmp
export BG3_SHOT_DIR="$out"
seconds=$1; shift
"$BG3NX_FAST/build/mac/bg3-mac" "$BG3NX_STORE/game-linux" "$BG3NX_FAST/aot/bg3.nxi" "$user" --no-crash-reporter "$@" >"$out/log.txt" 2>&1 &
game=$!
for ((i = 0; i < seconds * 4; i++)); do kill -0 $game 2>/dev/null || break; sleep 0.25; done
# At the end of its time it lists where every thread is.
kill -USR1 $game 2>/dev/null && sleep 1
if kill -9 $game 2>/dev/null; then echo "stopped after $seconds s"; wait $game 2>/dev/null; else wait $game; echo "ended by itself: exit code $?"; fi
echo "$out/log.txt: $(wc -l <"$out/log.txt") lines"
