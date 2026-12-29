#!/usr/bin/env bash
# The translation that the console makes at its first start has to be the one that build_aot.sh's programs make, byte for byte.
# Both on this Mac, about 1 GB of memory. usage: test_translate.sh   (after build_mac.sh; needs the game's program files)
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
bin="$HOME/.local/share/bg3-nx2/game-bin"
dir="$(mktemp -d)"
trap 'rm -rf "$dir"' EXIT
export CARGO_TARGET_DIR="$BG3NX_FAST/build/jit"
(cd jit && cargo +1.97.0 build --profile tools --locked --bin bg3-aot --bin bg3-link 2>&1 | tail -1)
"$CARGO_TARGET_DIR/tools/bg3-aot" "$bin" "$dir/a.bin" --jobs 3 > "$dir/log" 2>&1 || { tail -5 "$dir/log"; exit 1; }
"$CARGO_TARGET_DIR/tools/bg3-link" "$dir/a.bin" "$bin" "$dir/a.nxi" > "$dir/log" 2>&1 || { tail -5 "$dir/log"; exit 1; }
"$BG3NX_FAST/build/mac/bg3-mac" --translate "$bin" "$dir/b.nxi" 3 2>&1 | grep 'translate\]'
cmp "$dir/a.nxi" "$dir/b.nxi" && echo "the same: $(shasum -a 256 < "$dir/a.nxi" | cut -c1-64)"
tools/test_hooks.sh "$dir/a.nxi" # and the engine's changes have to fit it
