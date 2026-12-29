# Feasibility: answers to PLAN.md §2.4

Each answer says how it is known. "Unproven" means no console has confirmed it.

## Settled
- **Base project.** `zwaetschge/baldurs-gate-3-android` returns 404 (2026-12-23). We build on the MIT copy at
  `Russianranger/baldurs-gate-3-android` (18 commits, v0.2.13). A full mirror clone is in
  `$BG3NX_STORE/upstream/bg3-android.git`. The code has not been audited yet.
- **Getting the Linux build.** Steam's `download_depot 1086940 2330359` works on a Mac and gives `bin/` (we have version 7214081855074270273). Data is depot
  2378501 (155 GB). Checksums of our copy: `$BG3NX_STORE/linux-bin.sha256`.
- **PIE (§2.4 #4).** Yes: `bg3` is a PIE; `libOsiris.so` and `libBink2x64.so` are shared objects. No TEXTREL. The fixed
  addresses in upstream's loader are its own choice, not the game's need.
- **Static relocations are present.** `bg3` was linked with its relocations kept: `.rela.text` holds about 2.99 million
  entries for 90.6 MB of code. It has 43,215 named function addresses and 372,530 unwind entries. Together these
  describe 96.56% of `.text`; 3.33% is padding and 0.12% (108 KB) is unexplained so far.

## Changed from the plan
- **Executable memory works (Q-1, on the console).** The plan calls "no JIT" settled; that was wrong. `jitCreate` with
  `-lkaihen` ran and republished code, about 0.3 ms per small publish. `kaihenMapJitImage` mapped 512 MB of code with
  512 MB of data in 28 ms, and code at both ends of it ran. So translated code can be a file on the SD card, and
  upstream's lazy JIT can be ported as the fallback.
- **The CPU does not slow down on battery (Q-1).** 1101 MHz in handheld on battery and on the charger, 995 MHz docked,
  measured with a counted instruction loop on an otherwise idle console at 81% battery. The GPU is not measured yet.
- **SD card (Q-1):** 757 MB/s sequential read, 0.33 ms per random 64 KB read, on a fresh 256 MB file.
- **Mac and Linux data differ.** 11 files (26.6 GB) are identical by SHA-1. The other 46 (128.4 GB) differ in content:
  sampled Mac data matched none of the Linux chunks. The Linux depot needs its own download
  (`tools/fetch_linux_data.sh`, `tools/compare_depots.py`).
- **Relaxed memory ordering is already in upstream.** PLAN.md §6 Tier 1 #1 expects a large gain from it. Upstream orders
  ordinary loads and stores only in functions with `PAUSE`, a memory `XCHG`, or a short body around a `LOCK` operation
  (`jit/src/lower.rs`, `strict_arm_tso_enabled` for the full mode). Its published frame rates include that gain, so little
  is left there.
- **The console's kaiHEN is new enough for the JIT calls:** 20261208.1; image mapping arrived on 2026-11-14.

## Vulkan and memory (Q-2, on the console)
- **Vulkan works:** OunceVK (NVK), API 1.4, subgroup size 32, BC textures, sparse binding, one 8992 MB heap shared with
  the CPU. Probe 1's failure was the probe's own fault. Q-2 changed several things at once (order, extensions, no huge
  malloc first), so which one mattered is not known. Rule for the port: start Vulkan before the text console.
- **The game's device check passes.** `CheckPhysicalDevice` names four extensions: swapchain, descriptor_indexing,
  timeline_semaphore, synchronization2. The console has all four, and the features it checks.
- **Missing, looked up by name and optional as far as the code read so far shows:** shader_stencil_export,
  memory_priority, hdr_metadata, AMD_device_coherent_memory.
- **Memory:** 7680 MB was written with 1280 MB still free, so about 8.9 GB is really usable, shared by CPU and GPU.
- **SD card:** 324.8 GB free, enough for the 155 GB of Linux data.

## Translating the game (2026-12-24, on the Mac)
- **Upstream's translator handles the whole game:** 375,599 of 375,599 functions in under a minute with 3 jobs; 270 MiB
  of ARM64 code. It traps on 2,412 instructions (`NINAH_JIT_VERBOSE=1` lists them): all AVX/AVX2/FMA or
  BMI1/BMI2, except the `hlt` at the end of `_start`, which is never reached. Our CPUID reports none of those features,
  and must not. A trap names the address, so a variant chosen some other way would show up in the log.
- **It runs correctly on Apple Silicon**, so translated code can be tested here without the console: `tools/test_jit.sh`.
- **Speed against native, Apple Silicon** (`tools/cpubench/run.sh`, same C source, same results):

  | Test | Upstream | Now |
  |---|---|---|
  | SIMD float (skinning) | 3.55x slower | 1.39x |
  | Indirect calls | 1.51x | 1.46x |
  | Memory bound | 0.96x | 0.98x |
  | Hash map | 1.76x | 1.79x |
  | Small direct calls | 2.75x | 2.48x |

  Differences below about 10% are noise (the second run shared the Mac with the tests). These are small synthetic
  loops on a different CPU, so they rank problems; they do not predict the game's frame rate.
- **Changed in the translator:** shuffles no longer wait on each other; addresses fold into the access; no jumps to the
  next instruction; the indirect-call table is twice as big (10,587 functions would have gone through a global lock on
  every indirect call, now 137). Fixed: loads with a displacement of 16 MB or more read the wrong address. This game
  version has no such load.
- **Float to integer:** values that don't fit, and NaN, now give the smallest integer as on x86. ARM saturates, which broke
  the usual conversion to u64 for large values.
- **Indirect calls** take 9 instructions instead of about 18; see "the map of entries" in architecture.md.

## Open
- CPU cost of translated code at 1.1 GHz on the console (PLAN.md Gate A). The largest risk to the project.
- Translated code expects the game image at the fixed address 0x140000000. The console randomises its layout, so that
  range can be taken on some launches; the program then says so on the screen. Not seen so far: both failed starts of
  2026-12-24 were the allocator's doing (see "Memory on the console" in architecture.md).
- GPU clock on battery.
