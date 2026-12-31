#!/usr/bin/env bash
# The launcher for the console: $BG3NX_FAST/build/launcher-nx2/bg3-launcher.nro. Needs borealis and SDL3, see launcher/README.md.
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
. "$DEVKITPRO/switch2vars.sh"
unset CFLAGS CXXFLAGS CPPFLAGS LDFLAGS # the CMake file has its own
deps="${BG3_LAUNCHER_DEPS:-$HOME/.local/share/bg3-nx2/deps}" out="$BG3NX_FAST/build/launcher-nx2" log="$BG3NX_FAST/build/launcher-nx2.log"
[[ -d $deps/borealis/library && -d $deps/sdl3-brls ]] || { echo "borealis or SDL3 missing in $deps: see launcher/README.md" >&2; exit 1; }
build="$(git rev-parse --short HEAD 2>/dev/null || echo unknown)"; git diff --quiet HEAD 2>/dev/null || build+="+" # its log names it
rt="$(tools/build_rt.sh aarch64-unknown-none | tail -1)" # the translator
nice cmake -S launcher -B "$out" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/libounce/cmake/Switch2.cmake" -DBG3_DEPS="$deps" -DBG3_RT="$rt" -DBG3_BUILD="$build" -DBG3_LOAD_TRY="${BG3_LOAD_TRY:-OFF}" -DBG3_LOAD_SPLIT="${BG3_LOAD_SPLIT:-OFF}" -DBG3_SPLIT_TRY="${BG3_SPLIT_TRY:-OFF}" -DBG3_PAGE_TRY="${BG3_PAGE_TRY:-OFF}" > "$log" 2>&1 || { tail -30 "$log"; exit 1; }
nice cmake --build "$out" --target launcher-nx2 -j 4 >> "$log" 2>&1 || { grep -A6 'error:\|undefined reference\|multiple definition' "$log" | head -60; exit 1; }
# Only what the page uses. Not borealis' fonts, which aren't free: on the console the system's own are used
rm -rf "$out/romfs"; mkdir -p "$out/romfs/img" "$out/romfs/i18n/en-US" "$out/romfs/xml"
cp -R "$deps/borealis/resources/material" "$out/romfs/"
cp -R "$deps/borealis/resources/img/sys" "$out/romfs/img/"
cp -R "$deps/borealis/resources/xml/"{cells,views} "$out/romfs/xml/"
cp "$deps/borealis/resources/i18n/en-US/"{hints,scroll}.json "$out/romfs/i18n/en-US/"
elf="$(find "$out" -maxdepth 1 -name 'launcher-nx2*' -type f ! -name '*.nro' | head -1)"
"$DEVKITPRO/tools/bin/nacptool" --create "Baldur's Gate 3 (NX2)" "bg3-nx2" "$(sed -n 's/^#define BG3_VERSION "\(.*\)"/\1/p' platform/os/version.h)" "$out/launcher.nacp" > /dev/null
"$DEVKITPRO/tools/bin/elf2nro" "$elf" "$out/bg3-launcher.nro" --nacp="$out/launcher.nacp" --icon=launcher/icon.jpg --romfsdir="$out/romfs" > /dev/null
grep -A4 'launcher/.*warning:' "$log" || true
echo "$out/bg3-launcher.nro"
