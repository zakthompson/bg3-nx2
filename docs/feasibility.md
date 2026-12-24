# Feasibility: answers to PLAN.md §2.4

Each answer says how it is known. "Unproven" means no console has confirmed it.

## Settled
- **Base project.** `zwaetschge/baldurs-gate-3-android` returns 404 (2026-12-23). We build on the MIT copy at
  `Russianranger/baldurs-gate-3-android` (18 commits, v0.2.13). A full mirror clone is in
  `$BG3NX_STORE/upstream/bg3-android.git`. The code has not been audited yet.
- **Getting the Linux build.** Steam's `download_depot 1086940 2330359` works on a Mac and gives `bin/`. Data is depot
  2378501 (155 GB). Checksums of our copy: `$BG3NX_STORE/linux-bin.sha256`.
- **PIE (§2.4 #4).** Yes: `bg3` is a PIE; `libOsiris.so` and `libBink2x64.so` are shared objects. No TEXTREL. The fixed
  addresses in upstream's loader are its own choice, not the game's need.
- **Static relocations are present.** `bg3` was linked with its relocations kept: `.rela.text` holds about 2.99 million
  entries for 90.6 MB of code. It has 43,215 named function addresses and 372,530 unwind entries. Together these
  describe 96.56% of `.text`; 3.33% is padding and 0.12% (108 KB) is unexplained so far.

## Changed from the plan
- **JIT is probably available.** The plan calls "no JIT" settled. The SVC limit is real, but kaiHEN's RO service makes
  the mapping calls for homebrew: libounce's `jitCreate` with `-lkaihen`, and `kaihenMapJitImage` for one image of
  code and data (`libkaihen/JIT.md`). RO's source sets no size limit for an image. **Unproven here** until the probe
  runs. If it passes:
  - translated code can be a file on the SD card, mapped at start, not linked into the NRO;
  - upstream's lazy JIT can be ported as the fallback, so an interpreter is not needed first.
  AOT stays the main path: published JIT code needs a second staging copy in memory.

- **Relaxed memory ordering is already in upstream.** PLAN.md §6 Tier 1 #1 expects a large gain from it. Upstream orders
  ordinary loads and stores only in functions with `PAUSE`, a memory `XCHG`, or a short body around a `LOCK` operation
  (`jit/src/lower.rs`, `strict_arm_tso_enabled` for the full mode). Its published frame rates include that gain, so little
  is left there.
- **The console's kaiHEN is new enough for the JIT calls:** 20261208.1; image mapping arrived on 2026-11-14.

## Open
- Vulkan coverage, clocks on battery, usable heap, SD speed: `platform/switch2/probe` (console queue, Q-1).
- Which data files differ between the Mac and Linux builds: needs the Linux file list (`tools/fetch_linux_manifest.sh`).
- CPU cost of translated code at Switch 2 clocks (PLAN.md Gate A). The largest risk to the project.
