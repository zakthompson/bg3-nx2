#!/usr/bin/env bash
# Tests platform/os on this Mac.
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
out="$BG3NX_FAST/build/tests"
mkdir -p "$out"
for t in sync_test linux_api_test; do
  clang -std=gnu11 -O2 -g -Wall -Wextra "tests/$t.c" platform/os/*.c platform/mac/{os_mac,files_mac}.c -o "$out/$t"
  echo "$t: $("$out/$t")"
done
