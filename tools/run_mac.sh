#!/bin/bash
# Runs the game in the Mac test harness for a limited time.
#   tools/run_mac.sh <seconds> [arguments for the game]
# Output goes to $BG3NX_FAST/mac-run/log.txt and, with BG3_SHOT_EVERY=<seconds>, pictures of its frames beside it.
set -uo pipefail
cd "$(dirname "$0")/.."
BG3NX_FOREGROUND=1 # its timing means nothing at background priority
source tools/env.sh
out="$BG3NX_FAST/mac-run"
user="$BG3NX_FAST/${BG3NX_PROFILE:-mac-user}" # another folder there for other saves, such as mac-act3
mkdir -p "$out" "$user"
if pgrep -qf "$BG3NX_FAST/build/mac/bg3-mac"; then echo "it is already running" >&2; exit 1; fi
rm -f "$out"/shot-*.bmp "$out"/film-*.bmp "$out/profile.txt" "$out/stacks.bin" # an old one could pass for this run's
export BG3_SHOT_DIR="$out" BG3_PAD_FILE="$out/pad.txt"
: >"$BG3_PAD_FILE" # what tools/pad.sh writes to
export BG3_ORDER_CACHE="${BG3_ORDER_CACHE-$BG3NX_FAST/models.bin}" # as on the console, which can use the same file; empty: none
export MVK_CONFIG_LOG_LEVEL="${MVK_CONFIG_LOG_LEVEL:-1}" # errors only
export MVK_CONFIG_SHOULD_MAXIMIZE_CONCURRENT_COMPILATION=1 # it would compile one shader at a time
[ "${BG3_PIECES:-0}" = 1 ] && export MIMALLOC_ARENA_EAGER_COMMIT=0 MIMALLOC_EAGER_COMMIT=0 MIMALLOC_PURGE_DELAY="${MIMALLOC_PURGE_DELAY:-500}"
export MIMALLOC_ARENA_RESERVE="${MIMALLOC_ARENA_RESERVE:-65536}" MIMALLOC_PURGE_DELAY="${MIMALLOC_PURGE_DELAY:--1}" # as on the console; see platform/switch2/main.c
seconds=$1; shift # BG3NX_IMAGE: another translation in aot/, to compare; BG3NX_GAME: another folder with bin and Data
"$BG3NX_FAST/build/mac/bg3-mac" "${BG3NX_GAME:-$BG3NX_STORE/game-linux}" "$BG3NX_FAST/aot/${BG3NX_IMAGE:-bg3.nxi}" "$user" --no-crash-reporter -startInControllerMode "$@" >"$out/log.txt" 2>&1 &
game=$!
end=$((SECONDS + seconds))
while ((SECONDS < end)) && kill -0 $game 2>/dev/null; do sleep 0.25; done
# At the end of its time it lists where every thread is.
kill -USR1 $game 2>/dev/null && sleep 1
if kill -9 $game 2>/dev/null; then echo "stopped after $seconds s"; wait $game 2>/dev/null; else wait $game; echo "ended by itself: exit code $?"; fi
echo "$out/log.txt: $(wc -l <"$out/log.txt") lines"
