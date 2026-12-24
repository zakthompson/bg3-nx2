# Console queue

Tests waiting for a person at the console, to run in one sitting. Start each from hbmenu in title takeover (hold R).

## Q-2: probe 2 (on the card since 2026-12-24, ready to run)
- File: `/switch/bg3nx-probe.nro` (replaces probe 1).
- Steps: start it. The screen stays black for a moment while it tests Vulkan. Press + when it says so.
- Finds out: why probe 1 saw no Vulkan device, the Vulkan features, real usable memory, free space on the card.
- Writes and removes a 256 MB scratch file in `/bg3-nx2`. Log: `/bg3-nx2/logs/probe2.txt`

# Done

## Q-1: capability probe (2026-12-24)
Log: `$BG3NX_STORE/console/q-1/probe.txt`. Results are in `feasibility.md`.
