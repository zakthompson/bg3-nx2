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

The fourth (log 4) reached the main menu. Red and blue were swapped: the game makes its views of the screen in B8G8R8A8
whatever the surface offers, and the console offers only R8G8B8A8 (`vk_custom_CreateImageView`). What else it showed:

- 2 to 5 frames per second as soon as a 3D scene is drawn, which begins behind the title picture at 100%. The cores are 97%
  idle; 210 to 460 ms of each frame are spent waiting for the graphics chip. The Mac needs about 24 ms for the menu.
- Taps got lost: the controller was read once per frame. A thread reads it now, and `platform/os/events.c` gives the game one
  change of a button per frame. Each picture of the screen also stopped the game for 2 to 3 s; a thread writes them now.
- "Quit Game" hung: `exit` ended only the thread that called it (`bg3_exit`, `os_exit`).
- It started with keyboard and mouse: the game asks Steam whether this is a Steam Deck (`stubs_shim.c`).

The fifth (log 5): colours, controller interface and buttons are right; quitting closes the program and shows the HOME menu.
Per pass, what is slow is triangles, not pixels: 1.2 million of them in a 128x128 shadow map take 14 ms, about 85 million per
second, while passes over the whole screen take 0.2 to 2 ms. The driver maps all memory that the CPU can write to as not cached
by the graphics chip, and the game keeps its models there. `platform/switch2/gpu_cache.c` changes that. The largest texture
(701 MiB, never written by the CPU) goes into the graphics chip's own type of memory.

The sixth, with ZL, didn't start: the system had put something at 0x158080000, which the game's code needs. That is chance, and
stays so until the homebrew menu is closed and opened again. The program says so now, and logs which region it was.

The seventh (log 7): with the models cached, the menu went from 4.7 to 23.5 frames per second (215 to 42.5 ms), and the picture
is right. The graphics chip is still what holds it back; the cores are about 20% busy. The passes of one frame take 39 ms, and the
gaps between them 4.5 ms: about 17 ms are triangles (sun shadows 6.3, depth and G-buffer 7.6, shadows of lamps 3.9), 4.8 ms
lighting, and most of the rest depends on the number of pixels. The Mac needs about 24 ms for the same scene.

Tried on the Mac without gain: models that get simpler nearer to the camera. The lowest setting of the game is at the end of
what they have (2.35 million triangles at its distance, 2.29 million at a tenth of it).

New since then: the game draws a quarter of the pixels (640x360) and FSR 2 makes 1280x720 of them (`first_settings.c`; once,
so a choice in the game's own options stays). On the Mac a frame of the Nautiloid takes 20.7 ms that way, 21.5 with FSR 1 at
853x480, and 24.2 without upscaling. Two saves on the Nautiloid are on the console.

What to expect: standing on the Nautiloid takes 13.9 ms of core time per frame on the Mac. The console needed 5.5 times the
Mac's time in the menu, so about 76 ms, or 13 ms on each of its six cores. In the menu 18 of 37 ms of the graphics chip's passes
depend on the number of pixels, which upscaling cuts; 10 ms are shadow maps, which it doesn't. They are what to look at next.

The top left corner now shows the frame rate of the last second and the longest frame of the last three (`BG3_SHOW_FPS=0` in
`settings.txt` turns it off). Locked 30 would be 30 FPS or more with MAX at 33 to 34 ms. The game has no such display: its option
`-stats` draws nothing. Log 7 also showed hitches of our own making: 170 ms for each picture of the screen (every 20 s) and 84 ms
for each printed profile (every 10 s). Both are now done by threads; on the Mac the pictures' hitch of 79 ms is gone.

The eighth (log 8) was meant to go straight into a save with ZL held, but showed the menu: the system doesn't report a button
that was already down when a program asks for the controllers. The program has a start screen now (`platform/os/starts.c`; its
choices are in `sdmc:/bg3-nx2/starts.txt`, and without that file it starts the game at once). With FSR 2 the menu ran at 33
frames per second, up from 23.5: 31 ms on the graphics chip instead of 43.5. Shadow maps still take 10 ms of it.

What to do now, two starts of about 3 minutes each, in handheld mode:

1. Choose **Last save (FSR 2)** with A. Walk around for two minutes, open the inventory once, then close the game with HOME. Is it
   smooth? Is the picture too soft? Which FPS and MAX does it show, standing still and walking?
2. The same with **Last save, drawn at full 720p**, to compare the picture and the time.

If it says that the system uses the addresses that the game needs, close the homebrew menu with HOME and open it again.

The log has the time of every pass every 10 s, with its triangles, runs of vertex and pixel shaders, and the gaps (`VKPROF`).
The monitor's lines, every 15 s,
name the threads that compute most, in ms per frame: a single one near 33 ms would be the next limit.
`tools/console.py logs <folder>` fetches all logs (each into its number below the folder) and a picture every 20 s.

# Done

## Q-2: probe 2 (2026-12-24)
Log: `~/.local/share/bg3-nx2/console/q-2/probe2.txt`. Vulkan, memory and card space are fine; see `feasibility.md`.

## Q-1: capability probe (2026-12-24)
Log: `$BG3NX_STORE/console/q-1/probe.txt`. Results are in `feasibility.md`.
