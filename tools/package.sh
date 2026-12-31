#!/usr/bin/env bash
# Puts a release together from the two built programs: $BG3NX_FAST/build/bg3-nx2-<version>.zip, to be unpacked onto the SD card.
# Builds nothing itself: first tools/build_switch2.sh and tools/build_launcher_switch2.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
version="$(sed -n 's/^#define BG3_VERSION "\(.*\)"/\1/p' platform/os/version.h)"
game="$BG3NX_FAST/build/switch2/bg3-nx2.nro" launcher="$BG3NX_FAST/build/launcher-nx2/bg3-launcher.nro"
deps="${BG3_LAUNCHER_DEPS:-$HOME/.local/share/bg3-nx2/deps}" extern="$deps/borealis/library/lib/extern"
for f in "$game" "$launcher"; do
  [[ -f $f ]] || { echo "$f is missing: build it first" >&2; exit 1; }
  grep -qa "$version" "$f" || { echo "$f isn't version $version: build it again" >&2; exit 1; }
  # Paths of the computer it was built on have a name in them
  if grep -qa "$HOME" "$f"; then echo "note: $(basename "$f") names $HOME" >&2; [[ -n ${BG3_PACKAGE_ANYWAY:-} ]] || exit 1; fi
done
changed="$(git status --porcelain)"
[[ -z $changed ]] || echo "note: there are changes that aren't committed" >&2
out="$BG3NX_FAST/build/package" zip="$BG3NX_FAST/build/bg3-nx2-$version.zip"
rm -rf "$out" "$zip"
mkdir -p "$out/switch/bg3-nx2/licences"
# The homebrew menu shows a folder as the program with the folder's name, and nothing else of it: that has to be the launcher
cp "$launcher" "$out/switch/bg3-nx2/bg3-nx2.nro"
cp "$game" "$out/switch/bg3-nx2/bg3-game.nro"
cp README.md "$out/switch/bg3-nx2/README.md"
l="$out/switch/bg3-nx2/licences"
cp LICENSE "$l/bg3-nx2.txt"; cp THIRD_PARTY_NOTICES.md "$l/"
cp "$deps/borealis/LICENSE" "$l/borealis.txt"; cp "$deps/sdl3-brls/LICENSE.txt" "$l/SDL3.txt"
for n in yoga tweeny fmt switch-libpulsar nanovg nanovg-vulkan libromfs; do
  f="$(find "$extern/$n" -maxdepth 2 -iname 'licen*' | head -1)"
  [[ -n $f ]] || { echo "no licence found for $n" >&2; exit 1; }
  cp "$f" "$l/$n.txt"
done
cp launcher/zstd/LICENSE "$l/zstd.txt"
up="${BG3_UPSCALERS:-$HOME/.local/share/bg3-nx2/deps/upscalers}" # built in if they are there: tools/build_upscalers.sh
if [[ -d $up/asr/src/backends/vk ]]; then cp "$up/asr/LICENSES/MIT.txt" "$l/arm-asr.txt"; fi
if [[ -d $up/ffx1/sdk/src/backends/shared ]]; then cp "$up/ffx1/LICENSE.txt" "$l/fidelityfx.txt"; fi
sed -n '1,/\*\//p' launcher/qrcodegen/qrcodegen.h > "$l/qrcodegen.txt"
cp "$DEVKITPRO"/libounce/licenses/*.txt "$l/"
cp "$DEVKITPRO/portlibs/switch2/share/licenses/ouncevk/mesa-license.rst" "$l/mesa.txt"
cp "$DEVKITPRO/portlibs/switch2/share/licenses/kaihen/kaihen-ISC.txt" "$l/"
# Nothing of the game may be in it
if find "$out" -type f \( -name '*.pak' -o -name '*.nxi' -o -name '*.lsv' -o -name 'steam.txt' -o -name '*.so' \) | grep .; then echo "that doesn't belong into a release" >&2; exit 1; fi
(cd "$out" && zip -qr -X "$zip" switch)
unzip -l "$zip"; shasum -a 256 "$zip"
