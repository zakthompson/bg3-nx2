#!/usr/bin/env bash
# Tests platform/os on this Mac.
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
out="$BG3NX_FAST/build/tests"
mkdir -p "$out"
run() {
  clang -std=gnu11 -O2 -g -Wall -Wextra "tests/$1.c" platform/os/{sync,fds,linux_misc,stdio,pages,archive_cache}.c platform/mac/{os_mac,files_mac}.c -o "$out/$1"
  result=$("$out/$1" | tail -1) || { echo "$1: failed: $result"; return 1; }
  echo "$1: $result"
}
tests=()
for t in sync_test linux_api_test pages_test archive_cache_test; do
  run $t &
  tests+=($!)
done
for t in "${tests[@]}"; do wait "$t"; done
