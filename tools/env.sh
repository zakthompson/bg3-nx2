# tools/env.sh: paths and caps. Large files live in the store, never in the repo.
# Put machine-specific values in tools/env.local.sh (git-ignored).
_here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[ -f "$_here/env.local.sh" ] && . "$_here/env.local.sh"
: "${BG3NX_STORE:?set BG3NX_STORE in tools/env.local.sh}"
# Compiler output and tools: many small reads, so on the internal SSD. The store is a USB hard disk.
BG3NX_FAST="${BG3NX_FAST:-$HOME/.local/share/bg3-nx2}"
# For the Mac test harness: the "MoltenVK" folder inside Khronos's release archive that has include/ and dynamic/.
BG3_MOLTENVK_DIR="${BG3_MOLTENVK_DIR:-$BG3NX_STORE/tools/moltenvk-1.4.2/MoltenVK/MoltenVK}"
BG3_MOLTENVK="$BG3_MOLTENVK_DIR/dynamic/dylib/macOS/libMoltenVK.dylib"
export BG3_MOLTENVK_DIR BG3_MOLTENVK
[ -n "${BG3NX_CONSOLE:-}" ] && export BG3NX_CONSOLE
export BG3NX_STORE BG3NX_FAST DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
. "$_here/caps.sh"
