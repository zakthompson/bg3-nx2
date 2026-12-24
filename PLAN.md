# PLAN.md — Baldur's Gate 3 on Nintendo Switch 2 (homebrew port)

> Kickoff plan for a Claude Code session. High-level: phases, findings, decision gates, and a prioritized performance path. Verify anything marked **[VERIFY]** before building on it.

---

## 1. Goal and scope

**Goal:** Run the user's own copy of Baldur's Gate 3 on Nintendo Switch 2 as homebrew, **playable in handheld mode**. A port that only works docked is not worth shipping.

**Base:** A fork of `zwaetschge/baldurs-gate-3-android` (MIT; the original is gone, we use the copy at [`Russianranger/baldurs-gate-3-android`](https://github.com/Russianranger/baldurs-gate-3-android)). It translates the **x86-64 Linux / Steam Deck native build** of BG3 to ARM64 and already runs it on Android.

**Out of scope:** Distributing any game files or Larian/WotC assets. The user supplies their own install, the same way the Android project works. No official-port or licensing work. No cracking of anything.

**Success targets (handheld unless noted):**

**Decision (Zak, 2026-12-24):** the target for now is a *locked* 30 fps in handheld mode. Upscaling is allowed, and may be used heavily there.

| Scene | Target | Stretch |
|---|---|---|
| Act 1 (Druid Grove, Blighted Village) | Locked 30 fps | 40 fps mode (120 Hz panel) |
| Act 2 (Last Light, Moonrise) | Locked 30 fps | — |
| Act 3 Lower City (Wyrm's Rock approach, central streets) | ≥ 25 fps, smoothed with VRR | Locked 30 |
| Memory | ≤ ~8.8 GB heap (kaiHEN limit), **including** translated code and interpreter | ≤ 8 GB |
| Frame pacing | p99 frame time ≤ 50 ms in Act 1–2 | — |

"Handheld" means **on battery**. If the reported half-speed-on-battery behaviour (§2.2) is confirmed, battery is the binding case and charger numbers are a bonus.

---

## 2. Platform capabilities

### 2.1 Confirmed

Sources: the user's own kaiHEN console, and the reference projects in §2.3.

- **Homebrew access:** ✅ Switch 2 runs homebrew through **kaiHEN** custom firmware, launched from the Homebrew Menu (hold **R** while starting a game). A kaiHEN unit is available for testing.
- **Toolchain:** ✅ devkitPro / devkitA64 plus the **ounce-devkit**: libounce (the Switch 2's libnx), OunceVK, libkaihen and `libounce/cmake/Switch2.cmake`. Projects compile guest code with clang `-mcpu=cortex-a78c+crypto`.
- **Rust:** ✅ horizon-nx2 builds a Rust program for Switch 2 with nightly Rust, target `aarch64-nintendo-horizon`. That matters because upstream's `jit/` is Rust.
- **Vulkan:** ✅ via Mesa **NVK**: OunceVK, or NVK linked directly from the "Switch 2 Horizon Mesa SDK" (aw-nx2 uses 26.2.7). The upstream **direct Vulkan 1.3 bridge** retargets Vulkan → Vulkan; no API translation is needed.
- **File storage:** ✅ games load data from the SD card (`sdmc:/...`) at runtime.
- **Memory:** ✅ about **8.8 GB of heap** for a homebrew process (aw-nx2). Launching through the R-held title gives full application memory (horizon-nx2); other launch methods can close at launch.
- **Display:** ✅ VRR, a 120 Hz output request and dynamic resolution all work in homebrew (horizon-nx2). There's no HDR, since the driver only offers standard colour.

### 2.2 Constraints learned from prior art

- **Syscall allowlist (critical).** kaiHEN lets a homebrew program call only the SVCs its loader hints. aw-nx2 lists 0x01–0x29, 0x2C–0x2D, 0x32–0x36 and 0x80 on its kaiHEN version. **Any other SVC ends the process silently, with no exception and no crash report.** The code-memory and process-mapping SVCs are not on that list. Consequences:
  - **Update 2026-12-24:** kaiHEN's RO service can map code for homebrew, so JIT is available: confirmed on the console up to 512 MB of code. See `docs/feasibility.md`. The next line is the original assumption.
  - **No JIT.** Treat this as settled: the port is **100% AOT**. Replace upstream's lazy-JIT fallback with an **x86-64 interpreter fallback**, the pattern bloodborne-ounce uses (`bbcpu`).
  - **No fixed-address or double mapping.** Guest memory must live inside the normal heap. aw-nx2 allocates its whole 4 GB guest space as one heap block. **[VERIFY]** whether `bin/bg3` and its `.so` files are position-independent (PIE/PIC). If any segment needs a fixed address, the loader has to relocate it.
  - The Linux-userland shim must never issue a non-allowlisted SVC. Wrap every SVC in one module and check it against the allowlist in CI.
- **Allocator.** libounce's malloc is mimalloc over the heap. Blocks aligned beyond 64 KB come from a pool of at most 128 MB, so large aligned allocations need hand alignment. `mallinfo` is wrong for this heap; use `heapGetFreeSize()`. Upstream's `MADV_FREE → MADV_DONTNEED` mimalloc tweak needs a Switch-side equivalent.
- **Exit.** When the user closes the game from HOME, the system gives it only a few seconds. Exit immediately when asked, and save caches periodically (aw-nx2: every 10 s) instead of at shutdown.
- **Diagnostics.** Because a bad SVC ends the process silently, write a log line to the SD card at **every** start-up step (aw-nx2, fo3Ounce's hang log).
- **Shader caching.** Turn off Mesa's own disk shader cache (`MESA_SHADER_CACHE_DISABLE`); it was read whole before the first frame. Keep a runtime Vulkan pipeline cache instead. Expect stutter on first visits until the cache is warm (bloodborne-ounce, aw-nx2).
- **Clocks.** None of the reference projects overclock; aw-nx2 runs at the system's clocks. bloodborne-ounce reports **CPU and GPU at half speed on battery regardless of settings**. **[VERIFY]** this on the device, because it changes the handheld budget.

### 2.3 Reference projects (record deeper notes in `docs/prior-art.md`)

| Project | Source → Switch 2 | Recompilation | Graphics | Notes for us |
|---|---|---|---|---|
| [fo3Ounce](https://github.com/Bugel/fo3Ounce) | Windows x86 `Fallout3.exe` | Static AOT to ARM64, "no emulator, no JIT"; function list from a community decompilation | D3D9 → Vulkan | **Closest analogue** (a PC x86 game). Optional `TSO=0` flag; a `threads` setting moves AI, particles and animation onto extra cores; hang log. Shares its recompiler with fnvOunce. GPL-3.0 |
| [bloodborne-ounce](https://github.com/cpypwn/bloodborne-ounce) | PS4 x86-64 `eboot.bin` | Static AOT **to C**, with passes: NEON vectors, plain stack memory, **relaxed memory ordering where safe**; `bbcpu` x86-64 interpreter for skipped code | shadPS4 GCN → SPIR-V → Vulkan on OunceVK | 720p; ~36–51 fps on charger, **22–25 fps on battery**. Its build checks the generated code against a reference hash. GPL-3.0+ |
| [aw-nx2](https://github.com/HDErick/aw-nx2/blob/switch2/README-switch2.md) | Xbox 360 PPC | XenonRecomp → C++ → clang for Cortex-A78C | Mesa NVK linked by path | ~59.5 fps at 720p. The source for the SVC allowlist, 8.8 GB heap, mimalloc, exit and logging lessons above |
| [horizon-nx2](https://github.com/OverkillLabs3/horizon-nx2) | Native Rust rewrite of Minecraft Java | n/a (not a recomp) | mesa-switch (NVK) | Proves Rust on `aarch64-nintendo-horizon`, VRR/120 Hz/dynamic resolution, and full application memory via the R-held launch. LGPL-3.0+ |
| [infamous2-port-NX](https://github.com/Bryce4643/infamous2-port-NX/tree/switch2/switch2) | — | — | — | **Not reviewed yet**: the page couldn't be fetched during planning |

### 2.4 Still open — resolve in Phase 0

1. **NVK feature coverage.** Diff the Vulkan extensions and features the BG3 Linux build requires against NVK's list on the device.
2. **Battery clocks.** Confirm or refute "half speed on battery" (§2.2). Measure the actual CPU/GPU clocks in handheld on battery, handheld on charger, and docked.
3. **Clock control.** Can homebrew request higher clocks at all, given the SVC allowlist? Assume **no** for planning (§6 Tier 2 #6 becomes a bonus).
4. ~~**PIE check**~~ Done: all three are position-independent (`docs/feasibility.md`).
5. **Storage.** The Steam Deck build is about 148 GB (about 155 GB recommended). Will it fit on microSD Express? Can unused languages or assets be trimmed? Is read throughput good enough for BG3's asset streaming?
6. **DLSS.** Assume homebrew has none; use the game's own FSR path.
7. **Online / ban exposure:** document a safe offline setup.

**Exit criteria:** a written answer to each item in `docs/feasibility.md`.

---

## 3. Findings to date

### 3.1 Switch 2 hardware (Nvidia T239)

| | Handheld | Docked |
|---|---|---|
| CPU | 8× Cortex-A78C, **6 available to games** @ ~1101 MHz | same cores @ ~998 MHz |
| CPU max rated clock | 1.7 GHz (not used by default) | 1.7 GHz |
| GPU | Ampere, 1536 CUDA cores @ 561 MHz ≈ 1.71 TFLOPS | @ 1007 MHz ≈ 3.07 TFLOPS |
| Memory | 12 GB LPDDR5X, **9 GB available to games**, 68 GB/s | 102 GB/s |
| Display | 7.9" 1080p LCD, up to 120 Hz, **VRR supported on internal panel** | HDMI VRR not available |
| Other | Hardware decompression block; DLSS via official SDK | |

The GPU is roughly in the class of a mobile RTX 2050/3050. Ampere's TFLOPS figure is inflated by dual-issue FP32, so compare on real workloads, not TFLOPS.

### 3.2 BG3 requirements and known performance

- **PC minimum:** i5-4690 / FX 8350, GTX 970, 8 GB RAM (+ 4 GB VRAM), about 150 GB of storage.
- **Mac minimum:** Apple M1, 8 GB unified memory. Native ARM64, renders with **Metal**.
- **Steam Deck native build** (Sept 2025): native Linux x86-64 ELF using Vulkan, released by Larian with improvements for Act 3 frame spikes. It runs at roughly 28–30 fps on the Deck (anecdotal).
- **Act 3 is CPU-bound because of NPC density.** Even PS5 drops to the mid-20s in the Lower City. Capping the frame rate barely helps, because frame times swing widely. An in-game **Dynamic Crowds** toggle exists.

### 3.3 The bottleneck picture on Switch 2

- **Handheld, Acts 1–2:** the GPU is the main limit, at 561 MHz.
- **Act 3 (both modes):** the CPU is the limit. One A78 core at ~1.1 GHz is very roughly ⅓ of one i5-4690 core, and several times slower than a Snapdragon 8 Elite or Apple M1 performance core.
- **Memory:** ~8.8 GB of homebrew heap is workable for native code. It's tight once translated code, the interpreter and a pipeline cache are added. aw-nx2's pipeline cache alone reached 290 MB on disk.

### 3.4 Source binary options

| Source | ISA translation | Graphics | OS layer | Verdict |
|---|---|---|---|---|
| Windows x86-64 | Yes (x86 memory-ordering cost) | DX11/Vulkan via Windows | Win32, the heaviest | ❌ |
| **Linux x86-64 (Steam Deck)** | Yes (x86 memory-ordering cost) | **Vulkan, native → Vulkan on Switch 2 homebrew** | glibc/POSIX, small and documented | ✅ **Primary**, via the Android project |
| Mac ARM64 | **None** (native ARM, no memory-ordering cost) | Metal → must translate API **and** compiled shaders to Vulkan | macOS frameworks (Foundation, CoreAudio, etc.) | 🔁 **Fallback** if the CPU budget fails (§6 gate) |

Homebrew Vulkan on Switch 2 widens the gap in favour of the Linux build: its renderer passes through almost untouched, while the Mac route still needs a full Metal → Vulkan layer.

### 3.5 The Android project (`zwaetschge/baldurs-gate-3-android`)

- **Runtime:** custom, not Box64/FEX/Wine. Rust ARM64 dynarec ("v15") with a Cranelift fallback and `iced-x86` decoding. **AOT pre-translation** (`bg3-aot`) on a PC, with lazy JIT as fallback.
- **OS layer:** ELF64 loader plus a SysV→ARM64 ABI bridge (glibc, pthreads, TLS). Bridges for Vulkan 1.3 (direct), PulseAudio/ALSA → AAudio, and SDL2 input.
- **Memory ordering:** emits `LDAR`/`STLR` to preserve x86 TSO ordering, and LSE atomics for `LOCK`. This is the translation cost on our weakest component, the CPU.
- **Layout:** `jit/`, `runtime/` (incl. `runtime/src/*_bridge.c`), `host/`, `android/`, `docker/`, `tools/`, `docs/`. Docker build via `build.sh`. MIT licensed, single maintainer, about 22 commits at time of planning.
- **Reported performance (self-reported, v0.2.10):**
  - Odin 3 (Snapdragon 8 Elite, 24 GB): ~40 fps in Act 1 at 1080p; 51–53 fps in Act 3 Lower City at 720p **with 99 mods**. **[VERIFY]** whether any of those mods thin the crowds.
  - Tab S8 Ultra (Snapdragon 8 Gen 1, 8 GB): ~15–17 fps in Act 1 at 720p. Confounded by low free memory and Mesa Turnip with `TU_DEBUG=flushall`.
  - The project recommends 16–24 GB of RAM for Act 3, and says Act 3 is not recommended on 8 GB.
- **What transfers:** the AOT translator (`bg3-aot`) and decoder, ELF loader, ABI bridge, the Vulkan bridge design, the audio and input bridge patterns, and thread pinning.
- **What doesn't:**
  - Anything that relies on Android being a Linux kernel (mmap, futex, signals, `/proc`, file I/O passthrough)
  - **The lazy JIT**, since kaiHEN has no code-memory SVCs (§2.2)
  - The APK/launcher, AAudio, and the Turnip/Adreno handling

---

## 4. Repo strategy

**Fork, don't start fresh.**

1. Fork the repo and keep `upstream` as a remote, to pull AOT and compatibility fixes from it.
2. Restructure early, in one PR: move `android/` to `platform/android/`, add `platform/switch2/`, and keep `jit/` plus `runtime/` platform-neutral.
3. Introduce a **host interface** (Rust trait or C vtable) that hides direct Linux/Bionic calls: virtual memory, threads and TLS, futex/sync, files, time, signals/exceptions, dynamic symbol resolution, GPU device creation, audio, and input.
4. Keep Android building in CI. It's the fastest test platform and stays the reference for correctness.
5. Respect MIT: keep `LICENSE` and `THIRD_PARTY_NOTICES.md`, and credit upstream in the README.
6. **Licence boundary with the reference projects.** fo3Ounce and bloodborne-ounce are GPL-3.0; horizon-nx2 is LGPL-3.0. Study them for techniques and write our own implementation. Copying their code into this MIT fork would make the fork GPL. Linking the ounce-devkit and Mesa libraries is fine; check each library's licence when adding it to `THIRD_PARTY_NOTICES.md`.

---

## 5. Phases

### Phase 0 — Feasibility and proxy measurement
- [ ] Answer the §2.4 open items in `docs/feasibility.md`, and write up the §2.3 reference projects (including infamous2-port-NX) in `docs/prior-art.md`.
- [ ] **On-device probe app (kaiHEN unit)**, built with the ounce-devkit and launched via the R-held title. It reports each of the following as a pass/fail log written step by step to SD:
  - The SVCs this kaiHEN version allows (from the loader hints; never call an unlisted one)
  - Maximum allocatable heap
  - The NVK Vulkan version, extensions and features, plus a diff against what BG3's Linux build requests (capture the latter on a Steam Deck or Linux PC with a Vulkan layer)
  - Actual CPU/GPU clocks: handheld on battery, handheld on charger, docked
  - Read throughput from the SD card
- [ ] **PIE check** on the BG3 Linux ELF files (`readelf -h -d`).
- [ ] Build the Android project unmodified; reproduce the upstream numbers on any available Android device.
- [ ] **A78 proxy test:** on a rooted Android phone with Cortex-A78 cores, pin the game to the A78 cores and cap them at ~1.1 GHz through cpufreq. Run at 720p, low settings. Use only the CPU-side results; the GPU differs.
- [ ] Build a **benchmark harness:** fixed save files for each scene in §1, a scripted camera path or idle timer, and frame-time capture to CSV (avg, p1, p99).
- [ ] Profile the translation cost: number of TSO barriers executed, time inside translated code vs bridges, and the hottest guest functions.
- [ ] Measure peak memory, including the code cache, per scene.

**Gate A:** with the A78 proxy, does Act 1 reach **≥ 25 fps before optimization**? If it's far below (< 15), run the §6 Tier-1 CPU items on the proxy before committing to Switch 2 bring-up.

### Phase 1 — Restructure (§4)
- [ ] Host interface extracted; Android uses it; no behaviour change; CI green.
- [ ] Audit `runtime/` and `host/` for implicit Linux assumptions; record them in `docs/linux-assumptions.md`.
- [ ] Add an **x86-64 interpreter fallback** for code the AOT pass misses. Use it on Android too, with lazy JIT disabled, so AOT coverage gaps show up before Switch 2 bring-up.

**Gate C — AOT backend.** Upstream AOT emits machine code through its own dynarec/Cranelift. Every Switch 2 recomp reviewed (bloodborne-ounce, aw-nx2) instead **emits C/C++ and compiles it with clang `-mcpu=cortex-a78c`**, which gets LLVM's optimizer and A78C scheduling for free. Prototype a C-emitting backend on a few hot functions. Switch backends if it's ≥ 15% faster on the A78 proxy, and record the decision in `docs/decisions/`.

### Phase 2 — Switch 2 bring-up
- [ ] Toolchain for `platform/switch2/` in a Docker image: devkitA64, the ounce-devkit (libounce, OunceVK, libkaihen, `Switch2.cmake`), the Switch 2 Horizon Mesa SDK, and nightly Rust for `aarch64-nintendo-horizon`. Pin every version.
- [ ] **AOT + interpreter only:** no JIT anywhere in the Switch 2 build. Report AOT coverage and interpreter hit counts at runtime, and fail CI if the interpreter runs hot functions.
- [ ] Linux-userland shim on the Switch 2 OS, using only allowlisted SVCs through one wrapper module:
  - Guest memory as heap blocks (no fixed mapping)
  - Threads, TLS and sync
  - Files (game data on `sdmc:/`)
  - Time and exceptions
- [ ] Start-up step logging to SD, immediate exit when closed from HOME, and periodic cache saves (§2.2).
- [ ] Retarget the upstream Vulkan bridge to the Switch 2 homebrew Vulkan driver. Replace the Android-specific `vk_driver` loading and Turnip handling, set up the swapchain for the 1080p panel and for docked output, and add a persistent pipeline cache on storage.
- [ ] Audio and input bridges (Joy-Con 2, touch, handheld/docked switching).
- [ ] Milestone: **boots to the main menu.**

### Phase 3 — Playable Act 1
- [ ] Character creation → Nautiloid → beach, with no crashes over a 1-hour session.
- [ ] Save/load round-trip; suspend/resume; dock/undock while running.
- [ ] Baseline benchmark numbers recorded for every §1 scene, handheld and docked.

### Phase 4 — Performance (prioritized path, §6)

### Phase 5 — Act 2–3, stability, polish
- [ ] Full-playthrough smoke tests, using community saves for each act.
- [ ] Memory pressure handling for Act 3 (streaming budgets, code-cache trimming).
- [ ] Battery and thermal profile of each performance mode.

---

## 6. Prioritized performance path

**Rules:** every optimization PR includes before/after harness numbers for at least one Act 1 scene and one Act 3 scene. Measure, then change one variable at a time.

### Tier 1 — biggest expected wins
1. **Relax TSO ordering selectively (CPU, this route's own cost).** Skip `LDAR`/`STLR` on stack-relative and provably thread-local accesses. Use profiling in AOT to find which memory accesses are genuinely shared between threads, and keep ordering only on those. Box64 ships with strict memory-ordering emulation off by default, and most games cope. Keep a full-TSO build flag for debugging races. Precedent: bloodborne-ounce relaxes ordering where its passes prove it safe, and fo3Ounce exposes a `TSO=0` switch.
2. **Thin Act 3 crowds through game data (CPU).** Force **Dynamic Crowds** off. Use community `.pak` tools (e.g. LSLib) to remove ambient, non-quest NPCs from Lower City level data. Keep a whitelist of quest-relevant NPCs, and check against quest flags.
3. **Shrink render targets in the GPU bridge (GPU, handheld).** The bridge sees every image and render-target creation, so it can clamp shadow-map atlases and volumetric fog buffers to smaller sizes and drop MSAA, without touching game code.
4. **Upscaling (GPU, handheld).** Render at about 540p for the 1080p panel. Use the game's own FSR path. If DLSS turns out to be reachable (§2.4), hook the upscaler call (it takes colour, depth and motion vectors) and swap in DLSS.

### Tier 2
5. **Fit threading to 6 cores.** Upstream pins threads across 8 cores. Size the game's worker pool to 6 and give the main and render threads their own cores.
6. **Overclock profile: bonus only.** No reference project overclocks, and the SVC allowlist may rule it out (§2.4 #3). If it turns out to be possible, the CPU is rated to 1.7 GHz, about 55% above the handheld clock; offer it as an opt-in "Act 3 mode" and document the battery cost.
7. **Dynamic resolution** keyed off GPU frame time. Larian shipped this for PS5, so check whether the engine path exists in the Linux build. Homebrew dynamic resolution is proven by horizon-nx2.
8. **Presentation:** a 40 fps mode on the 120 Hz panel, plus VRR in handheld to hide Act 3 dips. Both are proven in homebrew by horizon-nx2. bloodborne-ounce holds 36–40 fps on a 40 cap when charging.

### Tier 3
9. **AOT code quality:** schedule for the A78, use profile-guided layout from harness runs, and hand-optimize the top ~10 hot guest functions (likely AI/pathfinding, the story-script engine and animation).
10. **Update distant characters less often:** half-rate animation and AI ticks for off-screen or far NPCs, via engine settings if exposed, otherwise binary patches.

### Gate B — route decision
After Tier 1 + Tier 2 (excluding overclock), if **handheld Act 1 is still below a locked 30 fps** and profiling shows the translated CPU code is the limit, open the **Mac ARM64 route** as a separate track. That route has no ISA translation and no memory-ordering cost, but needs a Metal → GPU-API translation layer (including compiled shader libraries) and macOS framework shims. Reuse the host interface from Phase 1.

---

## 7. Risks

| Risk | Impact | Mitigation |
|---|---|---|
| ~~No usable Switch 2 homebrew path~~ | Resolved: KaiHEN | — |
| ~~No Vulkan for homebrew~~ | Resolved: Mesa NVK / OunceVK | Still verify extensions and features (§2.4 #1) |
| ~~No executable-memory mapping~~ | Confirmed: no JIT | AOT + interpreter fallback; coverage check in CI |
| Missing NVK extensions/features the BG3 renderer needs | Rendering bugs or a non-booting game | Diff required vs available in Phase 0; emulate small gaps in the bridge |
| A stray non-allowlisted SVC | Silent process death, hard to debug | One SVC wrapper module; allowlist check in CI; step logging |
| Non-PIE game binary | Loader can't place it | PIE check in Phase 0; relocate in the loader if needed |
| Half-speed clocks on battery | Handheld targets missed | Measure in Phase 0; treat battery as the binding case |
| Memory > ~8.8 GB in Act 3 | Crashes | Code budget, streaming limits, crowd thinning |
| Licence contamination from GPL reference code | Fork must become GPL | Study, don't copy (§4.6) |
| Translation cost too high | Handheld not viable | Tier 1 #1, then Gate B (Mac route) |
| Upstream diverges or stalls (single maintainer) | Merge pain or lost fixes | Small platform boundary; rebase regularly |
| Console ban / legal exposure | User account risk | Offline use; never ship game data; user-owned copy only |

---

## 8. Working agreements for Claude Code sessions

- Never commit game binaries, `.pak` data, AOT outputs derived from game code, or save files from real players. Add them to `.gitignore` and to the upstream audit script.
- Platform-specific code lives only under `platform/<name>/`. `jit/` and `runtime/` stay platform-neutral.
- Every performance claim needs harness output, not estimates.
- Record decisions in `docs/decisions/NNN-title.md` (one per gate or route choice).
- When unsure whether a Switch 2 capability exists, write it as a question in `docs/feasibility.md` rather than assuming.
- Never call an SVC directly; go through the wrapper module, which checks the allowlist.
- Don't paste code from the GPL reference projects; describe the technique and reimplement it.

---

## 9. References

- Android project: https://github.com/zwaetschge/baldurs-gate-3-android
- Switch 2 recomp prior art: fo3Ounce (https://github.com/Bugel/fo3Ounce), bloodborne-ounce (https://github.com/cpypwn/bloodborne-ounce), aw-nx2 (https://github.com/HDErick/aw-nx2, `README-switch2.md` on branch `switch2`), horizon-nx2 (https://github.com/OverkillLabs3/horizon-nx2), infamous2-port-NX (https://github.com/Bryce4643/infamous2-port-NX, branch `switch2`, not yet reviewed)
- Toolchain: ounce-devkit (https://github.com/ouncebrew/ounce-devkit), kaiHEN (https://github.com/ouncebrew/kaihen), mesa-switch (https://github.com/danfromtico/mesa-switch)
- Switch 2 specs (clocks, memory, TFLOPS): Digital Foundry rundown via Nintendo Life / TechPowerUp / Tom's Hardware (May 2025)
- BG3 Steam Deck native build: GamingOnLinux, Sept 2025
- BG3 Mac requirements and Metal: Larian macOS FAQ, MacRumors (Sept 2023)
- Act 3 CPU bottleneck: Digital Foundry Act 3 analysis (via Wccftech); PS5 Act 3 coverage (GamesRadar)
