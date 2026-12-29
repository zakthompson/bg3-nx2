#!/usr/bin/env bash
# Builds the translator and measures translated against native code on this Mac.
set -euo pipefail
cd "$(dirname "$0")/../.."
. tools/env.sh
export CARGO_TARGET_DIR="$BG3NX_FAST/build/jit"; B="$BG3NX_FAST/build/cpubench"; W=tools/cpubench; mkdir -p "$B"
LLD="$(rustc +1.97.0 --print sysroot)/lib/rustlib/aarch64-apple-darwin/bin/rust-lld"
(cd jit && cargo +1.97.0 build --release --locked)
CF="-O2 -ffp-contract=off -ffreestanding" # freestanding for both: else only the native one may call memset
clang -target x86_64-unknown-linux-gnu $CF -fPIC -fno-stack-protector -fasynchronous-unwind-tables -c $W/work.c -o "$B/x86.o"
"$LLD" -flavor gnu -shared --eh-frame-hdr --hash-style=both -z max-page-size=65536 "$B/x86.o" -o "$B/work.so"
clang $CF -c $W/work.c -o "$B/native.o"
clang -O2 $W/bench.c "$B/native.o" "$CARGO_TARGET_DIR/release/libbg3jit.a" -framework CoreFoundation -o "$B/cpubench"
"$CARGO_TARGET_DIR/release/bg3-aot" "$B/work.so" "$B/work.bundle" --jobs "$BG3NX_JOBS" --no-entry-map
"$B/cpubench" "$B/work.so" "$B/work.bundle"
