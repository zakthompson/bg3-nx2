#!/usr/bin/env bash
# The launcher's page for this Mac, to work on it: into $BG3NX_FAST/build/launcher-mac. Needs borealis and SDL3, see launcher/README.md.
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
deps="${BG3_LAUNCHER_DEPS:-$HOME/.local/share/bg3-nx2/deps}" out="$BG3NX_FAST/build/launcher-mac"
[[ -d $deps/borealis/library && -d $deps/sdl3-brls ]] || { echo "borealis or SDL3 missing in $deps: see launcher/README.md" >&2; exit 1; }
rt="$(tools/build_rt.sh aarch64-apple-darwin | tail -1)" # the translator
nice cmake -S launcher -B "$out" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBG3_DEPS="$deps" -DBG3_RT="$rt" > "$out.log" 2>&1 || { tail -20 "$out.log"; exit 1; }
nice cmake --build "$out" --target launcher-mac -j 4 >> "$out.log" 2>&1 || { grep -A6 'error:\|Undefined symbols' "$out.log" | head -60; exit 1; }
grep -A4 'launcher/.*warning:' "$out.log" || true
echo "$out/launcher-mac"
