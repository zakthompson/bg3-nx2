#!/usr/bin/env python3
"""make_fsr3_shaders.py <FidelityFX SDK 1.1.4's sdk folder> <output.cpp>: compiles the shaders of FSR 3's upscaler with glslangValidator and writes the
table that the SDK asks for them (ffxGetPermutationBlobByIndex), which AMD makes with a program of its own that runs on Windows only.

Only for what the game hands over: colours beyond 1, motion as large as the drawn picture and without jitter, depth that is 1 near the camera."""
import concurrent.futures, os, struct, subprocess, sys, tempfile
sdk, out = sys.argv[1:3]
gpu = sdk + '/include/FidelityFX/gpu'
# the number of the step in FfxFsr3UpscalerPass, its shader, whether it has a form with 16 bits, a choice of lanczos, and one for sharpening
STEPS = [(0, 'prepare_inputs', 0, 0, 0), (1, 'luma_pyramid', 0, 0, 0), (2, 'shading_change_pyramid', 0, 0, 0), (3, 'shading_change', 1, 0, 0), (4, 'prepare_reactivity', 1, 0, 0),
         (5, 'luma_instability', 0, 0, 0), (6, 'accumulate', 1, 1, 0), (7, 'accumulate', 1, 1, 1), (8, 'rcas', 0, 0, 0), (9, 'debug_view', 0, 0, 0), (10, 'autogen_reactive', 1, 0, 0)]
jobs = [(n, name, half, lut, sharp) for n, name, halves, luts, sharp in STEPS for half in range(halves + 1) for lut in range(luts + 1)]

def compiled(job):
    n, name, half, lut, sharp = job
    with tempfile.TemporaryDirectory() as d:
        o = d + '/s.spv'
        args = ['glslangValidator', '-V', '-e', 'main', '--target-env', 'vulkan1.1', '-S', 'comp', '-Os', '-I' + gpu, '-I' + gpu + '/fsr3upscaler', '-o', o]
        for k, v in dict(FFX_GPU=1, FFX_GLSL=1, FFX_HALF=half, FFX_FSR3UPSCALER_OPTION_UPSAMPLE_SAMPLERS_USE_DATA_HALF=0, FFX_FSR3UPSCALER_OPTION_ACCUMULATE_SAMPLERS_USE_DATA_HALF=0,
                         FFX_FSR3UPSCALER_OPTION_REPROJECT_SAMPLERS_USE_DATA_HALF=1, FFX_FSR3UPSCALER_OPTION_POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF=0, FFX_FSR3UPSCALER_OPTION_UPSAMPLE_USE_LANCZOS_TYPE=2,
                         FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE=lut, FFX_FSR3UPSCALER_OPTION_HDR_COLOR_INPUT=1, FFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS=1,
                         FFX_FSR3UPSCALER_OPTION_JITTERED_MOTION_VECTORS=0, FFX_FSR3UPSCALER_OPTION_INVERTED_DEPTH=1, FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING=sharp).items(): args.append(f'-D{k}={v}')
        r = subprocess.run(args + [f'{sdk}/src/backends/vk/shaders/fsr3upscaler/ffx_fsr3upscaler_{name}_pass.glsl'], capture_output=True, text=True)
        if r.returncode: sys.exit(f'{name}, 16 bits {half}: {r.stdout[-600:]}')
        return open(o, 'rb').read()

def bindings(code):
    """What a shader reads and writes: kind, number, name, how many. Kinds as in FfxShaderBlob."""
    w = struct.unpack(f'<{len(code) // 4}I', code)
    name, number, image, pointer, struct_, variable, i = {}, {}, {}, {}, set(), [], 5
    while i < len(w):
        n, op = w[i] >> 16, w[i] & 0xffff
        if op == 5: name[w[i + 1]] = struct.pack(f'<{n - 2}I', *w[i + 2:i + n]).split(b'\0')[0].decode()
        elif op == 71 and w[i + 2] == 33: number[w[i + 1]] = w[i + 3]
        elif op == 25: image[w[i + 1]] = w[i + 7]
        elif op == 30: struct_.add(w[i + 1])
        elif op == 32: pointer[w[i + 1]] = w[i + 3]
        elif op == 59: variable.append((w[i + 1], w[i + 2]))
        i += n
    found = {'cb': [], 'srv': [], 'uav': []}
    for t, v in variable:
        if v not in number: continue
        to = pointer[t]
        kind = 'cb' if to in struct_ else {1: 'srv', 2: 'uav'}.get(image.get(to))
        if kind: found[kind].append((number[v], name[v]))
        elif number[v] < 1000: sys.exit(f'{name[v]}: neither an image nor constants') # samplers begin at 1000
    return {k: sorted(v) for k, v in found.items()}

with concurrent.futures.ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool: codes = list(pool.map(compiled, jobs))
lines = ['// Made by tools/make_fsr3_shaders.py from the FidelityFX SDK 1.1.4 (MIT, Copyright (C) 2024 Advanced Micro Devices, Inc.)', '#include <cstdint>', '#include <cstring>',
         '#include <FidelityFX/host/ffx_fsr3upscaler.h>', '#include "ffx_shader_blobs.h"', '#include "fsr3upscaler/ffx_fsr3upscaler_private.h"',
         'static const uint32_t one[32] = {' + ', '.join(['1'] * 32) + '}, none[32] = {0};']
for i, (job, code) in enumerate(zip(jobs, codes)):
    b = bindings(code)
    w = struct.unpack(f'<{len(code) // 4}I', code)
    lines.append(f'static const uint32_t code{i}[] = {{ // {job[1]}\n' + '\n'.join(','.join(f'0x{x:x}' for x in w[k:k + 24]) + ',' for k in range(0, len(w), 24)) + '};')
    for k, v in b.items():
        lines.append(f'static const uint32_t {k}{i}[] = {{{", ".join(str(x[0]) for x in v) or 0}}};\nstatic const char *{k}_name{i}[] = {{{", ".join(chr(34) + x[1] + chr(34) for x in v) or 0}}};')
    n = [len(b[k]) for k in ('cb', 'srv', 'uav')]
    lines.append(f'static const FfxShaderBlob blob{i} = {{(const uint8_t *)code{i}, {len(code)}, {n[0]}, {n[1]}, {n[2]}, 0, 0, 0, 0, ' + ', '.join(f'{k}_name{i}, {k}{i}, one, none' for k in ('cb', 'srv', 'uav')) + '};')
lines.append('''extern "C" FfxErrorCode ffxGetPermutationBlobByIndex(FfxEffect effect, FfxPass pass, FfxBindStage, uint32_t options, FfxShaderBlob *to) {
    const uint32_t must = FSR3UPSCALER_SHADER_PERMUTATION_HDR_COLOR_INPUT | FSR3UPSCALER_SHADER_PERMUTATION_LOW_RES_MOTION_VECTORS | FSR3UPSCALER_SHADER_PERMUTATION_DEPTH_INVERTED;
    const uint32_t half = options & FSR3UPSCALER_SHADER_PERMUTATION_ALLOW_FP16 ? 1 : 0, lut = options & FSR3UPSCALER_SHADER_PERMUTATION_USE_LANCZOS_TYPE ? 1 : 0;
    const FfxShaderBlob *is = nullptr;
    if (effect != FFX_EFFECT_FSR3UPSCALER || (options & must) != must || options & FSR3UPSCALER_SHADER_PERMUTATION_JITTER_MOTION_VECTORS) return FFX_ERROR_INVALID_ARGUMENT;
    switch (pass) {''')
for n, name, halves, luts, sharp in STEPS:
    at = {(j[2], j[3]): i for i, j in enumerate(jobs) if j[0] == n}
    pick = lambda h: f'lut ? &blob{at[h, 1]} : &blob{at[h, 0]}' if luts else f'&blob{at[h, 0]}'
    lines.append(f'    case {n}: is = ' + (f'half ? ({pick(1)}) : ({pick(0)})' if halves else pick(0)) + '; break;')
lines.append('''    default: return FFX_ERROR_INVALID_ARGUMENT;
    }
    memcpy((void *)to, is, sizeof *to);
    return FFX_OK;
}
extern "C" FfxErrorCode ffxIsWave64(FfxEffect, uint32_t, bool &is) { is = false; return FFX_OK; }''')
open(out, 'w').write('\n'.join(lines) + '\n')
print(f'{len(jobs)} shaders, {sum(map(len, codes)) >> 10} KiB')
