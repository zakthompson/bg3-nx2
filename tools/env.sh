# tools/env.sh: paths and caps. Large files live in the store, never in the repo.
# Put machine-specific values in tools/env.local.sh (git-ignored).
_here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[ -f "$_here/env.local.sh" ] && . "$_here/env.local.sh"
: "${BG3NX_STORE:?set BG3NX_STORE in tools/env.local.sh}"
export BG3NX_STORE DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
. "$_here/caps.sh"
