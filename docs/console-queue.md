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

What to do now, two starts of about 3 minutes each:

1. A normal start. The interface should be the controller's from the start, and the colours right. At "Press A to continue"
   wait half a minute, press A, wait half a minute in the menu, then **Quit Game**. It should end by itself.
2. The same **holding ZL** from choosing the program until the screen changes (`settings-zl.txt`: the largest textures go into
   memory that only the graphics chip reaches).

The log now has the time of every pass every 10 s, the gaps between them (`VKPROF`), and the types of memory in use.
`tools/console.py logs <folder>` fetches the logs and a picture of the screen every 20 s.

# Done

## Q-2: probe 2 (2026-12-24)
Log: `~/.local/share/bg3-nx2/console/q-2/probe2.txt`. Vulkan, memory and card space are fine; see `feasibility.md`.

## Q-1: capability probe (2026-12-24)
Log: `$BG3NX_STORE/console/q-1/probe.txt`. Results are in `feasibility.md`.
