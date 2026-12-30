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
  # Arm's shaders come compiled. In "performance" the picture is kept in 8 bits, tone mapped: 509 times the usual brightness and more become 1.0, and
  # that is undone with 1/65504, so a small bright light came back as up to 65504 times it. The game sees that and closes its eye: black, then slowly
  # back. So 1.0 now stands for 511. And what they write into the picture stays a number from 0 to 64000, whatever the 16 bits have made of it.
  if [[ ! -e $out/asr/done || tools/build_upscalers.sh -nt $out/asr/done ]]; then
    rm -rf "$out/asr"; mkdir -p "$out/asr"
    cp "$asr"/src/backends/shared/blob_accessors/prebuilt_shaders/{ffxm_fsr2_{accumulate,rcas}_pass_fs,ffxm_fsr2_compute_luminance_pyramid_pass}_16bit_*.h "$out/asr/"
    python3 -I - "$out/asr" >&2 <<'PATCH'
import glob, re, struct, sys
word = lambda v: struct.unpack('<I', struct.pack('<f', v))[0]
def calm(w): # The mean brightness, by which the picture is brought into the range of 8 and 16 bits.
    # 1. It is a mean of logarithms, and then 100 times what it stands for, in 16 bits. One point above their range, or a mean above 655, makes the exposure 0 and
    #    the picture black. No point counts for more than exp(6.4) = 602 now; NMin also gets rid of what is no number.
    # 2. It follows the picture within a second. When the picture has become 30 times darker, at a cut from a fire to a dark room, nothing of it was left in 8 bits
    #    until then: black, and then it faded in. A change to twice or half as bright (0.7) or more is now followed at once.
    i, body, logs, means, made, one, yes = 5, 0, [], [], {}, 0, 0
    while i < len(w):
        n, op = w[i] >> 16, w[i] & 0xffff
        if op == 11: ext = w[i + 1]
        elif op == 20: yes = w[i + 1]                                              # OpTypeBool
        elif op == 22 and w[i + 2] == 32: f32 = w[i + 1]
        elif op == 54 and not body: body = i
        elif op == 131: made[w[i + 2]] = w[i + 3]                                  # OpFSub: 1 - exp(-time)
        elif op == 43 and w[i + 1] == f32 and w[i + 3] == word(1): one = w[i + 2]
        elif op == 12 and w[i + 1] == f32 and w[i + 4] == 28: logs.append(i)       # OpExtInst, Log
        elif op == 12 and w[i + 1] == f32 and w[i + 4] == 50 and made.get(w[i + 6]) == one: means.append(i) # Fma(new - before, that, before)
        i += n
    if not (yes and one and logs and means): sys.exit("Arm's shader for the brightness has changed")
    w, new = list(w), w[3] + 2
    for at in sorted(logs + means, reverse=True):
        if w[at + 4] == 28:
            to = w[at + 2]
            w[at + 2] = new
            w[at + 6:at + 6] = [7 << 16 | 12, f32, to, ext, 79, new, w[3]]
            new += 1
        else:
            much, part = w[at + 5], w[at + 6]
            w[at + 6] = new + 2
            w[at:at] = [6 << 16 | 12, f32, new, ext, 4, much, 5 << 16 | 186, yes, new + 1, new, w[3] + 1, 6 << 16 | 169, f32, new + 2, new + 1, one, part] # FAbs, OpFOrdGreaterThan, OpSelect
            new += 3
    w[body:body] = [4 << 16 | 43, f32, w[3], word(6.4), 4 << 16 | 43, f32, w[3] + 1, word(0.7)]
    w[3] = new
    return w, len(logs) + len(means)
def patched(w): # words of SPIR-V; returns them, and how many places of both kinds
    i, body, types, out, eps, stores = 5, 0, {}, set(), [], []
    while i < len(w):
        n, op = w[i] >> 16, w[i] & 0xffff
        if op == 11: ext = w[i + 1]                                                  # OpExtInstImport
        elif op == 22 and w[i + 2] == 32: f32 = w[i + 1]                             # OpTypeFloat
        elif op == 23 and w[i + 2] == f32 and w[i + 3] == 3: v3 = w[i + 1]           # OpTypeVector
        elif op == 32: types[w[i + 1]] = w[i + 3]                                    # OpTypePointer
        elif op == 59 and w[i + 3] == 3 and types[w[i + 1]] == v3: out.add(w[i + 2]) # OpVariable, an output: of those only the pictures have three parts
        elif op == 43 and w[i + 1] == f32 and w[i + 3] == word(1 / 65504): eps.append(i + 3)
        elif op == 54 and not body: body = i                                         # the first OpFunction; constants go before it
        elif op == 62 and w[i + 1] in out: stores.append(i)
        i += n
    if not stores: return w, 0, 0
    w, new = list(w), w[3]
    for at in eps: w[at] = word(1 / 511)
    for k, at in enumerate(reversed(stores)): # NClamp, which also makes 0 of what is no number
        w[at:at + 3] = [8 << 16 | 12, v3, new + 4 + k, ext, 81, w[at + 2], new + 2, new + 3, 3 << 16 | 62, w[at + 1], new + 4 + k]
    w[body:body] = [4 << 16 | 43, f32, new, 0, 4 << 16 | 43, f32, new + 1, word(64000), 6 << 16 | 44, v3, new + 2, new, new, new, 6 << 16 | 44, v3, new + 3, new + 1, new + 1, new + 1]
    w[3] = new + 4 + len(stores)
    return w, len(eps), len(stores)
done = [0, 0, 0]
logs = 0
for name in glob.glob(sys.argv[1] + '/*.h'):
    t = open(name).read()
    m = re.search(r'(_data\[\] = \{)([^}]*)(\};)', t)
    if not m: continue # a table of them
    b = bytes(int(x, 16) for x in re.findall(r'0x[0-9a-f]+', m[2]))
    w, a, c = struct.unpack(f'<{len(b) // 4}I', b), 0, 0
    if 'luminance' in name: w, n = calm(w); logs += n
    else: w, a, c = patched(w)
    b2 = struct.pack(f'<{len(w)}I', *w)
    t = t[:m.start(2)] + ','.join(f'0x{x:02x}' for x in b2) + t[m.end(2):]
    t, sized = re.subn(rf'(_size = ){len(b)};', rf'\g<1>{len(b2)};', t)
    if sized != 1: sys.exit(f'{name}: not as expected')
    open(name, 'w').write(t)
    done = [done[0] + bool(c), done[1] + a, done[2] + c]
if not done[1] or not done[2] or not logs: sys.exit("Arm's shaders have changed")
print(f'ASR: {done[0]} shaders, {done[2]} outputs kept in bounds, {done[1]} constants, {logs} brightnesses')
PATCH
    touch "$out/asr/done"
  fi
  f=(-DFFXM_FSR -include cstddef -include cwchar -isystem "$out/asr")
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
