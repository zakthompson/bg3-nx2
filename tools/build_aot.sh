#!/usr/bin/env bash
# Translates the game's code and links it into the image that the engine loads.
# usage: build_aot.sh [folder with bg3, libOsiris.so and libBink2x64.so]
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
bin="${1:-$BG3NX_FAST/game-bin}"
out="$BG3NX_FAST/aot"
export CARGO_TARGET_DIR="$BG3NX_FAST/build/jit"
mkdir -p "$out"
(cd jit && cargo +1.97.0 build --profile tools --locked --bin bg3-aot --bin bg3-link)
"$CARGO_TARGET_DIR/tools/bg3-aot" "$bin" "$out/bundle.bin.new" --jobs "$BG3NX_JOBS"
"$CARGO_TARGET_DIR/tools/bg3-link" "$out/bundle.bin.new" "$bin" "$out/bg3.nxi.new"
mv "$out/bundle.bin.new" "$out/bundle.bin"
mv "$out/bg3.nxi.new" "$out/bg3.nxi"
ls -la "$out"
