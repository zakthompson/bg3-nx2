#!/usr/bin/env bash
# Builds the engine for the console and for this Mac. Prints the libraries' paths.
# usage: build_rt.sh [aarch64-unknown-none | aarch64-apple-darwin]
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
export CARGO_TARGET_DIR="$BG3NX_FAST/build/rt"
cd rt
targets=("$@")
[ $# -gt 0 ] || targets=(aarch64-unknown-none aarch64-apple-darwin)
for t in "${targets[@]}"; do
  flags=
  [ "$t" = aarch64-unknown-none ] && flags="-C relocation-model=pic -C target-cpu=cortex-a78c"
  RUSTFLAGS="$flags" cargo +1.97.0 build --release --locked --target "$t"
  ls "$CARGO_TARGET_DIR/$t/release/libbg3rt.a"
done
