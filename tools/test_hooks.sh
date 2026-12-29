#!/usr/bin/env bash
# Does every change the engine makes to the game's code still find the code it was written for? With the settings that the console
# has by itself and those of "Play". The engine leaves out what doesn't fit and says so in its log, where it is easily missed: once
# a new translation had two savings off, and only a walk through Act 3 with twice as many late pictures showed it.
# Loads the code, doesn't start the game. usage: test_hooks.sh [linked image]   (after build_mac.sh; needs the game's program files)
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
image="${1:-$HOME/.local/share/bg3-nx2/aot/bg3.nxi}"
dir="$(mktemp -d)"
trap 'rm -rf "$dir"' EXIT
mkdir "$dir/game" "$dir/user"
ln -s "$HOME/.local/share/bg3-nx2/game-bin" "$dir/game/bin"
python3 - platform/switch2/main.c > "$dir/settings" <<'P'
import re,sys
s=open(sys.argv[1]).read(); own=s[s.index('static void player_defaults'):]; own=own[:own.index('\n}')]
v={}
for k,x in re.findall(r'\{"(BG3_\w+)", "([^"]*)"\}',own)+re.findall(r'setenv\("(BG3_\w+)", "([^"]*)", 0\)',s): v.setdefault(k,x) # those of Play come first
for k,x in v.items(): print(f'{k}={x}')
P
settings=()
while IFS= read -r s; do settings+=("$s"); done < "$dir/settings"
[[ ${#settings[@]} -gt 40 ]] || { echo "test_hooks: only ${#settings[@]} settings found in main.c"; exit 1; }
env "${settings[@]}" BG3_LOAD_ONLY=1 "$BG3NX_FAST/build/mac/bg3-mac" "$dir/game" "$image" "$dir/user" > "$dir/log" 2>&1 || { tail -5 "$dir/log"; echo "test_hooks: the code doesn't load"; exit 1; }
if grep -E "(isn't|aren't) what was expected|not expected|not possible|, left [1-9]" "$dir/log"; then echo "test_hooks: failed: the above don't fit this translation"; exit 1; fi
loads="$(sed -n 's/^\[loads\] \([0-9]*\) ordered.*/\1/p' "$dir/log")"
[[ ${loads:-0} -gt 200000 ]] || { echo "test_hooks: failed: only ${loads:-0} ordered loads were changed; the translator doesn't write what quick_loads.c looks for"; exit 1; }
echo "test_hooks: ok: ${#settings[@]} settings, every change fits, $loads ordered loads"
[[ -z ${VERBOSE:-} ]] || cat "$dir/log"
