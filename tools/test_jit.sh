#!/usr/bin/env bash
# Runs the translator's tests as real ARM64 code on this Mac. A debug build: quick to compile, with assertions on.
# The code generation tests run for both generators: the main one, and Cranelift, which does what the first can't.
# usage: test_jit.sh [test name filter]
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
export CARGO_TARGET_DIR="$BG3NX_FAST/build/jit-test"
cd jit
cargo +1.97.0 test --locked --no-run
cargo +1.97.0 test --locked --no-fail-fast -- "$@" &
SE64_JIT_NO_DYNAREC=1 cargo +1.97.0 test --locked --no-fail-fast --test codegen -- "$@" && second=0 || second=$?
wait $! && exit $second
