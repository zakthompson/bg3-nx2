#!/usr/bin/env bash
# Builds the engine for the console and for this Mac. Prints the two libraries' paths.
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
export CARGO_TARGET_DIR="$BG3NX_FAST/build/rt"
cd rt
RUSTFLAGS="-C relocation-model=pic -C target-cpu=cortex-a78c" cargo +1.97.0 build --release --locked --target aarch64-unknown-none
cargo +1.97.0 build --release --locked --target aarch64-apple-darwin
ls "$CARGO_TARGET_DIR"/aarch64-{unknown-none,apple-darwin}/release/libbg3rt.a
