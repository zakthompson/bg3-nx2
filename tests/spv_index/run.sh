#!/usr/bin/env bash
# run.sh <folder for the results>: rewrites shaders like the game's (runtime/src/spv_index.c) and has the results validated.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd) out=$1
command -v spirv-as > /dev/null || { echo "skipped: no spirv-tools"; exit 0; }
clang -std=gnu11 -g -O1 -fsanitize=address,undefined -Wall -Wextra "$here/../spv_index_test.c" "$here/../../runtime/src/spv_index.c" -o "$out/spv_index_test"
try() { # <places expected> <reads left> <arguments of make.py…>
  local want=$1 left=$2 f="$out/spv_index"; shift 2
  python3 "$here/make.py" "$@" > "$f.txt"
  spirv-as --target-env vulkan1.0 "$f.txt" -o "$f.spv"
  spirv-val --target-env vulkan1.2 "$f.spv"
  rm -f "$f.new.spv"
  local got; got=$("$out/spv_index_test" "$f.spv" "$f.new.spv")
  [[ $got == "$want" ]] || { echo "make.py $*: $got places, not $want"; exit 1; }
  if ((want)); then
    spirv-val --target-env vulkan1.2 "$f.new.spv"
    local reads; reads=$(spirv-dis --raw-id "$f.new.spv" | grep -cE 'OpImage(Fetch|Sample)')
    [[ $reads == "$left" ]] || { echo "make.py $*: $reads reads, not $left"; exit 1; }
  fi
}
try 2 2 40
try 2 2 8
try 0 0 4        # too few to be worth it
try 0 0 40 broken # a case that reads another element
echo ok
