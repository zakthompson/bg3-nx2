# Console queue

Tests waiting for a person at the console, to run in one sitting. Start each from hbmenu in title takeover (hold R).

## Q-3: the game's first run
Start **Baldur's Gate 3 (NX2)** (`sdmc:/switch/bg3-nx2/bg3-nx2.nro`). If it says that the address is taken, close it and
start it again; that is a matter of luck for now.

- Expected at best: the NVIDIA logo, then the loading screen with "Generating shader cache" and a percentage. It has never
  run on the console, so a black screen or a crash is just as useful.
- Making the shader cache can take long the first time. If the percentage still rises, leave it. It is saved about 20 s
  after it is done, so later starts should be much quicker. If there is time, start the game a second time to see.
- The first screen after loading is Larian's licence agreement. It is yours to accept (A).
- Let it run for 5 minutes, or until it crashes. If the menu appears, try the buttons and listen for sound.
- Close it with HOME, then X. Turn FTP back on; the log and a picture of the screen every 10 s are in
  `sdmc:/bg3-nx2/logs` (`tools/console.py logs <folder>` fetches them).
- Worth noting: how far it got, the percentage after 5 minutes, whether sound played, how hot it got.

If there is time for a second and third start, compare numbers of worker threads: put a file `settings.txt` with the line
`BG3_CPUS=6` or `BG3_CPUS=10` in `sdmc:/bg3-nx2`. Without the file it is 8. The log says which settings were read. Copy
`logs/bg3.txt` somewhere else between starts, as each start writes it anew.

# Done

## Q-2: probe 2 (2026-12-24)
Log: `~/.local/share/bg3-nx2/console/q-2/probe2.txt`. Vulkan, memory and card space are fine; see `feasibility.md`.

## Q-1: capability probe (2026-12-24)
Log: `$BG3NX_STORE/console/q-1/probe.txt`. Results are in `feasibility.md`.
