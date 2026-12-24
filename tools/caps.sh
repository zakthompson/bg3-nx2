# tools/caps.sh: resource caps for heavy work on the shared Mac. Source it from every build script.
# Few jobs at background QoS, the same scheme as ff7-recomp-nx, which shares this machine.
#   BG3NX_JOBS        parallel jobs (default 3); also exported to CMake and Cargo
#   BG3NX_FOREGROUND  1 = no background QoS
if [ "$(uname -s)" = Darwin ]; then
  BG3NX_JOBS="${BG3NX_JOBS:-3}"
  CMAKE_BUILD_PARALLEL_LEVEL="$BG3NX_JOBS"
  CARGO_BUILD_JOBS="$BG3NX_JOBS"
  export BG3NX_JOBS CMAKE_BUILD_PARALLEL_LEVEL CARGO_BUILD_JOBS
  case "$-" in
    *i*) ;;
    *) if [ "${BG3NX_FOREGROUND:-0}" != 1 ] && command -v taskpolicy >/dev/null 2>&1; then
         taskpolicy -b -p $$ >/dev/null 2>&1 || true
       fi ;;
  esac
fi
