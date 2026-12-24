#!/bin/bash
# Builds the Mac test harness: platform/mac/main.c with the runtime and the engine. Prints the program's path.
#   VULKAN=0 tools/build_mac.sh   leaves Vulkan out
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
source tools/caps.sh
out="$BG3NX_FAST/build/mac"
mkdir -p "$out"
tools/build_rt.sh aarch64-apple-darwin >&2
sources=(platform/mac/{main,os_mac,files_mac,no_vulkan}.c platform/os/{sync,fds,linux_misc,stdio}.c
  runtime/src/{elf_loader,sysv_dispatch,threads,nxi_load,libc_shim,libc_nx2,stubs_shim,alsa_bridge,pulse_bridge,sdl2_bridge}.c)
objects=()
for s in "${sources[@]}"; do
  o="$out/$(basename "$s" .c).o"
  objects+=("$o")
  # Rebuild when the source or any header is newer.
  if [[ ! -e $o || $s -nt $o || -n $(find runtime/include platform/os runtime/src -name '*.h' -newer "$o" | head -1) ]]; then
    clang -std=gnu11 -O2 -g -Wall -Iruntime/include -Iplatform/os/include -c "$s" -o "$o"
  fi
done
clang -g "${objects[@]}" "$BG3NX_FAST/build/rt/aarch64-apple-darwin/release/libbg3rt.a" -o "$out/bg3-mac"
echo "$out/bg3-mac"
