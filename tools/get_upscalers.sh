#!/bin/bash
# get_upscalers.sh: fetches the sources of Arm's ASR and AMD's FSR 3 (both MIT) for tools/build_upscalers.sh, at the versions this was made with, into
# $BG3_UPSCALERS (default ~/.local/share/bg3-nx2/deps/upscalers). Without them the programs are built with the game's own upscalers only.
# glslangValidator is needed too (brew install glslang).
set -euo pipefail
to="${BG3_UPSCALERS:-$HOME/.local/share/bg3-nx2/deps/upscalers}"
get() { # get <folder> <address> <version> <parts...>
  local d="$to/$1" from=$2 version=$3; shift 3
  if [[ -d $d/.git ]]; then echo "$d: there already, $(git -C "$d" rev-parse --short HEAD)"; return; fi
  mkdir -p "$to"
  git clone -q --filter=blob:none --no-checkout "$from" "$d"
  if (( $# )); then git -C "$d" sparse-checkout set "$@"; fi
  git -C "$d" checkout -q "$version"
  echo "$d: $(git -C "$d" rev-parse --short HEAD)"
}
get asr https://github.com/arm/accuracy-super-resolution-generic-library 0501f490bd9946a2e1806b5363d7ab8a9a6a5e0a
get ffx1 https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK c6efa6bf7f2027b3ec94f28578bb5965eabb9e55 \
  sdk/include/FidelityFX/gpu sdk/include/FidelityFX/host sdk/src/backends/shared sdk/src/backends/vk sdk/src/components/fsr3upscaler sdk/src/shared
command -v glslangValidator >/dev/null || echo "glslangValidator is missing: brew install glslang" >&2
