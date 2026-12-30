#!/bin/bash
# test_upscalers.sh: ASR and FSR 3.1 on the Mac's graphics chip with an even test picture (tests/upscale_picture_test.cpp). Needs $BG3NX_FAST with
# the Mac's build in it; without the upscalers' sources there is nothing to test.
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
lib="$BG3NX_FAST/build/upscalers-mac/libupscalers.a" out="$BG3NX_FAST/build/tests"
[[ -e $lib ]] || { echo "upscale_picture: no upscalers, not tested"; exit 0; }
mkdir -p "$out"
clang++ -std=c++17 -O1 -g -Wall -I"$BG3_MOLTENVK_DIR/include" tests/upscale_picture_test.cpp "$lib" -o "$out/upscale_picture_test"
export MVK_CONFIG_LOG_LEVEL=1
pids=() bad=0
for w in asr fsr3; do "$out/upscale_picture_test" $w > "$out/upscale_picture-$w.log" 2>&1 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || bad=1; done
for w in asr fsr3; do grep "WRONG\|^upscale_picture\|line " "$out/upscale_picture-$w.log" || true; done
exit $bad
