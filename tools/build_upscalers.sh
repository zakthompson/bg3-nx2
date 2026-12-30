#!/bin/bash
# build_upscalers.sh mac|switch2: Arm's ASR and AMD's FSR 3 with runtime/src/upscale_*.cpp as a library, those whose sources are there: $BG3_UPSCALERS/asr
# and $BG3_UPSCALERS/ffx1. Prints what to give the compiler (-DBG3_ASR, -DBG3_FSR3), and in a second line the library; nothing if there is none.
# The caller sets $BG3NX_FAST, and $BG3_MOLTENVK_DIR or $DEVKITPRO.
set -euo pipefail
cd "$(dirname "$0")/.."
deps="${BG3_UPSCALERS:-$HOME/.local/share/bg3-nx2/deps/upscalers}" asr="$deps/asr" ffx="$deps/ffx1/sdk" src=runtime/src
out="$BG3NX_FAST/build/upscalers-$1"
jobs_at_once=4 jobs=() defines=()
common=(-std=c++17 -O2 "-ffile-prefix-map=$deps=upscalers")
if [[ $1 == mac ]]; then cxx=clang++ ar=ar; common+=(-I "$BG3_MOLTENVK_DIR/include")
else cxx=aarch64-none-elf-g++ ar=aarch64-none-elf-ar; read -ra more <<<"$ARCH $CPPFLAGS"; common+=("${more[@]}" -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections); fi
mkdir -p "$out"
objects=()
one() { # one <source> <flags...>
  local s=$1 o; shift; o="$out/$(basename "$s" .cpp).o"; objects+=("$o")
  if [[ -e $o && ! $s -nt $o && ! tools/build_upscalers.sh -nt $o && -z $(find $src/upscale.h $src/upscale_vk.h $src/upscale_compat.h -newer "$o") ]]; then return; fi
  while (( $(jobs -rp | wc -l) >= jobs_at_once )); do sleep 0.1; done
  local warn=-w; [[ $s != $src/* ]] || warn=-Wall
  "$cxx" "${common[@]}" "$@" $warn -c "$s" -o "$o" & jobs+=($!)
}
if [[ -d $asr/src/backends/vk ]]; then
  f=(-DFFXM_FSR -include cstddef -include cwchar)
  for i in include include/host include/gpu . src src/components src/components/fsr2 src/backends/vk src/backends/shared src/backends/shared/blob_accessors src/backends/shared/blob_accessors/prebuilt_shaders; do f+=(-isystem "$asr/$i"); done
  for s in $src/upscale_asr.cpp "$asr"/src/{backends/vk/ffxm_vk,backends/vk/ffxm_hash,backends/shared/ffxm_shader_blobs,backends/shared/blob_accessors/ffxm_fsr2_shaderblobs,components/fsr2/ffxm_fsr2,shared/ffxm_object_management,shared/ffxm_assert}.cpp; do one "$s" "${f[@]}"; done
  defines+=(-DBG3_ASR)
fi
if [[ -d $ffx/src/backends/vk && -d $ffx/src/backends/shared ]]; then
  table="$out/fsr3_shaders.cpp"
  if [[ ! -e $table || tools/make_fsr3_shaders.py -nt $table ]]; then python3 -I tools/make_fsr3_shaders.py "$ffx" "$table" >&2; fi
  # Its room for a context is for characters of two bytes; here they have four. And room for this upscaler only, not for all that the SDK has: 11 steps
  types=include/FidelityFX/host/ffx_types.h; mkdir -p "$out/$(dirname $types)"
  sed -e 's/^#define FFX_SDK_DEFAULT_CONTEXT_SIZE .*/#define FFX_SDK_DEFAULT_CONTEXT_SIZE (1024 * 256)/' -e 's/^#define FFX_MAX_PASS_COUNT .*/#define FFX_MAX_PASS_COUNT (16)/' \
    -e 's/^#define FFX_MAX_RESOURCE_COUNT .*/#define FFX_MAX_RESOURCE_COUNT (128)/' -e 's/^#define FFX_MAX_GPU_JOBS .*/#define FFX_MAX_GPU_JOBS (64)/' "$ffx/$types" > "$out/types"
  if cmp -s "$out/types" "$out/$types"; then rm "$out/types"; else mv "$out/types" "$out/$types"; fi
  f=(-isystem "$out/include" -DFFX_FSR3UPSCALER -include $src/upscale_compat.h)
  for i in include include/FidelityFX/gpu src/shared src/components src/backends/shared src/backends/vk src; do f+=(-isystem "$ffx/$i"); done
  for s in $src/upscale_fsr3.cpp "$table" "$ffx"/src/{components/fsr3upscaler/ffx_fsr3upscaler,backends/vk/ffx_vk,shared/ffx_object_management,shared/ffx_assert,shared/ffx_message,shared/ffx_breadcrumbs_list}.cpp; do one "$s" "${f[@]}"; done
  defines+=(-DBG3_FSR3)
fi
(( ${#defines[@]} )) || exit 0
one $src/upscale_vk.cpp
for p in ${jobs[@]+"${jobs[@]}"}; do wait "$p"; done
rm -f "$out/libupscalers.a"; "$ar" rcs "$out/libupscalers.a" "${objects[@]}" 2>/dev/null
echo "${defines[*]}"; echo "$out/libupscalers.a"
