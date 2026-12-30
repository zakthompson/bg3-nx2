#!/bin/bash
# build_upscalers.sh mac|switch2: Arm's ASR with runtime/src/upscale_asr.cpp as a library, if its source is there (tools/get_upscalers.sh). Prints the
# library's path, or nothing. The caller sets $BG3NX_FAST, and $BG3_MOLTENVK_DIR or $DEVKITPRO.
set -euo pipefail
cd "$(dirname "$0")/.."
asr="${BG3_UPSCALERS:-$HOME/.local/share/bg3-nx2/deps/upscalers}/asr"
[[ -d $asr/src/backends/vk ]] || exit 0
out="$BG3NX_FAST/build/upscalers-$1"
mkdir -p "$out"
flags=(-std=c++17 -O2 -DFFXM_FSR -include cstddef -include cwchar "-ffile-prefix-map=$asr=asr")
for i in include include/host include/gpu . src src/components src/components/fsr2 src/backends/vk src/backends/shared src/backends/shared/blob_accessors src/backends/shared/blob_accessors/prebuilt_shaders; do flags+=(-isystem "$asr/$i"); done
if [[ $1 == mac ]]; then cxx=clang++ ar=ar; flags+=(-I "$BG3_MOLTENVK_DIR/include")
else cxx=aarch64-none-elf-g++ ar=aarch64-none-elf-ar; read -ra more <<<"$ARCH $CPPFLAGS"; flags+=("${more[@]}" -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections); fi
objects=() pids=()
for s in runtime/src/upscale_asr.cpp "$asr"/src/{backends/vk/ffxm_vk,backends/vk/ffxm_hash,backends/shared/ffxm_shader_blobs,backends/shared/blob_accessors/ffxm_fsr2_shaderblobs,components/fsr2/ffxm_fsr2,shared/ffxm_object_management,shared/ffxm_assert}.cpp; do
  o="$out/$(basename "$s" .cpp).o"; objects+=("$o")
  warn=-w; [[ $s != runtime/* ]] || warn=-Wall
  if [[ ! -e $o || $s -nt $o || runtime/src/upscale.h -nt $o || tools/build_upscalers.sh -nt $o ]]; then "$cxx" "${flags[@]}" $warn -c "$s" -o "$o" & pids+=($!); fi
done
for p in ${pids[@]+"${pids[@]}"}; do wait "$p"; done
rm -f "$out/libupscalers.a"; "$ar" rcs "$out/libupscalers.a" "${objects[@]}" 2>/dev/null
echo "$out/libupscalers.a"
