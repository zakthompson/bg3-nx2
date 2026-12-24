# Console queue

Tests waiting for a person at the console, to run in one sitting. Start each from hbmenu in title takeover (hold R).

## Q-3: the game's first run
Start **Baldur's Gate 3 (NX2)** (`sdmc:/switch/bg3-nx2/bg3-nx2.nro`). If it can't start, it
now says why on the screen; + closes it.

The first two starts (2026-12-24, logs 1 and 2) ended at once: the console's allocator refused the first large block. See
"Memory on the console" in `architecture.md`.

The third (log 3) got into the game's own `main`: all code loaded in half a second and ran. It crashed because the console
has no `/dev/urandom`, and because our `strerror_r` returned nothing for the error text. The Mac had hidden the first; it
now refuses system folders as the console does. The crash handler didn't run, as the loader is attached as a debugger
(`__nx_exception_ignoredebug`). From now on a crash should be in the log with its place.

The fourth start showed the logo films and compiled the shaders up to 100%, then kept showing the title picture at a low
frame rate for a long time (cause open until its log is here). Red and blue were swapped: the game makes its views of the
screen in B8G8R8A8 whatever the surface offers, and the console offers only R8G8B8A8. `vk_custom_CreateImageView` corrects
them.

- Expected at best: the NVIDIA logo, then the loading screen with "Generating shader cache" and a percentage. It has never
  run on the console, so a black screen or a crash is just as useful.
- Making the shader cache can take long the first time. If the percentage still rises, leave it. It is saved about 20 s
  after it is done, so later starts should be much quicker. If there is time, start the game a second time to see.
- The first screen after loading is Larian's licence agreement. It is yours to accept (A).
- If the menu appears, choose **New Game**, any difficulty. On the Mac this works: a loading screen, the opening film
  (skipped by pressing A twice), then character creation. How far the console gets is what counts; play on if you like.
- Let it run for 5 minutes, or until it crashes. Try the buttons and listen for sound.
- Close it with HOME, then X. Every start keeps its own log, and a picture of the screen every 10 s, in
  `sdmc:/bg3-nx2/logs/<number>` (`tools/console.py logs <folder>` fetches them when FTP is back on).
- Worth noting: how far it got, the percentage after 5 minutes, whether sound played, how hot it got.

If it gets as far as the licence agreement or the menu, two more starts would help a lot, a minute or two each:

- **Hold ZL** from choosing the program until the screen changes: the log then says how long the graphics chip takes for each
  part of the picture.
- **Hold ZR** in the same way: 12 worker threads instead of 8, to compare.

These read `settings-zl.txt` and `settings-zr.txt` in `sdmc:/bg3-nx2`; the log says so. The first start chooses low graphics
quality at 1280x720, which can be changed in the game's options as usual.

# Done

## Q-2: probe 2 (2026-12-24)
Log: `~/.local/share/bg3-nx2/console/q-2/probe2.txt`. Vulkan, memory and card space are fine; see `feasibility.md`.

## Q-1: capability probe (2026-12-24)
Log: `$BG3NX_STORE/console/q-1/probe.txt`. Results are in `feasibility.md`.
