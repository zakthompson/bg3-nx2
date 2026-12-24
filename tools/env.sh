# tools/env.sh: paths and caps. Large files live in the store, never in the repo.
# Put machine-specific values in tools/env.local.sh (git-ignored).
_here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[ -f "$_here/env.local.sh" ] && . "$_here/env.local.sh"
: "${BG3NX_STORE:?set BG3NX_STORE in tools/env.local.sh}"
# Compiler output and tools: many small reads, so on the internal SSD. The store is a USB hard disk.
BG3NX_FAST="${BG3NX_FAST:-$HOME/.local/share/bg3-nx2}"
export BG3NX_STORE BG3NX_FAST DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
. "$_here/caps.sh"
