# Console queue

Tests waiting for a person at the console, to run in one sitting. Start each from hbmenu in title takeover (hold R).

## Q-4: the texts in other languages (0.2.0): done on 2027-01-01, docked
1. "Text language" in the launcher: every name can be read, also those of Chinese, Japanese and Korean.
2. Japanese, signed in to Steam: downloaded (21 MB) and ready within 12 s.
3. Saves: **failed at first.** The quicksave said it was done but wasn't in the list, the normal save ended with error 516. The console's file service refuses some
   names with letters outside ASCII (0x202) and leaves others out when their folder is listed; a whole path may have 257 characters. Since then such names lie on
   the card in plain letters (`platform/os/card_names.h`). Afterwards quicksave, normal save and a save named in Latin, accented and Russian letters were written, and
   listed with their pictures; the normal one was loaded, too. The real Steam cloud: a save with a Japanese name sent, the same byte for byte, and fetched again.
4. English and back to Japanese: at once.
5. Memory in Act 3 (logs 667, 668 in English, 674 in Japanese): 1398 MiB free against 1447 and 1505, one moment each; 30 fps standing.
6. The keyboard had only Latin letters without accents. Now it has all of the console's languages; tried with accented and Russian letters.

Not tried: a conversation in another language on the console, handheld mode, and the other 13 languages in the running game (all were seen on the Mac).

## Q-3: the game's first run
Start **Baldur's Gate 3 (NX2)** (`sdmc:/switch/bg3-nx2/bg3-nx2.nro`; since 2026-12-30, 21:30 that is the launcher, and the game is `bg3-game.nro` beside it). If it can't start, it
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

The ninth and tenth (logs 9 and 10): with FSR 2 about 25 frames per second, MAX 36 to 121 ms, the same standing and walking,
slower in the inventory. At full 720p 13 to 15, MAX 68 to 188. A frame takes the graphics chip 40.7 ms with FSR 2: sun shadows
9.7, lamps' shadows 3.6, the pass that puts together the virtual textures 3.3, G-buffer 3.3, depth 2.9, the rest below 3 each. At
720p it is 64.6 ms, of which the virtual textures take 11.4. Two more things were reported:

- The sticks did nothing until a button had been pressed. The game starts with `-startInControllerMode` now.
- The light seemed to follow only every second or so when the camera turned around the character. It doesn't on the Mac, not at 25
  frames per second either. Suspect: `gpu_cache.c`. The game films the first long turn of the camera now (`film-0.bmp`).

New since then: two of the sun's four shadow cascades (`tweaks.c`; on the Mac 1.5 million triangles fewer, and no difference to be
seen on the Nautiloid, but it has to be looked at outdoors), and the virtual textures' shader reads by index instead of comparing
with 40 numbers (`spv_index.c`). The inventory covers the whole world, which the game draws all the same; that is left out now
(`BG3_HIDE_WORLD`; on the Mac 46 frames per second became 60, its limit). Not measured on the console yet. To look at when the
game gets there: other pages with a standing character, such as trading. If the world should show behind one, it would be missing.

The eleventh and twelfth (logs 11 and 12): 26 to 32 frames per second, 33.0 ms on average instead of 40.7. The virtual textures take
0.34 ms instead of 3.25, the sun's shadows 5.0 instead of 9.4. The sticks work at once, and the light follows the camera. Also:

- The inventory vanished after half a second: on the console its page has the same depth format as the world, so it was left out as
  well. The rule goes by the colour format now, and keeps all pages when tried on the passes of logs 9 to 11.
- In the second start one single shadow pass took 28 ms instead of 1.8. Above the memory budget that we report (1536 MiB) the game's
  allocator gives each small thing memory of its own, and only blocks over 8 MiB can be cached by the graphics chip. The budget is
  3072 MiB now (`BG3_VRAM_CAP_MB=3840`). On the Mac that turns 375 late small allocations into none.
- Leaving out the depth pass spoils hair at the edge of the skin, and gains only 0.4 ms. It stays off.
- Standing still the longest frame is 33 ms, moving about 70. The log was written to the card line by line by the game's threads; a
  thread of its own does it now (`log.c`). A line `LONG frame` says what each frame over 45 ms was spent on.
- What geometry costs is runs of the vertex shader, 1.3 ms per million, not triangles.

Added since: models with their triangles in a better order (`vk_index.c`), so that fewer vertices are computed twice. Expected on
the console: 1.7 to 3.2 ms per frame. The log has a line `[index]` with how many models are done.

Also since: when the system has put something at the address that the game needs, about 6 % of the starts by the layout rules, the game
goes to another place instead of failing (`move_code.c`). The log lists the regions of each start.

The thirteenth to sixteenth (logs 13 to 16): all four starts get into the game, the inventory stays, and the moved game runs.

- For the first half minute only 17 frames per second, in the fourth start all the time. The system's mode for loading was still on, in
  which the graphics chip runs at 306 instead of 561 MHz: it ended only after 15 s with little reading. Now it ends when the world
  is drawn, and comes back when that is gone for 2 s while much is read. So the fourth start says nothing against moving the game.
- Models in a better order: 31.9 instead of 34.0 ms, standing where the save begins.
- Zoomed out to the view from above: 23 ms with 4 million triangles, instead of 32 ms with 11.6.
- Moving still gives frames of 50 to 100 ms. `LONG frame` now also has the wait for the graphics chip and the busiest threads.

Results of logs 17 to 20 (2026-12-25, handheld):

- The loading mode ends when the world appears; no more 17 fps at the start.
- Standing at the save, the graphics chip needs 29.4 ms with simplified models in shadow maps and 32.0 ms without.
- The moved game runs as fast as the usual one (34 fps standing).
- Moving still has frames of 50 to 100 ms: 133 above 45 ms in start 1, 12 in the start held at 30. In 83 to 89 % of them
  `vkQueueSubmit` took more than 25 ms. The driver has eight places for submissions that aren't finished and waits inside
  `vkQueueSubmit` when all are taken (`native_ctx_flush_locked`). The game's four loading threads submit every texture on its
  own, in a row with the picture. On the Mac with the same limit (`BG3_SLOW_CHIP=8:27`, `vk_slow.c`) that gives single frames
  of up to 59 ms, but fewer than on the console, so it isn't proven to be all of the cause.
- Our own screenshots, every 20 s, cost a frame of about 70 ms each. The first two starts don't take any now.

Results of logs 21 and 22 (2026-12-25, handheld): no faults in shadows or elsewhere in any test so far (Zak), so the simplified
models stay. What the logs show about the long frames:

- 171 of 190 long frames have an upload on another queue, but only 4 of 27 usual ones.
- An upload there waits 33 ms in the middle and up to 68 ms, though it is small. In 97 of 110 cases the picture's thread, stuck in
  `vkQueueSubmit`, goes on within 1 ms of the upload's end.
- The graphics chip's own time for a picture stays the same in these frames.

From this I concluded that the three queues were the cause, and gave the game a single one (`vk_one_queue.c`). That was wrong.

Results of logs 23 to 25 (2026-12-25, handheld). Zak: no consistent improvement to notice; the lock at 30 mostly holds, but
dips every time at the pool.

| Log | Start | Median | Frames over 45 ms |
| --- | --- | --- | --- |
| 23 | 1, one queue | 34.0 fps | 99 of 4106 (2.4%) |
| 24 | 3, own queues | 34.8 fps | 96 of 10701 (0.9%) |
| 25 | 2, one queue, held at 30 | 30.0 fps | 27 of 3056 (0.9%) |

The long frames have two causes:

- **Waiting in the driver.** Seen in its machine code: a thread in `vkWaitForFences` collects finished submissions until its own
  is done, and lets no other thread collect meanwhile. So the picture's thread, which needs one free place of the eight, waits
  for everything ahead of the upload. In 34 to 43 of about 95 long frames its wait ends together with another thread's wait for a
  fence. `vk_wait.c` asks with `vkGetFenceStatus` instead, which never holds the others up. Not proven in the game yet: a
  comparison on the Mac, with a model of the driver, showed no difference.
- **The processor, at the pool.** 17 frames in a row of 46 to 61 ms in which the picture's thread doesn't wait for the graphics
  chip (log 25). What the time goes into is not known yet; `BG3_PROFILE` is there to find out.

Starts 1 to 5 of that list (logs 26 to 32, 2026-12-25):

- **The memory test passed** in every point (log 26).
- **Memory in pieces runs on the Nautiloid** (log 28: 2.5 GB in pieces), but crashed at the first attempt (log 27). The kernel refused
  one address (0xd401) in the range set aside, though this program had taken it from nobody. The game's allocator can't cope with
  that: it asked for new segments of 32 MiB, one after the other, until all 32 GiB of addresses were gone. Probably a page that the
  kernel itself had put there, at random; not proven. Addresses are checked now before the game gets them, and the log says who
  has them otherwise (`[mem] taken:`).
- **Act 3 loads, then the graphics driver ran out of memory** with 780 MiB free (logs 29 and 30). It takes its memory in blocks of
  16 MiB + 64 KiB, and the console's allocator fits only one of those into 32 MiB. Repeated with that allocator on the Mac:
  it fails with 780 MiB left there, too. `big_malloc.c` serves those requests now, and our own regions are larger. In the same test 51
  more of the driver's blocks fit instead of 10.
- **Two new ways are slightly worse here** (log 31, two turns of 20 s each): 28.9 instead of 28.4 ms on average, 2.2% instead of 0.3% of the
  frames over 35 ms. That was `vk_wait.c` and `lua_lazy.c` together. Both are off now, and starts 4 and 5 try each alone.

- **The pool's long frames are not computing** (logs 28, 31, 32): in 319 of the 417 frames that the log calls long a thread waited more than
  10 ms in the driver for another thread's submission. A small upload on one of the side queues is stuck for 26 to 32 ms, a whole
  frame of the graphics chip, and the picture's own submission waits behind it. The game's main thread computes only about 15 ms
  meanwhile. Two remedies have failed: a single queue alone (logs 23
  and 24) and `vk_wait.c` (log 31). Holding uploads back until the picture is sent, start 7, has not run on the console yet.

Starts 1, 2, 3, 7 and 8 of the next list (logs 33 to 37, 2026-12-25):

- **Act 3 gets into the city**, at 9 fps, and crashes soon after. Both have the same cause at the start. Our Vulkan layer told the game that
  it had less and less graphics memory as memory ran low (a rule from the Android project, never at work on the Mac). Above that
  budget the game gives every small thing memory of its own: 13,000 requests instead of 290 blocks. The console's graphics chip
  can only cache large blocks, so it drew 55 million triangles per second instead of 600: 92 of 99 ms per frame. Repeated on the
  Mac with little free memory: 28,816 blocks before, 290 after the fix.
- **The crash**: 700 MiB were free, but in gaps too small for the driver's 16 MiB. Nearly all memory is one region now, taken at the
  start and filled from both ends (`platform/os/blocks.h`). Against the console's own allocator on the Mac: 6 more blocks of 64 MiB
  fit after Act 3's requests, instead of 1.
- **Held at 30** (log 35): 14 of 45 readings under 29.5 fps, the lowest 22 at the pool.
- **Uploads sent along with the picture** (log 36): no gain. 32.3 ms on average with it and 30.7 without, two turns each;
  frames over 45 ms 0.75 and 0.78%. But that start wasn't held at 30, where the graphics chip is the limit anyway: the waits come
  at the end of a frame, when nothing is left to do. Held at 30 (log 35) they come in the middle: 18 of 31 long frames have one, about
  20 ms, with about 15 ms of the drawing thread's work still to come, and in 12 of them five or six uploads were sent before it in the
  same frame. So it is to be tried held at 30: start 4.
- **The comparisons in turns were measured wrong until now** (logs 31 and 36, "[ab]" lines): when two frames were done close together, the
  second wasn't counted, so averages came out too high wherever short and long frames take turns. How much that changed those two
  results can't be told afterwards. Fixed in `vk_ab.c`.
- **Our own thread that sorts models** is among the four busiest in a fifth to a third of the long frames. It did all 650 models of a save
  anew after each loading, 10 s of a core. They are kept in `models.bin` now.
- **The memory test ended at the first fault** (log 37). No crash has ever reached our handler in 37 logs, so the console doesn't seem to
  pass faults on to the program. Memory can't be fetched back unnoticed that way.

Start 1 of that list crashed twice while loading (logs 38 and 39). Our own fault: all but 1.5 GB had become one region, and only requests of
16 MiB and more were served from it. The graphics driver also takes chunks of 4 MiB + 64 KiB, 195 of them (828 MiB) by the end of the
menu, and those had to fit into the rest. About 90 MiB were left there while 5.4 GB lay unused in the region. Every other start would have had the
same region. Now requests from 1 MiB on come from the region, 768 MiB stay outside, and small requests get room in the region if that is
used up. `tests/console_heap_test.c` failed the same way before (82 MiB left) and checks it now.

**Results of logs 40 to 44 (2026-12-25, handheld, starts 1 to 5):**

- **Act 3 runs for minutes and ends normally** in starts 1, 2 and 5. The region of memory works. 50 to 120 MiB are left outside it, 440 to 660 in all.
- It needs about 60 ms per frame (start 1, 2994 frames: half under 58, 95% under 77), so 16 to 19 frames per second.
- **The processor is the limit there, not the graphics chip.** The chip's passes take 22 to 25 ms in the frames that were measured, and no frame
  waits for it. ServerWorker takes 58 to 65 ms per frame, a whole core; it manages 9 ticks per second instead of 30. GameThread
  takes 44 to 50 ms, and all cores are 75 to 80% busy. Fewer shadows won't make Act 3 faster until that has changed.
- Held at 30 on the Nautiloid: 12% of the frames over 35 ms without merged uploads (4130 frames), 23% with them (1725 frames). The
  runs differ in length, so this isn't exact, but nothing speaks for merging.
- The far shadows weren't recognized once on the console (start 5: 0 drawn, 0 taken over). So its comparison means nothing. Cause open.
- The thread that simplifies models worked for 54 s in each Act 3 run, about half a core while it lasts. 284 models were given up in log 40; fixed since.
- The shader cache can't be saved in Act 3: that takes 119 MiB in one piece, which aren't there.

**What Zak saw in those starts:** 13 to 16 frames per second in 1 and 2; people far in the distance are still drawn, and some pop-in would be
fine; 3 held better than 4; no flicker in 5 (where the far shadows weren't active, see above). Merged uploads are dropped.

**Results of logs 45 to 48 (2026-12-25, docked: CPU 998, GPU 1007, memory 3200 MHz; driven from the Mac with `mlpad`):**

- Act 3, start 1: 24 to 25 frames per second standing after loading, 16 to 17 at the slowest while walking. Not comparable with the handheld runs: other
  clocks, a newer build, and a fuller `models.bin`. The processor's clock is lower than in handheld mode, the memory's is higher.
- Without dynamic crowds (start 9): 26 to 27 standing, 1 to 3 more nearly everywhere on the way. One run each.
- Crowds in turns in one run, standing still (start 10, four turns of 30 s each): 39.0 ms without and 40.7 ms with them on average; 6% and 12% of the frames
  over 45 ms. The people gather again only slowly after each switch, so this is the least it can be. Not a default yet: it takes all
  passers-by away, not only the distant ones.
- Memory (start 11): 4096 lines spread over 16 MiB take 27 to 30 ns each, over 256 MiB 28 to 32, close together 16 to 21. So looking up pages costs
  next to nothing, and the large pages work, also for the code. An access that misses all caches takes 205 ns.

- A faster processor (log 49, start 12, with Zak's consent): 1523 instead of 998 MHz in turns of 30 s within one run, standing still in Act 3, graphics
  chip and memory unchanged at 1007 and 3200 MHz. Four turns each: 31.6 ms instead of 41.8 on average, 95% under 37.5 instead of 48.5, over
  35 ms 13% instead of 99%. The system allows it (`clkrstSetClockRate`), and the rate was back at 998 MHz after each turn, before the game quit.
  Calculated from it: about 29 of the 42 ms shrink with the processor's clock and 13 don't. Not measured: handheld mode, heat, power, walking.

- Fewer ticks of the server (log 51, start 12, normal clocks, standing, four turns of 30 s each): 6.6 instead of 11.4 ticks per second, 40.2 ms per
  frame instead of 42.6; over 45 ms 13% instead of 23%. ServerWorker computes 30 ms per frame instead of 42, GameThread 30 to 31 instead of
  33 to 35. Not looked at yet: how much later people react. Log 50 was the same start with a setting that the program refused (more than
  100 ms), so both sides were the same: 41.7 and 42.1 ms. Differences of half a millisecond mean nothing in such a comparison.

- People only up to 30 m from the camera (log 52, start 13, normal clocks, standing, four turns of 30 s each): 41.9 ms per frame instead of 42.9, but
  the slowest frames got no better (95% under 50.5 and 49.8). About 110 of 190 figures per frame are left out, and 120 of 9400 entries
  in the lists of what is drawn. No crash, also not while walking for half a minute; nothing wrong in the pictures. That walk ran at 15 to 18
  frames per second, with the limit switched on for part of it.

- All three together, fewer server ticks, people up to 30 m, no dynamic crowds (log 53, start 14, normal clocks, standing, four turns of 30 s each): 38.8 ms
  per frame instead of 41.5; over 35 ms 79% instead of 99.7%. Alone they brought 2.4, 1.0 and 1.7 ms, so they don't add up. The first
  turn, right after loading, showed no difference; without it, which was decided only after seeing the result, it is 37.7 instead of 41.1.
  With all three GameThread computes 26 to 28 ms per frame (32 to 33 without) and the cores are 60 to 69% busy (70 to 77%). So for about 10 ms
  of each frame GameThread waits for something: that is the next thing to find out. No crash, also not in the walk at the end.

- What GameThread waits for (log 54, start 15, all three savings on, normal clocks, standing): of 37 to 38 ms per frame it computes 27 to 28 and waits 8;
  1.7 are neither (ready without a core, or something that isn't measured). 7 of the 8 are one place, the end of its loop
  (`142d1b695`): an event that job `142490ff0` sets when the job group of the drawing (`147d209a0`, opened by `1425fede0` on thread `main`) is done.
  It runs again within 0.03 ms of being woken. While walking: 48 to 51 ms, of which it computes 34 to 37 and waits 10 to 11, again mostly there.
  Start 7 (the old test of memory regions, long decided) now measures the thread `main` in the same way.

- What the drawing thread `main` waits for (log 55, start 7, the same settings): of 37 to 38 ms per frame it computes 10 and waits 26. 16 of them
  (`1425fee28`) are for GameThread, which sets that event after the main part of its loop (`142d1b66f`); about 10 are for the worker threads'
  jobs of the drawing (`142491e2b`, `142491c25`); the graphics chip, submitting and presenting take 0.5 together. So the two take turns: GameThread
  does its main part, only then the drawing starts, and GameThread goes on when the job group `147d209a0` is done, 7 ms later. Hence a frame is
  GameThread's 28 ms and small waits plus those 7, and saving time in either of the two shortens it. That GameThread mostly waits doesn't mean that
  its own work doesn't count.

- The longest drawing job first (log 56, start 7: `BG3_HOLD_FIRST=1` in turns, the other savings on, normal clocks, standing, four turns of 30 s each): 37.4 ms
  per frame instead of 38.4; over 35 ms 68% instead of 83%, the slowest 5% the same (44.8). No crash, also not while walking.
- The same log corrects what logs 54 and 55 seemed to say. From GameThread's signal until it goes on, 19 to 20 ms pass, not 7: GameThread sleeps for 7 of them
  and works on others' jobs for 11 to 13, which counted as its own computing. So half of a frame is this section, and its longest way is: culling
  (`1423970d0` or `1424e8540`) about 5 ms, `142608e70` 0.6, then one job that records commands for the graphics chip (`142450da0`) 11 to 12 ms on a single
  thread, `1425fc8d0` 0.4. In the game's order that job is ready for about 2 ms before it begins. While walking the section takes 21 to 27 ms.
  What GameThread does by itself before the signal is therefore only about 18 ms (calculated).
- Several threads for the sun's second shadow map, and index buffers looked up without a lock (log 57, start 7 then: `BG3_SHADOW_PARTS=5`, `BG3_QUICK_BIND=1`,
  both in turns together; the other savings and the longest job first throughout; normal clocks, standing, four turns of 30 s each): **32.6 ms per frame instead of
  37.5**, half of them under 31.8 (37.2); the slowest 5% over 39.5 (43.8), the slowest 1% over 44.2 (48.2); over 35 ms 21% instead of 75%. No crash, also not
  while walking. In the pictures the shadows are the same.
  The long job that `142450da0` was takes 3.0 ms instead of 11.7, its four other parts 2.0 to 2.2 each. GameThread is held for 13 ms instead of 19.
  The lookup without a lock helps the other recording threads, too: `142884800` takes 3.7 instead of about 7 ms, `1423aae30` 2.9 instead of 6.6. How much
  of the gain is due to which of the two wasn't measured apart.
  The longest way is now culling (about 5), `142608e70` (0.5), `142884800` (3.7), and that one is ready 2.4 ms before it begins, as the order
  "longest first" of log 56 now puts it behind the shadows.
- The longest drawing job first, once the shadow map is split (log 58, start 7: `BG3_AB=first:30`, both changes of log 57 on throughout, otherwise the same): 32.6
  against 33.0 ms, too little to tell from chance. It confirms the 32.6 of log 57. `142884800` begins 2.2 ms later with it and the shadows' parts 2.8 ms
  earlier, and the section takes 13 ms either way: now it is the work altogether that counts, not one long job.
- Where the processor's time goes with all savings on (logs 59 and 60, start 2, normal clocks, standing, 32.4 ms per frame). Until log 59 the profile
  counted all of our own code and the driver as "system", because the address of the program was read as 0 on the console; log 60 has it right, and
  shares in older notes that name "system" mean waiting, driver and our code together. Two thirds of all samples are threads that wait. Of the rest, the
  game's own code is 84%, and ours, the driver and system calls are 16%: calls to the system's services 3.4, the thread that makes simpler models 2.4,
  the lookup of index buffers 1.1, `memset` 1.0, all of the graphics driver about 2.5 (added up from its largest functions).
  By thread: High workers 33%, GameThread 25%, the server 21%, `main` 6.5%. PhysX building its search trees anew is 4.7% of the game's code.
- PhysX's search trees built 4 times slower (`BG3_TREE_RATE=4`), in turns with the game's own pace, with all other savings on, docked, normal
  clocks, standing (log 62): 30.6 instead of 33.2 ms per frame (half under 30.2 / 33.0, 95% under 36.0 / 39.0, over 35 ms 7.5% / 24.9%). About 3 instead
  of 10 trees are done in 300 frames. Log 61 (31.3 / 33.2 ms) had the same setting, but PhysX steered against it, so its numbers don't count. 16 times slower (log 63) isn't better: 30.8 instead of 32.8 ms, with 0 to 2 trees done in 300 frames. So 4 stays.
- Culling sixteen boxes at a time (`BG3_QUICK_BOXES=1`), in turns, with all other savings and `BG3_TREE_RATE=4` on, otherwise as before (log 64):
  30.7 instead of 31.9 ms per frame. The function itself takes 1.75 instead of 3.1 ms, added up over all threads. Pictures look the same, also
  while walking. Whole runs differ by about 1 ms from each other, so only the difference within a run counts.
- Times of the game's systems (`BG3_SYSTEMS=1`, start 15, all savings on, docked, normal clocks, log 65). Standing, GameThread's part takes about
  17.3 ms with the measuring, 14.8 of it the update. The largest systems on the longest way: cloth 1.7 (GameThread waits for its jobs), `UISystem`
  1.65, `CharacterManager` 1.1 to 1.4, `VisualStreamSystem` 0.9, `TimelineSystem` 0.75, `TransformSystem` 0.6, `MSIdleSystem` 0.55. In other
  stretches, walking among them, the part takes 18 to 23 ms, and cloth 2.1 to 3.5. About 260 small systems add another 3 ms.
- **A crash while walking** (log 66, start 2, all savings and the profiler on, docked): two minutes into a longer walk than any before. The system
  noted 2168-0002, an access to an address that isn't there. Least free memory of all runs so far: 186 MiB, 131 of them in the blocks.
  What the system keeps about it is encrypted, except for time and code; every start now writes both into its log (`error_reports.c`). Tried with
  crashes on purpose (logs 72, 73): after a fault nothing in the program runs any more, so it can't say where it happened. Warnings about
  refused memory now reach the card before the program goes on.
- **The cause is memory** (log 74, start 11: the same walk without the profiler, crashed after about two minutes, too). Just before the end the game wrote
  "Allocation failed. Out of Memory." twice, with 186 MiB free. While walking, graphics memory grows from 2053 to 2309 MiB, and the longest free
  stretch shrank from 317 to 22 MiB. The game's pieces need boundaries of 2 MiB, and the graphics driver's chunks of 4 MiB + 64 KiB lay between them; each could
  leave a gap that no piece fits into. In a simulation with Act 3's amounts that left about 350 MiB unusable. Now the two are cut from opposite ends
  (`blocks.c`), and the log says how much room there still is for the game's pieces.
- **With that change the walk lasts** (log 75, start 11): five and a half minutes of walking without a crash, twice as long as before. But memory is still too
  tight: graphics memory grew from 2053 to 2459 MiB, and at the worst moment there was room for only 24 MiB more of the game's pieces. Five times
  the graphics driver got no block of 64 MiB, which the game coped with. 42 to 48 ms per frame while walking. Next: a texture cache of 128 instead of 384 MiB
  (`BG3_TILE_CACHE_MB`), and a list of what the graphics memory holds (`BG3_VK_ROOM`), both in start 14.
- What throws no shadow into the picture left out of the sun's maps (log 79, start 7: `BG3_SUN_REACH=40` in turns, all other savings on, normal clocks, docked): standing at the
  start 27.6 ms with it and 28.7 without (two pairs: 1.2 and 1.1). At a second place, the camera down a lane, 33.0 and 32.8: there the second map has 1,010 instead of 1,150 things. Elsewhere it was 1,660
  instead of 2,690 and 1,340 instead of 3,490; what that saves while walking can't be told from so few turns.
- The profile of walking with all savings (log 78): 37.8 ms per frame. The main thread waits for 6.2 ms of that outright and spends 2.4 in the update function that looks for jobs.
- Four savings that don't change the picture are on in every start now (`BG3_TREE_RATE=4`, `BG3_QUICK_BOXES=1`, `BG3_SHADOW_PARTS=5`, `BG3_QUICK_BIND=1`; `main.c`). Nautiloid, held at 30, docked (log 80): 33.3 ms
  throughout, standing and walking, one frame of 59 ms. With the camera against the wall near X 31, Y -422 the picture is almost black; it is the same with the savings off (log 81, start 4, in turns). In those turns 1.1% of the frames took over 35 ms with the savings and 3.2% without. Whether
  the game should cut the wall away there isn't known.
- **Loads that no longer wait for the stores before them** (`BG3_QUICK_LOADS=1`, log 85, start 14, against log 84, start 7, otherwise the same): 25.96 instead of 27.09 ms standing. As the scene does the same after each loading,
  the same turns of two runs can be compared: all ten are lower, by 0.6 to 1.5 ms. The same way logs 83 and 84 give 0.8 ms for the quick cloth and 0.6 ms for the loop of the interface. (Turn k of one run against
  turn k of the other. Two runs that are really the same are still to be compared, log 87.)
- Plain loads and stores in large functions, away from what synchronizes (`BG3_QUICK_LOADS=2`, log 86, start 10): 25.72 ms standing, 0.2 less than log 85, which is within the noise (log 87). The gain is in `LDAPR`, which is strictly right; so 1 is the default and 2 stays off.
- The leaner translation (`BG3_IMAGE=bg3-near.nxi`, log 88, start 10): 25.28 ms standing, 0.7 less than log 85, so just above the noise. Walking (96 s) 31.4 ms, log 85 33.1; but log 90, with the usual translation, 31.5, so walking differs by more than a millisecond between runs and this says nothing yet. To be settled by two long walks (logs 92 and 93). It orders large functions only near what synchronizes, which isn't strictly right; it needs a long run before it could become standard.
- A long walk with the leaner translation (log 92, start 10): 14.5 minutes without a crash, no memory refused; 35.7 ms on average, 95% under 43.2. The way leads further into the city than in the short walks, so this is the more honest number for walking. The same with the usual translation (log 93, start 14): 17 minutes, 34.6 ms, 95% under 41.6. So the leaner translation gains nothing while walking, and the usual one, which is strictly right, stays standard. In both walks quick cloth went in turns of 20 s: 34.18 against 35.52 ms (23 turns each) and 33.75 against 34.69 (27).
- The times of the drawing's jobs (log 95, start 15): the drawing section ends 10.1 ms after GameThread's signal standing, 12.1 walking.
- The longest way first, in turns of 3 s (log 96, start 14 then): no gain, 98 pairs walking +0.5 ± 0.3 ms, 14 standing -0.1 ± 0.4. Afterwards "Quit Game" did nothing while the game ran on (first time, cause open); closed from the home screen.
- Single frames of the drawing (log 97, start 15): 20 frames while walking, section 13.9 ms on average. Nearly everything opens only at
  about 7.7 ms, when `1424e8540` is done, which runs from 0.9 to 7.0 ms. "Quit Game" did nothing again; closed from the home screen.
- What the worker thread `WT/High/WT_0` waits for (log 98, start 14 then): 13 of 24.8 ms standing, about 16 of 32 walking, nearly all of it
  without a job to do. No wait inside `1424e8540` shows, but this thread ran only 4 of its 39 runs in log 97 (`main` 18), so that doesn't
  settle it. The game quit normally, with the same program and defaults as in log 97. Start 14 now measures `main` (log 99).
- What the thread `main` waits for (log 99, start 14): no wait at all inside `1424e8540`, which it runs in nearly half of the frames. So that job
  computes for its 5 ms. The profile of log 91 shows only a part of it: `main` has 8.4 to 9 ms of processor time per frame standing, the profile finds
  about 4. The profiler's thread had the same priority as all others and so had to queue while every core was busy; it now runs ahead of them
  and logs how late it is. **Shares taken from profiles up to log 91 are too low for what runs while all cores are busy.**
- New profile (log 100, start 2, program `q-3/elf-100`): the profiler is now 0.006 ms late on average. The biggest part of `1424e8540` is the visibility test
  `1428ac670` with our box test (`quick_boxes.c`) in it. The box test takes 4.2 ms of processor time per frame over all threads, 0.9 of them on `main`.
  A fifth of the 129,000 boxes per frame went the slow way, because one odd box (an empty one, for example) sent all sixteen there. Now only the four with it
  go there; same result to the bit. Start 14 compares both in turns (`BG3_AB=odd:3`, log 101). The game quit at the first press.
- Odd boxes the old and the new way in turns (log 101): no gain, 29.30 against 29.53 ms, and still 25,000 boxes the slow way. So single odd boxes aren't
  the reason; probably whole calls went there because of a plane that is infinite or not the same for all four boxes. That was wrong, too:
  log 102 met no such plane, and no gain (so that change is out again). What is left: lists in which nearly every four boxes have an odd one, places where
  nothing is. The first odd box of a list is now tested once, and all that are the same to the bit get its result (log 103).
  No gain either: only 100 boxes per frame were like that. The one way there that no log had covered: views with more than 16 planes. Up to 64 now go the fast
  way, and the log says for each reason how many boxes went the slow way (log 104). In `1424e8540` the tests within the lists take 0.5 ms (log 103).
- Log 104: that was it. Some views have 17 planes, the fast way allowed 16; 23,000 to 25,000 boxes per frame belong to such views. Now 1,250 instead of 25,000 go
  the slow way (nearly all because there are few), the same result in all reports on the Mac. The box test takes 3.1 instead of 4.2 ms of processor time per
  frame over all threads. **Frame time: no gain to be seen**, standing -0.31 ± 0.33 ms (11 pairs), walking +0.15 ± 0.38 (50). It stays in, as it is exact. The Mac counted in Act 3: one box around each sixteen would decide 4452 of 8701 groups per frame, one around
  each 64 only 782 of 2109; per frame about 4 of 355 arrays change, but with 21,000 of 141,000 boxes in them.
- **The stuck quitting (logs 96, 97, 99) came from the test script.** Pictures from log 101: the first press on "Quit Game" got lost, the second opened the
  question, the third answered it, and the game quit. The script used to press twice only. It now looks what is on the screen after each press.
  Shown for log 101; for the earlier three it is the likely explanation. Why a press gets lost now and then is open.
- The new defaults (quick cloth, the interface's empty loop, `BG3_QUICK_LOADS=1`) on the Nautiloid, held at 30 (log 89, start 3): 33.33 ms, 1.1% of frames over 35 ms, none over 45; before them 1.0% (log 80). No change there, no trouble either.
- **How much two identical runs differ** (logs 84 and 87, start 7): 27.09 and 27.32 ms standing, compared turn by turn; single turns by up to 0.9 ms. So a difference between two runs only counts from about half a millisecond on.
- **The visible points of cloth, four at a time** (log 84, start 7, `BG3_QUICK_CLOTH=1` in turns, normal clocks, docked): 106 ns per point instead of 387, measured directly. Per frame that is 0.2 instead of 0.7 ms standing
  and 0.4 to 0.8 instead of 1.2 to 2.8 walking, over all threads. On the Mac 46.7 million points were the same as the game's own to 0.002 mm and 2 steps of 32767.
- A loop of the interface that has nothing to do, left out (log 83, start 7, `BG3_UI_EMPTY=1` in turns): of no use while the interface has things to do, as for long stretches while walking. **How much it saves isn't settled**: the turns say 1.2 ms
  standing, but logs 83 and 84 show the same differences from turn to turn although they compare different things (-1.5 -2.3 -0.4 -0.1 -1.8 and -2.3 -2.6 -0.7 +0.5 -2.0). After loading, the scene has a rhythm of its own
  that turns of 20 s meet the same way each time. From the profile about 0.5 ms are expected. The earlier comparisons had turns of 30 s and pairs that agreed. From now on: turns of a few seconds.
- Times of the game's systems (log 82, start 15; one run): the main thread's part of the update is 15.8 ms per frame standing and 20.9 walking. On the longest way through it, standing and walking: waiting
  for cloth 1.07 and 2.41, `CharacterManager` 1.19 and 1.80, the interface 1.22 and 1.36, `VisualStream` 0.83 and 0.86, `Transform` 0.60 and 0.78, `Timeline` 0.59 and 0.63, crowds 0.30 and 0.49. Changes
  handed out after the update: 0.76 and 1.53. The server's thread goes from 9.0 to 15.8 meanwhile. So walking costs more nearly everywhere, and cloth most.
- **Nearly all functions translated the direct way** (log 77, commit de36769): standing 29.0 ms against 31.3 in log 76 without the cloth change, which are otherwise the same
  settings but another run, so the gain of 2.3 ms may be off by about 1. Start 14 has the older translation for a second comparison. Walking 38.6 ms against 40.2 (log 76, half of the time with less cloth)
  and 43.0 (log 75); the ways differ.
- **A texture cache of 128 MiB** (same run): at the worst moment of the walk there was room for 236 MiB more of the game's pieces, not 24 to 48; the driver was never refused memory.
  Graphics memory: images 970 MiB, buffers 950, 132 of the blocks empty. Nothing looks different in the pictures.
- Far people moved less often (same run, `BG3_PEOPLE_RATE=1` in turns): no gain, 29.1 with it and 29.0 without. 35 of 45 figures rested per frame.
- Cloth less often (log 76, start 7: `BG3_CLOTH_RATE=0:2,15:4,25:10` in turns, all other savings on, normal clocks, docked): standing 30.1 ms with it and 31.3
  without; the four pairs of turns say 1.3, 1.1, 1.2 and 0.9. Walking the turns differ too much from each other to tell.
- Of the main thread's update, 1.8 ms per frame standing and 2.4 walking are the update function `142d1e1b0` itself (logs 60 and 66). At least about half of that is a loop that looks
  into three queues for jobs: it waits there for jobs of others, such as those for cloth.
- Walking, per frame, compared with standing (logs 66 and 60, `BG3_PROFILE`; one run each, and log 60 without the later savings, so only roughly): the
  game's code takes 22.8 ms on GameThread instead of 18.6, 23.7 on the workers instead of 22.6, and 20.7 on the server's thread instead of 16.1.
  The largest single function is one around a figure's cloth (`1424801f0`): 3.6 ms over all threads, 1.3 more than while standing.

Tests can run without a person now: `mlpad` starts the game, walks a fixed route, quits, and turns on FTP. The console is docked then.

**For handheld mode, by hand (from 2026-12-26 on; replaces the older list).** The program and the start list are on the card.
**It may stand still for good while loading:** once in 18 loadings so far (logs 114 to 131), cause unknown. If it does, wait 30 s before closing it with HOME and X: it
writes down by itself where every thread is, and may go on again then. Tell me either way.

1. **14. Act 3 with all savings, held at 30 frames**: close the message about avatars, then walk through the city for three minutes, also where you
   haven't been. How often does it drop below 30, and does it feel steady? Do houses, people or textures appear late, now that loading comes last?
2. The same start, if there is time: a conversation, a trade, a fight. Does anything react late? The game's server ticks 6.7 times per second in
   this start (`BG3_SERVER_US=150000`) instead of up to 30.
3. **3. Last save, held at 30 frames**: the Nautiloid with the pool scene, as before. Does it still dip?

Tell me if textures stay blurry for long or change between blurry and sharp.

The number for the longest frame in the corner now counts when the graphics chip has finished a frame, not when the game hands it
over. It can be lower than before without anything being faster.

If it says that the system uses the addresses that the game needs, close the homebrew menu with HOME and open it again.

The log has the time of every pass every 10 s, with its triangles, runs of vertex and pixel shaders, and the gaps (`VKPROF`).
The monitor's lines, every 15 s,
name the threads that compute most, in ms per frame: a single one near 33 ms would be the next limit.
`tools/console.py logs <folder>` fetches all logs (each into its number below the folder) and a picture every 20 s.

**2026-12-30, Zak's feedback from handheld play (logs 563 to 574) and what came of it.** All twelve runs ended regularly.

| What Zak saw | State |
|---|---|
| The dynamic size should begin at 480p and have no cap; 360p is too blurred | 480, 540, 600, 660 and 720p by the load. 360p is no option any more. Walking through Act 3 at handheld clocks: 35 of 4,147 pictures late, 0.8 % (578), mostly at 480p |
| "600p" with FSR 1 was faster than with FSR 2 | It was: FSR 1 drew 985x554 there. All upscalers now draw the same sizes |
| Figures beyond 20 m left out: too aggressive | out of the launcher |
| The player's own party should be animated in each picture, cloth too | built (`conversation.c`, `people_rate.c`). It costs nothing that can be measured: 25.41 ms per picture with it, 25.46 without, 26 stretches each by turns in Act 3 with a party of four (590, handheld clocks, not held at 30) |
| In conversations and cutscenes nothing should move less often for being far away | built; Lae'zel's scene (593), the helm's with its battle (594, five turns, 1.0% of the pictures late) and the crash (588) play through with it on the console, and all three on the Mac |
| ASR: black screen that fades in again | It came back for Zak after a first fix (log 619). The likely cause is found, seen with a test picture on the Mac's chip (`tools/test_upscalers.sh`), see "ASR's black pictures" below |
| The beach is seen before the crash scene | The server stood still until the loading screen was over, and then ticked at 150 ms. It now runs at the game's own rate for 9 s after a loading screen. Console, one run with a picture a second (588): the crash scene follows the loading screen at once, no beach and no T-poses before it |
| Slower with the camera close | The graphics chip needs 19.4 instead of 15.4 ms at 480p, handheld clocks (587: walking the same way, by turns three times each); a picture 26.7 instead of 25.4 ms, not held at 30. Close up one looks along the street instead of down onto it: twice as many models in the shadow maps (3.6 instead of 1.4 ms) and in the picture. Not the cloth. The size that follows the load takes care of it |
| Icons pop in each time a character's menu opens | The game throws away every picture of the interface that nothing has used for 5 s. Small ones (less than 256 pixels) stay for 10 minutes now (`keep_icons.c`). Mac, party of four: the second time a character's wheel opens none of the 9 to 33 icons is loaded again. The same on the console (596): 30 to 43 at the first opening for each of the four, none at the five after that |
| Docked: up to 720p, enlarged to 1080p | on by default (`BG3_DOCKED_OUTPUT=1080`): a walk through Act 3 with a true 1920x1080 picture, drawn at 540 to 720p by the load: 0 of 4,259 pictures late, the chip at 56.5 degrees, 938 MB of memory left at least (592, one run). In the run before it (589) only the last step was 1080p: the game was never told that its window had grown |
| 600p stayed although "Dynamic Resolution" was shown | The launcher left values of earlier versions in the settings' file. It takes them out at its start now |
| Real-time reflections off | The Linux version switches them off itself. What shines in blood are highlights and fixed probes |
| Loading takes long | see below |

**Zak's handheld test of 2026-12-30, 11:15 to 11:40 (logs 618 to 621), and what came of it:**

- **Loading was slower instead of faster in handheld mode, and it was our doing.** With the memory (2133 to 3200 MHz) and the graphics chip (306 to 561 MHz) raised beside the system's
  loading mode, the processor does half as much, though the system still says 1523 MHz. The same step of work at each start (`[loads]`, one thread) took 505 to 515 ms in these four logs, 252 to
  259 ms in the twelve handheld ones before that change (563 to 574), 253 to 259 ms in 44 docked ones, and 393 ms docked at 998 MHz (622). So LoadModule took 12.9 s instead of 7.5, Act 3's level
  89.4 s instead of about 55, and the stretch near 75 %, in which the server's and the client's thread compute 250 to 400 ms per picture, about 30 s instead of 12. What brakes it isn't
  known (the power it may draw, probably); whether the memory or the graphics chip sets it off isn't, either. Docked tests can't show it. Now nothing is raised in handheld mode beside the system's
  own loading mode, which also ends right after loading again, as the graphics chip is slow in it. The monitor's lines tell what the processor really does ("CPU really … MHz").
- **A fixed size other than 480p was never drawn.** 600p (619) and 540p (620) were chosen and 853x480 drawn: the factor was set before the first picture, so nothing seemed to have changed later, but the
  view was older. Since the sizes became heights (2026-12-30, 02:31). Fixed (`render_size.c`), with a test. What was compared at "600p" since then was compared at 480p.
- **ASR's black pictures.** ASR brings the picture into the range of 8 and 16 bits by its mean brightness, and that follows within about a second. When the picture gets 30 times darker from one
  frame to the next, as at a cut from a fire to a dark room, nothing of it is left until then: black for most of a second, and it fades in again, as Zak describes. Seen with a test picture on the
  Mac's chip (`tools/test_upscalers.sh`; 0.3 to 0.01, 23 frames wrong). Two more ways to the same: one point above 65,504, or a mean above 655, is too large for 16 bits. Now a change to twice or half as
  bright is followed at once, and the mean stays in bounds (`tools/build_upscalers.sh` changes Arm's shader). All 20 cases of the test then stay within 3 %. FSR 3.1 passes as it is. That Zak saw
  this very thing is likely, not proven: no log says how bright pictures were. The game's exposure isn't part of it, it always says 1 (`[upscale] exposure`, helm scene). On the console with the change, the battle at
  the helm at 600p for 11 minutes: 925 pictures looked at, none black but the one while the game starts (630). There is no run of the same scene that showed the fault before, so this is no proof either.
- **The Druid Grove's sacred pool (621: 22 to 28 fps in handheld, the chip 37 to 43 ms a picture).** The green light isn't it, 2 to 2.8 ms. It is grass: 2.5 million triangles in the picture itself, 1.7
  to 1.9 million in the depth pass before it, and 1.7 to 2.0 million more in a pass that only notes how far things have moved since the last picture, for the upscaler: 5.2 to 6 ms there, about 1.1 ms
  elsewhere. Leaving out all that this pass draws, in turns, showed what it is: grass, flowers, shrubs, and the figures. Spread plants come with two lists of matrices and nothing else, so they can be told apart by the
  pipeline's layout, and only they are left out now (`BG3_STILL_PLANTS=1`, `still_plants_test`). Mac: 19.9 instead of 24.7 ms. Console, docked clocks: that pass 0.83 instead of 3.3 ms, all of the picture 19.3
  to 20.1 instead of 21.8 to 22.1 (626 against 624). With handheld clocks at 480p, by turns in one run (629): 37.1 instead of 41.6 ms a picture, 27 instead of 24 fps; that pass 1.7 instead of 6.2 ms.
  Not 30 yet: the picture itself takes 10.5 ms, the depth pass before it 5.5, both mostly grass. Since then grass and flowers are left out of the depth pass too (`BG3_PLANTS_ONCE`, `alpha_cut.c`): Mac, by turns,
  16.8 instead of 19.6 ms, pictures alike. **On the console (633, handheld clocks, five turns of 8 s each): 33.6 instead of 37.3 ms, 29.7 instead of 26.8 fps, the depth pass 1.55 instead of 5.56 ms, the picture pass 0.25 more; pictures alike.** Before both changes it was 41.6 ms. Blades right in front of the camera get a little softer; with the pass they are sharper, but in steps. The game's own reach of grass is at its lowest already.
- **A fifth of GameThread's time in the slow part of loading was a search by name:** PhysX converts the shapes of a level from another system's format and looks up the class of each field with one string
  comparison after the other (`quick_names.c`). The place where a name was found is remembered and checked. The Druid Grove's level: 23.5 instead of 31.0 s (626 against 624, one run each); Act 3's
  50.2 instead of 53.3 (628, 627), as the server's thread, which has more to do there, isn't helped.
- **The wait at 100 % can't just be cut short.** With 8 s at most instead of 20 the world was shown 11 s earlier, but without its statue, rocks and walls, and the figures without bodies (626). So levels
  wait as before. What makes it long is the graphics chip in the system's loading mode: 50 ms a picture at 306 MHz, 21.3 s (624), against 17 ms and 12.8 s at 1007 MHz (625). In handheld the loading mode now
  ends where this wait begins, which gives the chip its 561 MHz back, and the first playable pictures the usual clocks. With handheld clocks from there on: 18.2 s (629).
- **The slow seconds right after loading** were the loading mode itself: 19 to 23 fps while it was still on for 50 checks, 28 to 30 as soon as it ended (621).

**The change of level after the Nautiloid's crash (588, 591; docked, clocks at their highest):** 45 s in both. Unloading 4.6 s, loading the level 25.8 (the server's thread alone), swapping 8.2,
preparing 8.8 to 11.5. In the 8.2 s of swapping one worker unpacks the scene's models and animations (Granny's BitKnit, `1473acb90`: 74% of its samples); an ordinary load has 0.7 s there. Each step of the
unpacking needs the one before, and the translated code is good, so native code would save perhaps a fifth (estimated). More would come from unpacking several files at once, which the game doesn't do. Not for the early build.

**Where the loading time goes (logs 578 to 583).** The log now has a line for each large state of the game (`[state]`, `load_state.c`). Seconds, docked, one run each:

| | 578 | 581 | 583 |
|---|---|---|---|
| StartLoading: the logos | 6.9 | 0.1 | 0.1 |
| LoadModule | 22.0 | 7.5 | 7.5 |
| LoadMenu: the title's world | 15.7 | 16.3 | 12.5 |
| LoadLevel: Act 3 | 60.5 | 54.6 | 54.7 |
| PrepareRunning: waits at 100 % | 24.3 | 17.1 | 9.6 |
| all of them | 144.7 | 109.4 | 97.4 |

- **Files that aren't there.** The game looks for each file by itself before it takes it from an archive: 69,000 questions while it loads the module, for ten folders that
  an installed game doesn't have. On the console each goes to the service for the card, 11.4 s of the threads' time (580). Missing folders are remembered now (`missing.c`).
- **Zeroing.** Before each line of the rules the game sets 135 KiB to zero, 5.7 s in all; 6 KiB are enough (`quick_words.c`).
- **The wait at 100 %** ends when no piece of a texture has been missing for 6 pictures in a row, or after 20 s. It counts pictures, so loading screens run at 60 now
  (`BG3_LOAD_FPS`). Mac, title: 16.7, 12.4 and 13.9 s at 30, 7.2 to 9.7 s in six runs at 60. After a level the times scatter too much to tell.
- **The title at once:** its first picture, with at most 3 s of that wait, is as sharp as the one 10 s later (586). So the title waits 1 s at most (`BG3_TITLE_WAIT`); levels wait as before.
- **One picture of 5 s before the title** (578 to 586, the same each time) is the interface library reading the descriptions of its pages, on one thread, in many small parts. Left alone.
- **The faster clocks ended too early,** as soon as a world had been drawn for 5 s, though that happens behind the loading screen; and the system set the graphics chip to
  306 MHz just after we had set it. Now they last until the loading screen is gone and are looked at each second (583). The chip stayed below 49 degrees. Docked only since log 621, see above.
- **The level is one thread's work:** the server's, 47 of 54 s (582). The largest part, 8.9 s, is the story engine reading its state. 1.7 s went into searching the lists of the
  map's cells from the front (`quick_cells.c`).

**Memory while walking: two leaks of the game itself (2026-12-30).** An hour at the Last Light Inn on the console took 11 MB more every minute (log 613), an hour in Act 3 on the
Mac 1.1 GB. Standing still nothing grows. Snapshots before and after a walk (`tools/heap.py`'s format) showed what is new, and nothing in the game points at most of it any more:

- PhysX shapes, thin upright boxes 50 cm wide, that the search for a way puts along the edges of the ground's cells: 340 a second, 272 bytes each. The game makes a shape, gives it to a
  body and doesn't let go of it itself (`PxShape::release`), so it outlives the body.
- Requests for a way, all of the figure that is steered with the stick: 3.5 KB each, asked for a point just ahead, up to 18 a second, and never given back.

The same walk with none of our changes leaves both behind, too (74,000 shapes, 1,500 requests). `BG3_GAME_LEAKS=3` (`runtime/src/game_leaks.c`, on by default on the console) lets go of the
shape and gives the request back. Mac, nine minutes with it: 0 of these shapes left, 71 requests (6,300 without it, after half the time), and all the memory in use 3,035 MiB before and 3,030 after. The same
nine minutes without it: 71 MiB more. **On the console** (log 614 against 613, the same walk in Act 2): 2,418 MB free after 4 minutes and 2,444 after 20, before the
change 2,420 and 2,256. It costs no time: ten laps without it 0 of 8,644 pictures late, with it 1 of 8,735 (615, 616); the 120 of 33,634 in log 614 came at one spot of the
way and not in the run after it. **Act 3 on the Mac**, the same way through the city: 4,333 MiB in use after 4 minutes and 5,056 after 36 without
it, 4,419 and 4,576 with it, level from minute 20 on. **What is left:** about 0.5 MB a minute, 320 bytes at a time: tasks of movement for the same figure that nobody holds. Not looked into further.

- **The release candidate, 2026-12-30 (commit 17cea54):** unpacked onto the card from the zip, one tile in the homebrew menu, launcher, Play, title screen: no errors (log 650). Cloud sync with the real Steam cloud and own test saves: 20 of 20 checks on the Mac
  with two pretend consoles, then on the Switch one sent, one fetched with the old version kept as a copy. **The log onto the card every 2 s (log 649, Act 3, handheld clocks, 30 turns each):** 13.7 % of the pictures over 35 ms, without it 12.1 %; perhaps
  chance, but now it is every 5 s (that interval isn't measured by itself).

# Done

- **Logs 411 to 413 (Zak, handheld, 2026-12-29): the first long play in handheld.** 411: 360p to 480p by the load, mostly 30, 2.11% of the frames over 35 ms. 412: 600p, 22 to 30 fps. 413: fixed 480p, 35.5% over 35 ms, nearly all of that in conversations. At least 1081 MiB of memory left. Sleep, HOME, docking and undocking work; the battery lost about 20%.
  What Zak saw: **360p is too blurred even on the small screen, 480p is the least**; the clothes' rare steps can be seen even on one's own character at medium distance, but are bearable; light in close-ups and effects of magic look better than they need to; things popping up far away don't bother. **What bothers: at the start of a conversation clothes are flat for some seconds until their texture arrives. And it takes long from the press on a person to the conversation**, similar with some actions in battle. Below 30 in conversations hardly mattered: 24, held, is enough. New goal: **480p with 30 frames, 24 in conversations.**
- **Conversations cost the graphics chip 31 to 40 ms at 480p (log 413, reports 41 to 56).** G-buffer 6.1 ms (1.0 million triangles), light 2.6, depth 2.4, hair and what else is see-through 2.3, lamps' shadow maps 2.3 (5.3 per frame), sun 2.8, FSR 2's largest pass 2.2, motion 1.5. Too much for 33.3 ms, enough for 41.7. A quiet one (Withers in the camp, log 415) costs 23 ms.
- **The inventory beside a Traveller's Chest works on the console (log 415):** opened, items moved both ways, closed; that crashed log 410. The launcher translated the game again by itself after its update (log 414).
- **From the press on a person to the first camera of the conversation: 1.50 s on average with the server ticking every 150 ms (`BG3_SERVER_US`; log 418, five conversations, 1.27 to 1.90), 0.96 s with `BG3_SERVER_HURRY=3000` (logs 416 and 417, three, 0.72 to 1.20).** For so long after A, X or Y it ticks as often as the game wants. The first picture comes about 0.7 s after that camera in both cases. The Mac took 1.47 s once.

- **24 frames in conversations (`BG3_SCENE_FPS=24`, `conversation.c`) hold, and the screen stays on (log 418).** A rate that doesn't divide 60 makes the system change the screen to 120 Hz (`nwindowSetFrameRates`): the television was black for 2.5 s at the start and the end of the conversation, and darker in between (log 416). Told to stay at 60, the system rounds 24 to 20 (log 417). So each picture now gets its own interval, two and three refreshes in turn, as television shows films: 33.3 and 50.0 ms, measured.
  A conversation is there while the game has cameras for a scene (list `7c385f0`: 0 in the world, 37 with Withers, 58 in the main menu) and a party (`7c253b8`: 4, none in the main menu).
- **`FogQuality=0` is the finest, not the coarsest (log 416 against 415, both with Withers):** its volume passes take 2.99 instead of 0.80 ms. The 2 that we have is the cheap end. `DOF=0` saves 1.2 ms of the chip's time (0.73 and 0.44), but only in close-ups. `CloudsQuality=0` changed nothing there.

- **Textures at the start of a conversation (`BG3_TILE_LOG=1`, log 417):** after the cut exactly 128 pieces of streamed textures arrive in each frame, for about ten frames: a limit of the game. Then up to 4 s of whole textures, up to 100 million texels in one frame. Neither Withers nor Volo had flat clothes in any picture; that was in places with more people.

## Not on the list any more
In turns on the last save, for a later list: `BG3_ASK_FENCES=1` (`fences`), `BG3_LUA_LAZY=1` (`lua`), `BG3_SERVER_US=66666` (`server`: do movement or
clicks feel different?).

## Q-2: probe 2 (2026-12-24)
Log: `~/.local/share/bg3-nx2/console/q-2/probe2.txt`. Vulkan, memory and card space are fine.

## Q-1: capability probe (2026-12-24)
Log: `$BG3NX_STORE/console/q-1/probe.txt`.
- Log 105 (start 15, single frames, program of log 104; medians, 90% range in brackets) against log 97. Standing: `1424e8540` takes 3.4 (3.2 to 3.5) instead of 4.4 ms
  (3.6 to 5.9), the drawing 9.5 instead of 10.7. Walking: the drawing takes the same, 13.5 against 13.8 ms, but what GameThread does before it 20.4 (18.8 to 20.9)
  against 16.4 (15.2 to 18.4). Runs 102 to 105 were all slower while walking (31.2 to 31.6 ms) than 97 and 99 (28.7 to 29.2). Whether that is the program
  or the walk is what logs 107 (program of log 97) and 108 (the current one) are for, both start 15.
- `BG3_SLOW_SYSTEMS=3`: three of the update's systems run only every third frame, each in another one: what stands between the camera and the characters (0.48 ms), which
  sounds are muffled (0.37), what is picked (0.31; all from log 94). All are on the longest way, so at most 0.77 ms of the frame (calculated). Measured next, start 14.
- Log 106 (`BG3_SYSTEMS=1`): the update takes as long as in log 94, system by system. Log 107 (program of log 97, start 15): as slow while walking as the current program,
  before the signal 19.3 ms (18.5 to 20.1), so nothing had become slower; log 97 had an easier walk. Standing, `1424e8540` takes 4.2 ms with the old program and 3.4 with
  the current one, so the box test does help there.
- While walking nearly all systems take about a quarter longer than standing, also those that have the same to do (log 106). Either the caches, which all cores share, or
  GameThread queues for a core, as all threads have the same priority. `BG3_PREFER=GameThread` lets it go first; start 12 compares, log 110.
- Log 108 (the current program, start 15): the same as log 107 while walking; standing the drawing takes 9.5 instead of 10.5 ms.
- Log 109 (start 14, `systems:3`): the three systems every third frame. Standing 0.56 ± 0.17 ms less (20 pairs of turns), walking 1.20 ± 0.29 less (110 pairs), frames over
  35 ms 18.9% instead of 24.6%. No crash. But that build could lose something: two of the three also ask what was added or removed in this very frame, and only one-frame
  requests had been checked. Since then a system runs whenever there is such news, and picking is out: it forgets what it knows about things to be picked when one dies or its
  tags or states change. `MSIdleSystem` (0.47 ms: where characters that stand still may stand) takes its place. To be measured again, start 14.
- Log 110 (start 12, `prefer:3`): GameThread goes first for a core. Standing 0.64 ± 0.19 ms less (20 pairs of turns), walking 0.65 ± 0.39 less (97 pairs; 0.41 without the
  outer tenths), frames over 45 ms 2.0% instead of 2.5%. So part of what makes GameThread slower while walking is waiting for a core, but not most of it. Only this one thread
  should go first: on the first Switch threads of one priority take turns by the clock only at the lowest one (not checked on this one), so several that spin could keep each
  other from running.
- Other systems that could run every third frame, as they ask for nothing that is there for one frame only: `CharacterModeSystem` (0.15 ms), `RoomPortalFadeSystem` (0.09),
  `SeeThroughSystem` (0.05), together about 0.2 ms less. Only if log 112 is good.
- What GameThread waits for in the profile of log 100, by place in the code: `142d1e1b0` is the most expensive function (1.15 ms), but about 40% of that is the
  queue where it asks for work, so it is idle there. Outside the loops over the kinds of entities no other place costs more than about 0.15 ms.
- Log 111 (start 13, `fetch:3`): asking for memory ahead in the loops over the kinds of entities changes nothing: standing -0.08 ± 0.21 ms (20 pairs of turns), walking
  +0.17 ± 0.33 (98 pairs). The profile shows that these places take time right behind a load, but not that the load itself is what takes it. Stays off.
- The corrected `BG3_SLOW_SYSTEMS=3` in Act 3 on the Mac: up to 51 of 300 frames left out before had news about sounds, which the program of log 109 lost; now the system runs
  in those. Log 112 measures it (start 14); then start 13, which now has both (`systems+prefer:3`), log 113.
- What makes the slow frames slow (72 single walking frames of logs 105, 107 and 108; the slowest quarter against the faster half): 14 ms more, 11 of them before the signal.
  The largest difference is `14279b080` on the `WT/Low` threads, 1.1 against 11.5 ms before the signal: it loads what comes next, on up to four threads for as long as 50 ms.
  With log 97 (97 frames): median 31.6 ms where it takes less than 0.5, 35.1 with 8 to 18 (3 frames only), 41.9 with more (4 frames only). All threads have one priority, so it
  takes cores from the frame. The game means to put its `High` threads before its `Low` ones, but gives up on that at the start, as `nice()` has too small a range here ("performance
  might degrade significantly"). Start 12 now lets GameThread, `main` and the four `High` threads go first, six threads for six cores; log 114. Sound has its own thread above all.
- The end of the drawing (from when `142450da0` is ready, 3.9 ms standing, 5.4 walking), simulated from the same frames: `142450da0` waits 2.9 ms on average as it is in the lower
  queue. Letting it go first makes things worse (+0.7), as the long jobs then end later. Only the longest first helps, 0.26 ± 0.05 ms standing and 0.43 ± 0.07 walking; for that
  the queue would have to know how long each job takes. Splitting `142884800` in three alone gives 0.1 to 0.2. Not built.
- Log 112 (start 14, `systems:3`, the corrected program): 0.56 ± 0.14 ms less standing (20 pairs of turns), 0.94 ± 0.31 walking (96 pairs), frames over 35 ms 21.5% instead of
  26.0%. No crash. Ready to become a default once log 113 (together with GameThread first) is good.
- What the `WT/Low` threads compute while loading (log 100, the 363 long frames against the usual ones): half of it in two functions that hardly run otherwise. `1473acb90`
  unpacks models and animations (Granny's BitKnit format), 2.55 samples per long frame against 0.22; `14323c310` works on entities under a shared lock, 2.06 against 0.04.
  All of their work in the game's code is 9.6 samples per long frame against 1.5. Unpacking in native code would help only a little; first log 114. (The many samples at
  `svcWaitForAddress` are threads that sleep, not work.)
- Log 113 (start 13, `systems+prefer:3`): the slow systems and GameThread first together 1.38 ± 0.24 ms less standing (20 pairs of turns), 1.39 ± 0.32 walking (95 pairs),
  frames over 35 ms 21.7% instead of 29.1%. The slowest are as before: 95% under 41.5 instead of 42.0 ms, 99% under 48.0 with both. Defaults on the console from now on.
- Log 114 (start 12, `prefer:3` with the six threads GameThread, `main` and `WT/High/WT_0` to `3`): standing 1.43 ± 0.18 ms less (20 pairs of turns), walking 2.85 ± 0.29
  less (96 pairs). Over 35 ms 14.5% of the frames instead of 30.8%, over 45 ms 0.8% instead of 2.4%; 95% under 39.0 instead of 42.5 ms, 99% under 44.5 instead of 48.5. No crash,
  no more gaps in the sound than before. Default instead of GameThread alone. To be looked at: whether the game's server still gets its share. If more than 0.2 s lie between
  two of its ticks, the game's time runs slower; `BG3_SERVER_LOG=1` now counts that, for both ways apart (start 13, log 115).
- Log 115 (start 13, `systems+prefer:3` with the six threads): standing 2.28 ± 0.20 ms less (20 pairs of turns), walking 2.78 ± 0.32 less (95 pairs). Over 35 ms 10.0% of the
  frames instead of 22.3%, 95% under 37.8 instead of 41.2 ms. The game's server ticks as often as before, 152 against 151 ms apart (150 asked for with `BG3_SERVER_US`), but 20
  of 2343 ticks come more than 0.2 s after the last instead of 1 of 2355, so the game's time loses a little there. Loading takes as long as without, to within 5 s.
- Log 116 (start 14, everything on, held at 30) **stood still for good at 75% of loading**, with the default of six threads that go first. The log ends there too, but it
  is written by a thread of the lower step, so it can't tell whether others went on. Logs 114 and 115 loaded with the same setting, so it depends on chance. Suspected: the six
  wait in loops for one of the others, which gets no core. Now a thread like the others tells every 4 ms that it runs, and a guard before all puts all threads on one step when
  that stops for 60 ms or no picture comes for 300. Both are counted (`[prefer] since the start`), which will tell whether the suspicion is right.
- Logs 117 to 121 (start 14 with the guard, `elf-117`): five of five loaded. **That doesn't prove the guard:** only one of three loadings without it had hung, and five good ones in
  a row would happen by chance about one time in eight. The guard never saw the others without a core for more than 20 ms (it acts at 60), so nothing supports the
  suspicion yet. It acted 25 to 28 times in each run because no picture came for 300 ms, all of it normal for loading. Next: `stuck.txt`, and start 13, where the guard only watches.
- Log 117, Act 3 held at 30, docked: standing 33.33 ms, 6.6% of the frames over 35 ms; walking 33.74 ms (29.6 per second), 21.2% over 35 ms, 1.1% over 45 ms. No gaps in the sound.
- **Waiting for fences is not what makes the longest frames long** (those the log writes out, 59 of about 20,000 in log 117). In 28 of them the program waits 25 ms for fences on average, in
  the others 0.8, but it is always the four threads that load, after their own uploads. The thread that hands over the picture never waited more than 4 ms there in any of
  276 such frames (logs 112, 115, 117). The waits only show that something is being loaded. What is long in these frames is the game's own thread: 41 to 62 ms of computing.
- Logs 122 to 129 (start 13, the guard only watches): eight of eight loaded. In all logs of Act 3 so far, 15 loadings with the six threads first went through and one stood still (116);
  65 without them went through. That fits the priorities as the cause, but chance would give the same often enough. **The cause is not known.** `stuck.txt` stays on in every start.
- Logs 130 and 131: the hang report tried out during normal play (`BG3_STUCK_TEST=200`). It names what each thread waits for and the game's calls that led there, and the game goes on
  afterwards. The system gives no registers for a thread that sleeps, so both come from the threads' own stacks.
- **How far comparisons in turns can be trusted** (log 133: 14 minutes of Act 3 with every frame's time and nothing switched, replayed as if something had been). False differences, typical and at worst:

  | Turns | Standing | Walking |
  |---|---|---|
  | 3 s | ±0.07, 0.1 ms | ±0.15, 0.3 ms |
  | 7 s | ±0.5, 0.7 | ±1.3, 2.0: they fall into step with the walk of the script |
  | 10 s | ±0.2, 0.4 | ±0.1, 0.3 |
  | 20 s | ±0.6, 0.9 | ±0.5, 1.2 |
  | 30 s | ±0.9, 1.4 | ±0.5, 1.1 |

  So from now on only 3 s. All of logs 101 to 115 have that. **Older results of about 1 ms, with turns of 20 and 30 s, are less certain than they read:** people up to 30 m (1.0), quick boxes (1.2), cloth
  rate (1.1), the sun's reach (1.2), quick loads (1.1), quick cloth (0.8), the interface's loop (0.6). The large ones stand: shadow parts and quick bind 4.9, tree rate 2.6, server ticks 2.4.
  To be measured again with 3 s.
- **A picture in reserve** (calculated from log 133; `BG3_BUFFER`, see `ideas.md`): pictures that stay on the screen for longer than 33 ms, walking: 9.4% today, 2.4% with one in reserve, 2.0% with two, 1.7%
  with three. Standing 4.1% and none. The calculation puts 14% of the frames over 35 ms for today's way, where logs 117 and 132 measured 16 to 21, so it is a little too good.
- Log 134 (start 10, `buffer:3`): the system holds the rate of 30, with the same three pictures as before. How long they stay on the screen isn't known, as the driver has no `VK_KHR_present_wait`; so
  this run proves nothing yet. Frames were finished at almost the same distances as with the pacer (14.6 instead of 17.6% over 35 ms), which says little about what is seen. Again as log 135,
  with the freed image slots as the clock.
- **A picture in reserve, measured on the screen** (log 135, start 10, `buffer:3`, docked, the system's freed image slots as the clock; the first numbers of this kind). Walking, with against without:
  shown for longer than 33 ms 4.7 instead of 7.7%, for less 0.1 instead of 5.4%. So 1 picture in 21 is uneven instead of 1 in 8. Standing: 0.4 instead of 5.5% uneven. The frame rate is the same
  (29.3 and 29.7 per second). Less than calculated (2.4%), as a finished frame needs another 20 to 25 ms on the graphics chip, which takes up most of the reserve; with that in the calculation it is 3.2 to 8%. A fourth
  picture (`BG3_BUFFER=2`, 4 MiB, one more frame of delay) should bring 2.2%: log 136. Starts 3 and 14 have `BG3_BUFFER=1` from now on.
- Log 136 (start 10, `BG3_BUFFER=2`): **the game ended while starting**, as the driver refuses a chain of four pictures (`-3`) and the game doesn't look whether it got one. Three is the most, so one can wait. The
  program now asks for the limit and keeps to it. A second one in reserve would need pictures of our own and a copy for each; the calculation gives 2.2 instead of 3.2% shown too long for it.
- `BG3_EVEN_TIME=1` (`even_time.c`): the game moves everything by the time between two looks at the clock (`142d1b730`), and with a reserve those are less even than the pictures on the screen. Calculated from log 133 with
  one in reserve, walking: the step and the time on the screen differ by 1.3 ms on average, 0.9 with the smoothed clock. So the reserve hardly makes movement uneven even without it. Start 12 (`time:3`), log 137.
- **Even time steps** (log 137, start 12, `time:3`): how far the game's step is from the time its picture's successor took on the screen. Walking 2.0 ms on average instead of 3.8, by more than 8 ms in 3.9 instead of
  8.4% of the pictures; standing 0.35 instead of 1.9 ms, and never by more than 8 instead of 4.2%. More than calculated. The frames take as long as before. Default on the console from now on; it only acts with a picture in reserve.
- **What makes the walk slow** (log 133, 62 blocks of 300 frames, 24.6 to 36.5 ms): not single frames, but stretches. Means over 3 s are above 33.3 ms for 21% of the time; with every frame 3 ms shorter it
  would be 4%, with 4 ms 2%. What goes along with them is the number of figures with cloth close by: 8.3 in the slowest quarter, 3.2 in the fastest, about 0.6 ms for each, whether its cloth is
  moved in that frame or rests. Together with the number of times that boxes are tested and the length of the lists that explains 87% of the differences. **It doesn't show a cause yet.** Next: start 2 with
  `BG3_AB=near:3 | BG3_PEOPLE_NEAR=14`, people further than 14 m from the camera left out in every other turn, and a profile that keeps the turns apart (`tools/profile.py --sides`); log 139.
- **Seven savings measured again in one run** (log 138, start 7, each on or off by chance every 3 s, `tools/ab_many.py`; ms less per frame, docked, Act 3 without a limit):

  | Saving | Standing (19 pairs) | Walking (99 pairs) | Frames over 35 ms, walking | Before |
  |---|---|---|---|---|
  | Quick cloth points (`mesh`) | 0.24 ± 0.65 | **2.30 ± 0.32** | -18 points | 0.8 to 1.3 |
  | Tree rate (`tree`) | 1.45 ± 0.73 | **2.01 ± 0.29** | -15 | 2.6 |
  | People up to 30 m (`people`) | 1.14 ± 0.48 | **1.61 ± 0.33** | -13 | 1.0 |
  | Cloth rate (`cloth`) | 0.43 ± 0.50 | **0.88 ± 0.30** | -7 | 1.1 |
  | The sun's reach (`reach`) | 0.63 ± 0.66 | 0.16 ± 0.32 | -1 | 1.2 |
  | Quick boxes (`boxes`) | 0.90 ± 0.45 | 0.00 ± 0.33 | 0 | 1.2 |
  | The interface's empty loop (`empty`) | 0.13 ± 0.50 | -0.13 ± 0.30 | -1 | 0.6 |

  So `BG3_SUN_REACH`, which leaves out some far shadows, isn't worth it for the processor while walking; it stays in Act 3's starts until handheld mode has told whether the graphics chip needs it. The other two change
  nothing in the picture and stay on.
- The cloth's part of the update (logs 94 and 106 against the number of pieces close by): GameThread waits for `phx::PhysXSceneClothSolverUpdateSystem` (`1424830b0`), 1.1 ms on average and 0.07 to 0.15 more for each piece. The next system
  that only GameThread may run waits for it because of its place in the order, as the game links such systems to all before them, not necessarily because it needs the cloth. Start 8 now logs the order of all systems with what
  they share (`[order]`, log 140), to calculate what letting the cloth finish beside the others would bring.
- **What people between 14 and 30 m cost** (log 139, start 2, `near:3` with the profiler): 0.93 ± 0.33 ms per frame walking, 0.87 ± 0.44 standing. There is no single place: about 0.4 ms of GameThread's drawing section (lists of what is drawn,
  `14249bbe0`, `14249da60`, `14249fcf0`) and 1.3 ms spread over the drawing's workers.
- **The order of the systems** (log 140, start 8): between the clothes' solver and the lights of the characters only the interface (`14240e980`) could use the clothes, and only as it says that it may use anything. GameThread stands
  still for up to 1.3 ms before it, and the interface takes 0.9 to 1.0. `BG3_CLOTH_BESIDE=1` (`cloth_beside.c`) lets only the lights wait for the clothes. On the Mac it ran through loading, walking and the menus
  without trouble, with no gain there. Start 12 has it in turns (`beside:3`), log 141.
- The second gap: 0.88 ms before `ls::VisualLoaderSystem`, as `ls::VisualStreamSystem` (`1432a22a0`, 0.8 ms on one thread) has to be done first. It decides by distance what to load. Of its queries two are about news of one frame only
  (a changed distance, things that have moved), so it could leave out frames without any.
- **Clothes beside the interface, first version** (log 141, start 12, `beside:3`): 0.54 ± 0.30 ms less walking, 0.28 ± 0.17 standing, about half of what was calculated. No hang.
- Why only half (log 142, `[order]` now says how often a system runs on GameThread): GameThread helps out with others' work while it waits and so takes the clothes itself in about 41% of the frames, the muffled sounds
  in 42%, the streaming in 68%. Then nothing runs beside it. `BG3_CLOTH_BESIDE=2` lets it leave the clothes and the sounds in the common queue, and moves the sounds, their places and the switching off of physics, too; log 143.
- The streaming by distance (`1432a22a0`) can't leave out frames: something has moved in every one (log 142). The two systems for groups of things that run with it are left out in 2 of 3 frames.
- `BG3_KINDS_AHEAD=1` (`kinds_ahead.c`), third try at the loops over the kinds of entities. Logs 90 and 111 found nothing for asking ahead alone. New is only that kinds without anything for the query are passed over in our own
  code, which matters for `142739b20` (what has been changed) at most. Little is to be expected; it goes along in the next run by chance, and comes out again without a gain.
- **Clothes and sounds left to others while GameThread works out the interface** (log 143, start 12, `beside/stream:3` by chance, 126 pairs of turns walking): **0.82 ± 0.23 ms less walking**, frames over 35 ms 4.0 ± 1.4 points
  fewer; standing 0.15 ± 0.15. No hang. On the Mac it also ran through the inventory, the journal, the map and the way to the camp and back into play. `BG3_CLOTH_BESIDE=2` is the default on the console now.
- Distances only every third frame (log 143): nothing, 0.22 ± 0.23 ms more walking. Taken out again (1de39d1 has it).
- Calculated from log 142: by what the systems say they use, another order gains 0.5 ms at most, except for the interface.
- The same again with the walks that pass over kinds (log 144, start 12, three by chance, 117 pairs walking): clothes 0.68 ± 0.26 ms, frames over 35 ms 2.5 ± 1.5 points fewer, so log 143 holds. `kinds`: nothing, 0.11 ± 0.26 ms more;
  taken out again (2a6e429 has it). That was the third try at these loops (logs 90 and 111). No hang.
- **Single frames with today's defaults** (log 145, start 15, 32 frames standing, 45 walking; medians). Walking: 18.2 ms before GameThread's signal, 12.6 for the drawing. Before the signal 1.3 threads have a job besides GameThread, during the drawing
  4.7 of 6. Nearly everything waits for the camera's visibility test (`1424e8540`, 4.3 ms on one thread, done at 5.9) and the sun's (`1423970d0`, done at 4.8); after that the two longest recording jobs (`142884800`, `1423aae30`, 4 to 5 ms each) decide.
  Both visibility tests use `1428ac670`, about 4.5 ms of processor time per frame over all threads with what it calls (calculated from log 139's profile). Splitting the camera's alone would gain 1 ms at most, as the sun's is next.
- In there the game goes over all boxes twice more for the distances from which and up to which things are shown, also over those that are out already. `BG3_QUICK_RANGES=1` (`quick_ranges.c`) leaves those out, with the same result to the bit
  (40,000 random lists against the game's own loops). Measured in log 146.
- **Log 146** (start 12, `ranges/hidden:3`, 140 pairs of turns walking, 19 standing): `BG3_QUICK_RANGES` saves 0.73 ± 0.26 ms walking and 0.48 ± 0.15 standing, frames over 35 ms −3.4 ± 1.6 points. **Default.**
  `BG3_QUICK_HIDDEN` (`quick_hidden.c`: whether something is hidden behind others, the same answers) +0.24 ± 0.26 walking, −0.21 ± 0.15 standing: no gain shown, so it stays off. Both gave the game's own results in a whole run on the Mac (up to 4,900
  questions and 6,500 groups of boxes per frame).
- **The scripts' garbage** (log 139's profile, added up by call): 3.8 to 5.1 ms of processor time per frame over all threads, 0.9 of it on GameThread; nearly every round finds nothing. `BG3_LUA_LAZY=1` was never measured by itself. On the Mac it holds 2.6 MiB and 6 to 19 MiB.
- **Workers that sleep while jobs wait** (an upper bound, as jobs under 0.01 ms aren't logged; log 145, `tools/timeline.py`'s lines): 3.1 ms per frame in which the game wants a worker to run that sleeps, 1.2 in which it doesn't want more to run though all that it wants are busy. Each job goes through
  WorkerThreadScheduler, which has the priority of the server and of what loads. Only 30 of 112 gaps over 0.3 ms end right after a job of those, so that explains a part at most. `BG3_WAKER_FIRST=1` lets it go first; `BG3_WAKE_MORE=1` (`wake_more.c`) wakes as many as there
  are jobs besides those that run. Next: log 147, start 8, `lua/waker/wake:3`; then single frames again (start 15).
- **Log 147** (start 8, `lua/waker/wake:3`, 118 pairs of turns walking, 19 standing; what each saves): `lua` 0.69 ± 0.14 ms standing, 0.26 ± 0.25 walking; `waker` 0.16 ± 0.17 and 0.38 ± 0.25; `wake` 0.37 ± 0.16 and 0.27 ± 0.25. Frames over 35 ms walking: 0.0, −2.1
  and −1.1 ± 1.3 points. No hang. `BG3_LUA_LAZY=1` is a **default**: clear while standing, not shown while walking. The other two are each within what turns of 3 s can feign, so they are measured once more as one. Next: log 148, start 8, `waker+wake:3`.
- **Log 148** (start 8, `waker+wake:3`, both worker fixes as one, 116 pairs of turns walking, 20 standing): on minus off −0.07 ± 0.28 ms walking, +0.07 ± 0.14 standing. **No gain**; what log 147 showed was chance. Both stay off. Log 149 (start 15) records
  single frames with them by chance, to see whether they close the gaps at all.
- **The walk's own time hasn't become shorter:** 30.2 ms in log 115, 30.0, 30.5, 30.1, 29.8 and 30.4 in logs 143, 144, 146, 147 and 148 (with savings partly off), though clothes beside, distances and the scripts' garbage add up to 1.8 ms in turns. Standing it has: 22.9 to 21.9 ms, where turns say 1.3.
  Runs differ, as other people cross the way each time, but that is a guess. Next: log 150, start 8, `beside+ranges+lua:3`: the three together.
- **Log 149** (start 15, single frames, `waker/wake:3`, 280 frames): with WorkerThreadScheduler first the time in which a worker sleeps though a job is ready falls from 3.1 to 1.8 ms per frame (2.17 to 1.40 ± 0.21 where it is to be woken, 0.92 to 0.41 ± 0.08 where all that are wanted are busy).
  The drawing isn't shorter for it (10.9 and 10.4 ± 0.3 ms), nor the frame (−0.04 ± 0.27 ms walking). So the jobs that wait aren't those the frame waits for: a few long ones after each other and GameThread's own work are. More work side by side doesn't help here,
  shorter long jobs do. Both ways and `BG3_QUICK_HIDDEN` are out of the program again (last in commit 3b817fe).
- **What splitting the drawing's long jobs could gain** (calculated: `tools/replay_drawing.py` plays the 281 frames of log 149 again on six threads; unchanged 10.26 ms, measured 10.60): the camera's visibility test on two threads 0.45 ms, the sun's as well 0.66, both on
  three 0.75, with the three longest recording jobs in two 0.99. During the drawing 4.7 of 6 threads have a job, so even perfectly spread it would gain about 2 ms. Not built. The update before it takes 17.6 ms, most of it on GameThread alone: that is where more can be had.
- **What makes the slow frames slow now** (242 single walking frames of log 149; the slowest quarter against the middle half): 35.6 instead of 28.8 ms, 4.1 of them in the update and 2.7 in the drawing. Nearly every job takes longer; no single one stands out. Loading
  (`WT/Low`) costs the update 0.9 ± 0.4 ms and the drawing 0.4 ± 0.2 per thread that is busy with it, though the frame's threads go first (from the differences of neighbouring frames). But it is only 0.36 threads on average, and more than one in 6.6% of the frames, so
  letting only one load at a time would leave 18.2 instead of 18.6% of the frames over 33.3 ms (calculated). Not built. Without any loading 10% are over it: it is the place.
- **Corrected:** times per frame taken from the call stacks of log 139 were a third too low (those of the scripts' garbage, of the sound and of what is hidden; now 1.5 times that here and in `ideas.md`; the 4.5 ms of the visibility test were right). Stacks are kept only while there is room, for 11,009 of the 16,624 frames,
  and were divided by all of them. With 11,009 they agree with the complete counts (9.6 and 10.1 samples per frame on GameThread). What was measured in turns isn't touched by this. GameThread computes 20 ms per frame in this walk, 1.2 of them waiting for jobs; the
  largest single things are `ecl::CharacterManager` 1.5, `147718760` 1.5 and `ls::VisualChangeRequestSystem` 0.9; the rest is spread over some hundred systems.
- **Log 150** (start 8, `beside+ranges+lua:3`, clothes beside the interface, distances and the scripts' garbage together, 116 pairs of turns walking, 20 standing): **1.85 ± 0.32 ms less walking, 1.44 ± 0.15 standing**; frames over 35 ms 8.0 instead of 12.8%, over 45 ms 0.51 instead
  of 0.86%. Alone they were 0.68 to 0.82, 0.73 and 0.26 walking, so they add up; that whole runs seemed no faster is the difference between runs. Whole runs can't show less than about 1 ms. Next: log 151 (start 14), everything on and held at 30: how many pictures come too late.
- **Log 151** (start 14, everything on, held at 30, one picture in reserve; docked): frames over 35 ms 10.4 instead of 19.2%, over 45 ms 0.26 instead of 0.93%, 95% under 37.0 instead of 40.0 ms, all compared with log 137 of the same morning (another run, so roughly). How many pictures came
  late on the screen isn't known, as start 14 didn't have `BG3_SHOWN_LOG=1`; it has now.
- **Handheld clocks while docked** (`BG3_HANDHELD_CLOCKS=1`, Zak agreed on 2026-12-26): processor 1100, graphics chip 561, memory 2133 MHz, only within the range that the system names, only while the game is played, back to the docked rates at the end. So handheld speed can be measured without
  anybody holding the console; heat, battery and the picture on its own screen can't. Log 152 was meant to be
  the first such run but ran with docked clocks: the system names ranges, and the first version of the check knew only single rates and refused. It serves as the docked run below.
- **Logs 153 to 155: Act 3 with handheld clocks at three render sizes** (starts 9, 5 and 6 of that build; all savings, uncapped; clocks confirmed by the system's own reading; separate runs, which differ by about 1 ms by themselves). Ordinary frames, standing / walking:

  | Log | Clocks | Drawn at | ms per frame | fps | over 35 ms, walking | graphics chip, middle value, walking |
  |---|---|---|---|---|---|---|
  | 152 | docked | 640x360, FSR 2 | 22.4 / 28.6 | 44.7 / 35.0 | 8.9% | 14.9 ms |
  | 153 | handheld | 640x360, FSR 2 | 24.2 / 31.1 | 41.3 / 32.2 | 20.2% | 25.1 ms |
  | 154 | handheld | 853x480, FSR 2 | 25.6 / 34.2 | 39.1 / 29.2 | 34.4% | 31.1 ms |
  | 155 | handheld | 985x554, FSR 1 | 25.3 / 32.8 | 39.5 / 30.5 | 30.1% | 29.1 ms |

  So 480p costs about 3 ms per frame with handheld clocks, and the graphics chip then needs nearly the whole 33 ms. Where its time goes at 480p (middle values): depth and G-buffer 7.4 ms, compute passes 5.4, sun shadows 4.4, FSR 2's largest pass 2.2, motion vectors 1.1.
- **Zak's choice (2026-12-26):** 853x480 with FSR 2 is the aim, if it doesn't cost much of the frame rate. Log 156 was the same with docked clocks.
- **Log 156: 853x480 costs nothing worth mentioning when docked:** 28.8 ms per frame walking (34.8 fps) instead of 28.6 (35.0), 22.6 instead of 22.4 standing; the graphics chip needs 17.1 instead of 14.9 ms.
- **Log 157: simpler models from nearer on don't help** (model detail multiplied by 0.3 instead of 0.5, 480p, handheld clocks, against log 154): 28% fewer draws in the picture and 26% fewer in the sun's maps, but more triangles while walking; 33.9 instead of 34.2 ms, which is
  within the difference between runs, and the same graphics time (31.3 and 31.1 ms). With 0.15 there are clearly more triangles still (Mac, same view: 1.71 instead of 1.15 million): apparently the game shows several things merged into one model then. Not pursued.
- **Log 157 also ended in a crash: out of memory** after about 9 minutes, with the coarser models only. The game's large requests were 2.8 to 2.9 GiB instead of 2.6 to 2.7 (log 154), the free memory went down to 160 MiB, and then 32 MiB for the game could not be had. Another reason to leave that setting alone. No other run from 153 to 162 ran out; the least they had free was 307 to 439 MiB.
- **After that crash the memory stayed at the handheld rate:** 2133 instead of 3200 MHz, in every run from 158 to 162. The system had set only the processor and the graphics chip again. Runs with handheld clocks want 2133 anyway, so 158, 159 and 161 count. **The docked runs 160 and 162 don't count** as docked results. Now the program puts the memory back at the start and never takes a handheld rate for the docked one (`hand_repair`, `clock_docked`).
- **Log 158: changing the size while the game runs** (`BG3_RENDER_TURNS=6:0,2`, handheld clocks, Act 3): 65 changes without a hang. The frame of the change takes 7 ms longer (middle value; 32 at the worst), the next one is normal again. Right before against right after: 360p is 1.7 to 2.1 ms per frame faster than 480p (uncertainty 1.1 to 1.6).
- **Log 159: the size follows the graphics chip** (`BG3_RENDER_SIZE=2,1,0:28`, handheld clocks, uncapped, walking): 31.7 ms (31.6 fps), 23.1% over 35 ms. Fixed 360p had 31.1 and 20.2% (log 153), fixed 480p 34.2 and 34.4% (log 154). 28 sizes in 513 s, of which 357 s at 360p, 78 at 423p, 78 at 480p.
- **Log 161: the same held at 30** (on-screen times, handheld clocks): walking, 3.3% of the pictures stay longer than 33 ms (1 in 30), 0.24% longer than 50 ms; 31 of 61 pieces of 10 s have none, the worst has 33%. Docked at 360p it was 3.0% (log 137, an older build). So Act 3 isn't locked at 30 in handheld mode. What holds up those pictures isn't settled: in the slowest quarter of the run the program waits longer for the graphics chip (17 against 8 ms, which includes the waiting for the 30 fps limit), but the game's main thread also needs 26 to 29 of the 33 ms.
- **Log 163: 600p against 480p docked, in turns** (memory at 3200 MHz again; `hand_repair` put it back at the start): 600p costs 0.9 to 1.6 ms per frame (uncertainty 0.6 to 0.9). Walking 28.9 ms (34.6 fps) for both sizes mixed, fixed 480p had 28.8 (log 156). The graphics chip needs 19 ms, 90% of the readings are under 23.
- **Log 164: docked, held at 30, 480p or 600p by the graphics chip's time** (`0,4:24`): walking, 1.6% of the pictures stay longer than 33 ms (1 in 64), 0.17% longer than 50 ms; 38 of 59 pieces of 10 s have none, the worst has 17%. Fixed 360p had 3.0% (log 137, an older build). 319 s at 480p, 205 s at 600p. The chip had room left, so the budget goes from 24 to 27 ms.
- **Log 165: the Nautiloid held at 30 with handheld clocks, 360p to 480p by the graphics chip's time:** walking, 4 of 20,285 pictures stay longer than 33 ms, 65 of 67 pieces of 10 s have none. But it is at 360p nearly all the time: there the graphics chip needs 28 to 31 ms at 360p (two ways of measuring agree), while the game's main thread needs only 8.6. So the Nautiloid is limited by the graphics chip and Act 3's slow stretches mostly by the main thread; an earlier act isn't by itself one with room for a larger picture. The largest passes: G-buffer 3.6 ms, a pass on one image at the size of the picture 3.2, one on two images 2.6, shadow maps of 1024x1024 2.3 and smaller ones 1.8, compute at 160x90 2.1.
- **Log 166: the automatic size is on by default** (start 3, docked: 480p and 600p). **Log 167: people in Act 3** (`near:3`, docked): without all but the nearest 3.74 ± 0.38 ms less per frame walking, 2.39 ± 0.39 standing; frames over 35 ms 2.8 instead of 10.5%. That is the most there is to gain from them.
- **Log 168: fire and hidden things on the Nautiloid** (handheld clocks, 640x360, uncapped, `BG3_AB=effects/lamps:3`, `BG3_VISIBLE_LOG=1`): the see-through pass (fire, smoke, sparks; seen in pictures on the Mac) costs 2.92 ± 0.12 ms, what the lamps' shadow maps show 1.71 ± 0.12, of 28.9. **Things without a single pixel in the picture are 65% of the G-buffer pass's triangles** (middle of 179 frames, 34 to 75%; `visible.c`, an occlusion query around each draw). On the Mac 74% in the first room and 1 to 7% in the main menu.
- **Log 169: the same in Act 3:** things without a pixel are 46% of the triangles (middle of 110 frames, 24 to 76%), and most where there is most to draw: 1.8 of 2.6 and 2.2 of 2.9 million triangles in two of the heaviest frames, 0.3 of 0.9 standing at the start. Fire and lamp shadows cost nothing that can be measured there (0.18 ± 0.35 and −0.08 ± 0.35 ms).
- **Log 170: the game's simpler models from nearer on don't help the Nautiloid either** (0.3 instead of 0.5, handheld clocks, 360p): 2.46 instead of 2.25 million triangles in the picture (middle values) and 29.5 to 29.8 ms per frame instead of 28.9 (log 168; separate runs, which differ by about 1 ms by themselves). As in Act 3 (log 157) there are more triangles, not fewer. Done with.
- **Logs 171 and 172: things without a pixel left out** (`unseen.c`, a version only for measuring: one that comes into view is missing for up to about 20 frames; handheld clocks, 360p, `BG3_AB=unseen:3`). Nautiloid: 2.05 ± 0.27 ms less per frame walking, 2.00 ± 0.22 standing, with 43 to 53% of the known triangles left out of the picture. **Act 3: 1.42 ± 0.43 ms more walking, 1.18 ± 0.50 standing**, although 43 to 63% are left out. Suspected: the work per thing, two locks and a query each, for up to 700 things in three passes, on the threads that the frame waits for. Being tried: only things of 3000 triangles or more (logs 173, 174).
- **Logs 173 and 174: only things of 3000 triangles or more** (`BG3_UNSEEN=3000`, otherwise as 171 and 172). **Nautiloid: 2.42 ± 0.27 ms less walking, 2.00 ± 0.14 standing** (only the 49 pairs of the real walk: the game didn't quit by its menu and stood for four more minutes), with about as many triangles left out as before (44 to 53% of the known ones). Act 3: 0.28 ± 0.38 ms more walking, 0.49 ± 0.44 standing, so nothing gained, but the loss is mostly gone. Being measured: what each step of the work takes (log 175).
- **Logs 175 and 176: crashed while loading, both times** (`2168-0002`), with the first version that timed the steps of the skipping. Very likely cause: it read `cntvct_el0`, which nothing else in the console's program does; the console's library reads `cntpct_el0`. It now takes `os_monotonic_ns()`, and `build_switch2.sh` refuses the other one. Confirmed: with that changed the same start loads and runs (log 177).
- **Log 177: what the skipping itself costs in Act 3** (things of 3000 triangles or more, all threads together, per frame with it on): finding out which thing is drawn 0.55 to 2.02 ms for 165 to 516 draws, about 4 us each; deciding 0.04 to 0.19; asking 0.01 to 0.02; answers 0.01 to 0.03; reset nothing. The first went through a list of up to 4,096 pieces of memory each time, with a lock; now the place is kept with the buffer and read without it (to be measured). On and off differ as before: 0.16 ± 0.52 ms more walking, 0.78 ± 0.58 standing.
- **Logs 178 and 179: version A** (a box for each thing left out, asked about in every frame; in turns of 3 s, handheld clocks, 360p). Finding out which thing is drawn now takes 0.05 to 0.09 ms per frame instead of 0.55 to 2.0. Act 3 (178): 0.28 ± 0.41 ms more walking, 0.30 ± 0.47 less standing, so no gain that can be seen, and no loss. Nautiloid (179): **1.08 ± 0.26 ms less walking, 1.38 ± 0.25 standing**; the first version, without boxes, had 2.42 and 2.00 (log 174). It leaves out less: 10 to 36% of the triangles of things it knows instead of 25 to 48%. A likely reason: one box around something long and bent can be seen although the thing can't (on the Mac 23 to 35% of the hidden ones). So there are up to 16 now (log 180).
- **Log 180: up to 16 boxes for each thing**, turned with it (`divide` in `vk_index.c`), Nautiloid in turns: **1.50 ± 0.26 ms less walking, 1.62 ± 0.17 standing**. Deciding takes 0.4 to 0.55 ms per frame, all threads together, asking 0.06.
- **On the Mac, a minute of walking and turning on the Nautiloid:** in 221,000 comparisons no thing with a pixel had boxes without one (one large box was wrong in 1 to 3%, where the camera was in it). Of the hidden ones' triangles 7 to 42% have a box that can be seen, with one large box 18 to 54%. With everything drawn, and counted what would have been missing (`BG3_UNSEEN_CHECK=1`): something in 131 of 5,399 frames, more than 200 of the 409,440 pixels in 29, more than 2,000 in one. The same count on the console, where a frame takes longer: log 181 (start 4). Act 3 again: log 182.
- **Log 181 (start 4): what would be missing on the console**, Nautiloid, 5,400 frames of walking and turning at 360p (230,400 pixels), the answers two frames late: something in 260 frames, more than 200 pixels in 53, more than 2,000 in 8, 4,454 at the most. Of 424,000 things with a pixel the boxes had none in 4. The boxes are now 0.6 m larger on each side instead of 0.3 (0.3 instead of 0.1 cost only one or two hundredths of the hidden triangles); log 183 counts again.
- **Log 182 (start 5): Act 3 in turns with up to 16 boxes:** 0.64 ± 0.49 ms more walking, 0.37 ± 0.49 less standing; with log 178 no gain, perhaps a small loss. The threads that draw spend 0.3 to 0.8 ms per frame deciding, about 1.6 us for each draw. So it should only be on where the graphics chip is the limit, as on the Nautiloid. Log 183 counts how often the threads wait for each other there.
- **Logs 183 and 184: margins of 0.6 m.** Counted as in log 181: something missing in 195 of 5,399 frames, more than 200 pixels in 28 (53 before), more than 2,000 in 7 (8), 5,324 at the most. In turns on the Nautiloid: 1.36 ± 0.34 ms less walking, 1.71 ± 0.21 standing. Of the time for deciding (0.4 to 0.55 ms per frame, all threads) a quarter is waiting for each other; about 20 things are looked at for each draw.
- **On by default since then, but only where it is worth it** (`worth_it` in `unseen.c`): on when the graphics chip's time is 92% of the frame's or more, off below 80%. Being tested in logs 185 (start 5, Act 3), 186 (start 6, Nautiloid; both `BG3_UNSEEN_ALWAYS=0`) and 187 (start 3, as it is played). `BG3_UNSEEN=0` turns it off.
- **Log 185 (start 5): Act 3 with the skipping only where it is worth it:** on in about 150 of 5,400 frames, 0.03 ± 0.43 ms more standing, 0.73 ± 0.45 less walking (more than so few frames can explain, so mostly chance). It costs nothing there.
- **The sun's shadow maps on the Nautiloid (Mac):** they can't be left out (`BG3_AB=sun:<s>` leaves them empty: sunlight then falls through the ship's walls). But at least 51% of their 1.9 million triangles leave no mark in them, as they are behind others as seen from the sun (`BG3_VISIBLE_LOG=2`, 388 frames of walking; 44 to 55%; 0.2% seen again in the next frame). In Act 3 12%. A lower bound, as no depth pass comes before: what is drawn before the thing that hides it counts as seen. 86% of the triangles belong to things that `unseen.c` can tell apart. Log 188 (start 4) measures what these maps cost on the console.
- **Logs 186 and 187:** the Nautiloid in turns with the skipping only where it is worth it (start 6): 1.67 ± 0.38 ms less walking, 1.69 ± 0.21 standing, on in practically all its turns. But held at 30 (start 3) it never came on: dynamic resolution keeps the chip at about 80% of the frame then. So it is now also on while the game waits at least 4 ms per frame for the screen and the chip is busy for half of the frame or more (off below 2 ms).
- **Log 188 (start 4 then): the sun's shadow maps on the Nautiloid cost** 2.24 ± 0.27 ms standing and 1.50 ± 0.38 walking, handheld clocks, 360p.
- **`BG3_UNSEEN_SUN=1`: what is behind other things as seen from the sun isn't drawn into its two maps.** There the box alone decides, tested in the finished map, so the order of drawing doesn't matter; of what is drawn every eighth frame asks. On the Mac 36 to 44% of the maps' large triangles are left out on the Nautiloid, and in turns (`BG3_AB=behind:4`, a picture per second, standing and walking) the brightness never jumped, which it did at every turn with the maps empty. Being tested in logs 189 (start 4, in turns), 190 (start 5, held at 30 with handheld clocks) and 191 (start 9, Act 3 likewise).
- **Log 189 (start 4): the sun's maps without what is hidden from it**, Nautiloid, in turns: 0.48 ± 0.18 ms less standing, 0.23 ± 0.29 walking; 40 to 45% of the maps' large triangles left out, as on the Mac. Less than the triangles promise (the maps cost 2.24 and 1.50).
- **Logs 190 to 193 (starts 5 and 9): held at 30 with handheld clocks**, but the skipping was hardly ever on: the time that the game waits for the chip and the screen is only 0.2 to 1.1 ms per frame wherever it is counted. The Nautiloid held 30.0 throughout at 360p with 26 to 30 ms on the chip. **Act 3 held 27.5 to 30, and it fell below 30 where the graphics chip took 29 to 30 ms at 360p, not where the main thread took longest** (25 to 27 ms there, up to 29 where it held). So what saves time on the chip counts in Act 3, too.
- Now the thread that computes most tells whether there is time to spare. **Log 195 (start 5): the skipping is on all the time**, 30.0 throughout, 28 ms on the chip, and for a few seconds there was room for 423p and 480p, which never happened before.
- **Log 194 (start 4, `fsr:3`): FSR 2's largest step with 5 reads instead of 16**: 0.22 ± 0.05 ms standing, 0.35 ± 0.38 walking. By default now.
- **Where the chip's time goes in Act 3's heavy frames** (81 frames over 26 ms, 360p, handheld clocks, logs 172 to 193): 30.2 ms in all; G-buffer 5.45, **the pass before it that draws depth only 5.12, with the same 2.25 million triangles**, the sun's maps 4.2, FSR 2's largest step 2.3, motion 1.05. Nothing reads the depth between the two passes (recording of a frame). On the Nautiloid 3.4 and 3.0 ms. Leaving out the first pass was measured once, as 0.4 ms (log 12), but by comparing two whole runs, which can't show less than 1 ms, in the first room. Log 196 (start 4, `depth:3`) measures it in turns.
- **Logs 196 to 199: without the pass that draws depth only**, handheld clocks, 360p, in turns. 196 (Nautiloid) and 197 (Act 3) left out only draws whose shader wasn't marked as one that cuts holes: 0.56 ± 0.04 ms less standing on the Nautiloid, 0.06 ± 0.36 walking; in Act 3 the chip worked 0.25 ± 0.06 less standing, 0.73 ± 0.56 walking. Most marks were wrong, though: they stuck to handles that the driver gives out again. **199: the whole pass left out in Act 3 (`BG3_NO_ZPRE=2`): the chip works 1.14 ± 0.04 ms less standing and 2.47 ± 0.61 walking**, the frame is 0.06 ± 0.13 and 1.03 ± 0.80 shorter. That is the most there is to gain; holes are filled with it.
- **What the depth pass is good for**: on the Nautiloid (Mac) 1,050 of its 1,140 thousand triangles have a depth shader with holes and one without in the next pass. 84% of those are drawn by a single shader, which cuts holes only if a value of the material is 1, and then only near the lines from the camera to the character: the game's cut-out for what stands in the way. All other draws with this kind of shader could do without the depth pass.
- **Two crashes while loading in one night**, both new: Mac, 02:47, Nautiloid, address 0 in `ecl::TimelineCameraSystem` (1421e7010); console, 03:00, Act 3, log 198 ends in the middle of loading, the system's report says 2168-0002 (invalid memory access) without an address. The same starts went well right after. Two different causes, see below.
- **The depth pass without what the next pass can draw by itself** (`BG3_NO_ZPRE=3`, `depth_pass.c`): solid surfaces and those whose holes are switched off just now are left out, and the next pass writes their depth. The console's driver can change the depth state while drawing (`VK_EXT_extended_dynamic_state`). Mac, Nautiloid, in turns: about 1.5 ms less per frame, 1.2 to 1.3 of the chip's time, and nothing wrong in the 12 pictures looked at. Not measured on the console yet, because of the crash below.
- **The Mac's crash while loading is understood** (it came again at 03:35, same place, same values): `ecl::TimelineCameraSystem` looks for the scene of a timeline in a table, doesn't find scene 0x35800021, and reads from address 0. Both times it was the first start after a new build, where loading takes minutes because Apple's shader cache is empty. `timeline_scene.c` sends a missing scene the way that the game has for timelines without one, and logs it (`[timeline]`). It hasn't happened again since, so the log line hasn't been seen in a real case yet.
- **The console's crash while loading Act 3 is another one:** logs 198, 200, 201, 203 and 204 (with the fix for the timelines from 201 on, and without its log line). Each time 4 to 18 pictures after a frame of 158 ms, in the same series of long frames in which the city's people arrive. 197, 199 and 202 went through with the same settings. **It isn't the depth pass:** 204 crashed without it. All eight had `BG3_UNSEEN_ALWAYS=1` together with `BG3_UNSEEN_SUN=1`, so things hidden from the sun were left out of its shadow maps already while the world was loading; no run before had that. That was suspected as the cause, too, but log 208 crashed without it: see the entry on the full heap at the end.
- 2026-12-27, 02:06: the Mac restarted, and the work folder in `/private/tmp` was gone. Everything not committed was brought back from the session's record; the work folder is `~/.local/share/bg3-nx2/work` now.
- **The Mac's own pauses:** a program without a window sometimes gets 200 ms where it asks for 10 (measured with a program that does nothing else; asking macOS for no delays didn't help). With the port's limit of 60 frames that made 6 to 8 frames per second of 70. Runs on the Mac now have `BG3_FPS_CAP=240`, which never waits. Times from earlier Mac runs with a large `pace` in `[vk] PERF` mean nothing.
- **A render size that follows the load** (Zak, 2026-12-26: 360p at least, more where there is room, more when docked; not chosen area by area). Being built: `render_size.c` changes FSR 2's mode through the game's own function, as its options menu does, and `chip_time.c` measures how long the
  graphics chip works on each frame.
- **What the crashes while loading Act 3 have in common is a full heap** (logs 205 to 208). Nearly all memory is one region of our own; the console's allocator
  only has the rest, 768 MiB, and in Act 3 35 to 63 MiB of that are left. In 200, 201, 203 and 204 it ran full shortly before the end. Log 208 is the test for it:
  `BG3_HEAP_LEFT_MB=640` and without `BG3_UNSEEN_ALWAYS`, so the thread that works out boxes had little to do. It crashed as well, after more than 2000 requests
  that the heap had no room for. So the boxes only helped to fill it. A full heap doesn't always end in a crash: 193, 197 and 199 went through with 32 to 128 such
  requests, and 198 crashed without a line about it. 206 and 207, with the usual settings, loaded.
- **Some requests went past our wrapper.** When the heap is full, `big_malloc.c` takes small requests from the region. But the C library's own (`_malloc_r` and so on: opened
  files, `strdup`, `asprintf`, `posix_memalign`, printing decimals) didn't come through there and got nothing; printing decimals ends the program then. Now they come through
  the wrapper, too. Log 210, with the heap made too small as in 208: this helped four times, always for decimals (`_Balloc`), and the run got much further. That this is what ended
  the older runs isn't shown. The allocator itself stands being full with one thread (on the Mac, 6 million steps, 2.7 million refused, no block damaged); not tested with several.
- **210 crashed all the same, for want of memory:** each small request from the region takes a whole step of 64 KiB, and after about 18,000 of them nothing was left. So
  640 MiB for the heap is simply too little, and such a run can't show whether the crash is gone. Logs 212 to 216 have the settings that crashed 200, 201 and 203 instead.
- **Requests from 128 KiB up now go to the region** (`BG3_BIG_LEAST`, was 1 MiB). Log 209, with `BG3_UNSEEN_ALWAYS` as in the runs that crashed: 158 MiB and more stay free in the
  console's heap instead of 35 to 90, and it loaded. One run; it doesn't prove that the crash is gone.
- The three loads on the Mac with freed memory overwritten say nothing about the skipping: `BG3_UNSEEN` isn't a default there, so it was off. Two loads with it on went through as well.
- Looked into on the way, and not the cause: when a pass of the sun ends, the vertex buffer that the game had bound is bound again, and that could be one from an earlier
  recording. What is remembered is now forgotten when a recording begins, and the log counts how often it would have mattered: never in two loads on the Mac, two to four times per run on the console, and once the older buffer was gone already (log 217).
- **Logs 212 to 216: five loads of Act 3 with the settings that had crashed, none crashed** (before: 5 of 9 did). The console's heap never ran full, at least 148 MiB of it stayed free, and
  no request of the C library needed the region. If the crash still came as often as before, five good loads in a row would happen about once in 60 times. Which request ended the older
  runs was never seen.
- **The depth pass with less in it, on the console** (`BG3_NO_ZPRE=3`, handheld clocks, 360p, turns of 3 s, the graphics chip's own time): Act 3 0.46 ± 0.05 ms less standing and
  1.33 ± 0.43 walking (log 212; whole frames 0.03 ± 0.17 and 1.66 ± 0.53), Nautiloid 1.22 ± 0.04 and 0.65 ± 0.15 (log 217; whole frames the same). In Act 3 many of the triangles have holes of
  other kinds and stay. Nine pictures of the Nautiloid looked at, nothing wrong. **On by default on the console now.**
- **Logs 220 and 221: held at 30, handheld clocks, all defaults, 120 s standing and 3 min walking.** Act 3: 15 to 20% of the frames over 35 ms by the game's own count (193: 15 to 23%), 5.2% of the last 5400
  pictures shown late. No slow frame waited for the graphics chip. (218 and 219 don't count: a wrong call of the script, the character never walked.)
- **Many of the longest frames are the thread that draws standing still in `vkQueueSubmit`**, which the finding of log 117 missed because it only looked at waits for fences. Of the 196 frames
  over 45 ms while walking in log 220 it stood there for more than 15 ms in 84, for 39 ms in the middle and 66 at the most; in 221 (Nautiloid) in 129 of 135. Without that time the frames would take 28 ms
  in the middle. In 76 of the 84 it went on within 1 ms of the end of a loading thread's wait for its upload. 66 ms are two pictures at 30: calculated, the upload stands behind two finished
  pictures that wait to be shown, and the driver lets no other thread have a turn while one waits (`vk_wait.c`). In log 212, the same place without the cap, it never happened.
- `BG3_ASK_FENCES=1` (`vk_wait.c`) is made for this but had only been compared without the cap, where there is nothing to gain in Act 3. Logs 222 and 223 compare it held at 30.
- **Logs 222 and 223, the two ways to wait in turns of 3 s** (56 turns each side). Act 3: 1.06% of the frames over 45 ms with it and 2.54% without; walking 1.8 and 4.5%. Runs that compared
  nothing with nothing gave 1.53 and 2.23 (220), 1.32 and 1.65 (193), 1.98 and 2.15 (191), so one run isn't proof; it is being repeated (224, 225). Frames over 35 ms: 15.5 and 17.7%, within chance.
  Nautiloid: an even 33.3 ms on both sides, hardly a frame over 35. **So there the standing still in `vkQueueSubmit` is mostly harmless:** the game is ahead of the screen and has to wait somewhere.
  The frames "over 45 ms" that the log writes out count from one hand-over of a picture to the next, not what is seen. Since log 224 they tell the side of the comparison, and `[shown]` counts by side.
- **Logs 224 and 225, the same again:** walking, 3.0 and 3.9% of the frames over 45 ms (224), 1.5 and 3.3% (225). With 222 that is 2.1% with it and 3.9% without, over 35 ms 26.2 and 30.8%. All three
  runs agree about the frames over 45 ms, so `BG3_ASK_FENCES=1` is **on by default on the console**. **What is seen on the screen hasn't been shown to get better:** pictures that stayed for more than
  39 ms were 6.8 and 6.3% in 224, 3.5 and 5.1% in 225. The drawing thread still stood still for more than 15 ms in 57 slow frames with it (109 without), 21 to 23 ms in the middle instead of 36 to 40.
  **Corrected 2026-12-27:** the walk favours one side (see logs 232 and 233 below). Less what runs with nothing compared show, 1.7 ± 0.3 points fewer frames over 45 ms remain, and nothing over 35 ms (0.5 ± 2.9). The default stays.
- What is left in Act 3 is mostly computing: walking, a frame takes 34.0 to 34.5 ms on average, more than the 33.3 there are, and in the slow frames without a stall GameThread computes for 41 ms instead
  of the usual 26 (log 220). Log 226 takes samples of it (`BG3_PROFILE`), held at 30.
- **Log 226, samples of 7,848 usual frames (32.8 ms) and 771 slow ones without a stall (41.7 ms):** GameThread computes 24.3 ms in the game's code instead of 18.2, ServerWorker 32.0 instead of
  22.1, the `WT/Low` threads 13.8 instead of 5.6. **No single thing makes the main thread slow:** no system runs for more than 6 ms at a stretch, and nearly everything takes about a third longer. The
  largest single parts are `143736e70` (`ecl::CharacterManager`), 1.9 ms instead of 1.0, and PhysX's ray casts, 0.8 instead of 0.3.
- **The profile tool had counted left-over return addresses** (`tools/profile.py`). Two functions looked as if they held GameThread for 9 to 24 ms at a time; they weren't running at all. Now a call must
  fit the function inside it. That loses some real callers too, so numbers "with all that it calls" are lower bounds now, and those written down before are upper bounds: `1428ac670` in log 139
  has 3.6% of the samples instead of 4.6. What functions take by themselves was right.
- Suspected: loading slows down everything else. In logs 220 to 226 a thread that surely loads (`WT/Low`, `TextureStreamer`, our own that sort models) is among the four busiest in 120 of 470 slow frames without a stall, and in 6 of 72 usual ones. To be tried: hold
  the loading threads back in turns.
- **Logs 227 and 228: the threads that load share one core in every other turn of 3 s** (`BG3_LOAD_CORES=1`, `loading:3`). Walking 0.36 ± 0.42 and 0.42 ± 0.28 ms less, frames over 35 ms 33.6
  instead of 34.7%, over 45 ms 3.5 instead of 4.1%. **So loading isn't what makes the frames slow**; it happens where there is more to do anyway. Stays off. (All of the work is still done, some of
  it perhaps in the other side's turns, so it isn't an exact upper limit.)
- In the slow frames of log 226 GameThread also waits 7.8 ms for other threads (`svcWaitForAddress`), with no time left over from the cap. Log 229 should have recorded whole frames job by job
  (`BG3_TURNS=2`) but holds nothing: `BG3_RENDER_SIZE` changes one of the places (`1436682f0`). The log names the place now. Log 230 does it at a fixed 360p, every 20th frame (`BG3_TURNS=3`).
- **Log 230: whole frames job by job, held at 30, handheld clocks, fixed 360p** (250 walking frames, one in 20). From the end of one drawing section to the next 33.6 ms in the middle half and 40.8 in
  the slowest quarter. **The two parts follow each other:** the update 19.4 and 24.8 ms (in the faster frames with some waiting for the cap in it), the drawing section 14.2 and 16.0, in which GameThread stands still and helps with
  jobs for 8 to 9 ms. So 5.3 of the 7.2 ms more are in the update.
- In the drawing section the longest way is still visibility (`1424e8540`, 3.5 to 4.6 ms), `142608e70`, then the recording job `142884800` (4.1 and 5.5 ms), the later one of the two long recordings in 177 of 177
  frames. Played again with these split: 0.8 ms less at most. In 49 of 250 frames the drawing begins more than 4 ms late, mostly in frames with a short update; beginning after 1.5 ms every time would
  bring only 8 of the 84 frames over 35 ms under 33.3.
- **How much is missing:** of those 84 frames, 26 would fit into 33.3 ms if each were 3 ms shorter, 44 with 5 ms and 63 with 8 (calculated). Only having update and drawing at the same time, or a
  much cheaper update, is of that size.
- **Log 231: the update's systems, held at 30, handheld clocks, fixed 360p** (`BG3_SYSTEMS=1`; 11 reports standing, 9 walking, about 300 frames each). GameThread's part 15.0 ms standing and 19.6 walking, of it the update 13.3
  and 17.4. The longest way without waiting for a thread is 12.2 and 15.7 ms, so more threads alone can't help. On that way while walking, and how much more than standing: `CharacterManager` 2.07 (+0.71), the interface
  (`14240e980`) 1.40 (+0.34), the clothes' solver 1.00 (+0.49), `VisualStreamSystem` 0.87 (+0.05), `TransformSystem` 0.78 (+0.20), `TimelineSystem` 0.72 (0), crowds 0.48 (+0.14), `SurfaceManager` 0.43 (+0.12),
  the controller's `PhysicsSystem` 0.28 (+0.28); 265 others 3.9 together. The changes made at the end 1.32 (+0.67). No single step is several ms.
- **Idea: leave out work only in frames that are late already.** Calculated from the 250 walking frames of log 230: with 3 ms less in late frames only, 46 instead of 84 would be over 35 ms, with 2 ms 51, with 1.5 ms 57.
  Open: which systems can miss a frame without losing news that is there for one frame only.
- **Logs 232 and 233: three systems left out in late frames** (`BG3_LATE_SYSTEMS=35`, `late:3`): walking 28.7 instead of 32.6% of the frames over 35 ms. **That is no gain**, as the next point says. In about 80 to 90% of the late frames
  the systems had no news and could be left out.
- **The walk favours one side of a comparison.** Runs 220, 226, 229, 230 and 231 compared nothing, and still "on" had fewer frames over 35 ms while walking in all of them but 226: 27.2 against 32.5% together, −0.35 ms on average.
  The test walks the same way at the same times in every run and the turns change at the same times, so the same places always meet the same side. The same turn in two runs is alike slow (correlation 0.56, middle of 66
  pairs of runs, `bias.py`). Repeating such a run therefore confirms the bias as well. Less that: `late` −0.15 ± 0.19 ms and +1.5 ± 3.3 points over 35 ms; loading on one core +0.03 ± 0.19 ms (still nothing).
  Comparisons "by chance" (`/`) always draw the same sides, too, so a repeated run isn't a second opinion there either. Standing figures aren't affected.
- `BG3_AB_SWAP=1` makes every turn the other one. **From now on a walking figure counts only from as many runs with it as without.** Logs 234 and 235 are the other half of 232 and 233.
- **Logs 234 and 235, the sides swapped: leaving out work in late frames gains nothing.** With all four runs (about 9,500 frames a side, walking) −0.08 ± 0.18 ms; over 35 ms 30.2 and 32.6%, over 45 ms 4.3 and 3.8%. The ± come from two
  runs each way and are rough. `BG3_LATE_SYSTEMS` stays off. The walk itself makes 0.35 ms of difference between the sides.
- **Logs 236 to 238: `BG3_ASK_FENCES` with the sides swapped.** With 222, 224 and 225, six runs, about 14,260 walking frames a side: over 45 ms 2.71 instead of 3.77% (−1.05 ± 0.43 points, better in five of six), over 35 ms 29.5 and 30.2%,
  mean −0.08 ± 0.17 ms. So a small gain in the longest frames, less than the 1.7 points calculated above. The default stays.
- **"Frames over 35 ms" overstates what is seen.** With a picture in reserve (`BG3_BUFFER=1`) many of those frames only wait for the screen's rhythm. What counts is how many pictures stay on the screen
  longer than one beat (`BG3_SHOWN_LOG=1`, lines `[shown]`): in Act 3, walking, handheld clocks, about 5% (3.0 to 7.9 in nine runs) where 31% of the frames are over 35 ms.
- **Logs 242, 243, 245: the next update during the drawing** (`BG3_OVERLAP=11`, `overlap:3`, 243 with the sides swapped): −0.58 ± 0.10 ms walking, 6.5 points fewer frames over 35 ms, late pictures 1.2 instead of 3.8%
  (242) and 3.3 instead of 5.8% (243). **The game crashed in 242 and 245.** What the likely cause was is in `docs/overlap.md`, "The crash".
- **Logs 244 and 246: the end battle** (The High Hall Courtyard, handheld clocks). Standing 30.0 fps, even. While the others take their turns, without the overlap (244) 35.6 ms on average, 12.2% late pictures, the worst
  stretches about 22 fps; long frames are mostly GameThread at work for 40 to 60 ms. With `overlap:3` (246, one run, ended regularly) 34.2 instead of 35.2 ms and 6.1 instead of 12.7% late pictures. On/off of nothing
  differs by about 0.7 ms in a battle, so the average needs more runs.
- **Logs 247, 248, 250: `BG3_OVERLAP=9`** (Act 3, walking, 248 with the sides swapped, all ended regularly): late pictures 2.8 instead of 5.1%, 4.9 and 4.9, 3.4 instead of 6.7%.
- **Log 249: `11` once more**, with the program of 242 to 246: late pictures 1.8 instead of 7.1%, ended regularly. So `11` crashed in two of four walks, and `9` in none of three.
- **Log 251: the systems' times in the end battle** (`BG3_SYSTEMS=1`, handheld clocks, fixed 360p, no overlap, ended regularly). GameThread's part takes 16.8 ms standing (13 reports, all alike) and about 18 in the turns
  (16.1 to 22.2), against 19 walking in Act 3 (log 231). **So on average a battle costs the update no more than a walk.** What makes it slow are single long frames, which these averages of 300 frames hide.
- **The long frames of battles** (logs 244, 246, 251, lines `LONG`, from 45% of the run on): 460 to 634, half of them over 50 ms, 9 to 14 over 100. GameThread was at work for three quarters of the frame or more in 65 and 70% of
  them without the overlap (244, 251) and 51% in 246; walking (247) in 35%. About 70% come within three frames of the one before (walking 23%). So GameThread gets long pieces of work there. Which, a run with samples
  is to show (log 256).
- **The end battle played on the Mac** with `BG3_OVERLAP=11` always on and the groups cleared: eight minutes of ending turns and seven minutes with turns of our own (a healing spell with the choice of its slot, a shot that
  missed, targets, the wheels of actions). No crash; effects, numbers, slots and the battle's log were right in the pictures looked at.
- **Every jump of the camera costs a few slow frames.** Jumping 14 times between the same two targets, nearly every jump brought frames of 40 to 66 ms on the Mac, where 14 to 15 are usual, and it didn't get less. So it isn't
  something that has to be loaded only once. In battles the camera jumps with the turns, which would fit the long frames that come together there (suspected; the Mac's samples `jump1` and log 256 are to show it).
- **What that is on the Mac: one system.** `BG3_SYSTEMS_SLOW=25` during 60 jumps (`jump2`, 140 slow frames, 46 ms of GameThread's part each): `ls::InstancingSystem` (`1422058f0`) takes 39 ms of them and is the largest piece
  in 99%, on another thread, while GameThread has nothing to do. It hardly runs code of the game in that time, so it waits in something it calls; what isn't known. **On the console it can't be the main cause:** in log 251 it
  adds up to about 0.9 s in the whole battle (counted from the reports in which it is large enough to be named), and the long frames lose something like 8 s. Whether it makes the few very long ones, log 260 is to tell.
- **Logs 252 to 254** (Act 3, `BG3_OVERLAP=11` with the groups cleared, 253 swapped): all three ended regularly. 0.21 ± 0.13 ms less per frame, late pictures 2.5% on average instead of 4.4. See `docs/overlap.md`.
- **Log 255** (end battle, `BG3_OVERLAP=11` with the groups cleared): ended regularly, but slower with it: late pictures 17.8% instead of 15.4%, 36.7 ms per picture instead of 36.1 (one run). GameThread waits 4.3 ms each time for the
  physics and the scripts there, at most 20; in frames over 35 ms it gets on only 20 to 26 ms after the signal, though what is seen is known after 10 to 13. So `11` doesn't become the default.
- **Why the physics takes so long:** its job (`14248fd80`) divides the time that has passed into steps of 1/60 s, at most three, and does the whole work for each: two at 30 frames per second, three after a frame of 50 ms.
  `BG3_PHYSICS_STEP=2` makes one step of two. Logs 261 to 264 compare it, in the battle and in Act 3. What the battle's bodies cost on the console, log 256 is to tell.
- **Log 256** (end battle with samples, no overlap; 9679 usual frames, 2547 long ones with the processor at work): the physics engine alone, without the questions put to it (rays), takes 6.6 samples (about ms) per usual frame over all threads and
  12.6 per long one. Walking in Act 3 (log 226) it was 0.9 and 1.9. No other part grows as much from usual to long frames. GameThread itself has 6.2 more in long ones, of which 3.2 are outside the update: it waits for groups and does their
  jobs, 1.5 of it the physics'. The sound grows by 4.6, as when walking (3.9), on its own thread.
- **Logs 257 and 258** (Act 3, `BG3_OVERLAP=27`, helping in turns, 258 swapped): regular ends, no gain to speak of: 0.08 ms less on average, late pictures 7.0 instead of 7.8% and 3.5 instead of 2.4. Nothing for a default.
- **The early start makes a rope whip across the picture** (goblin camp, save copy `QuickSave_35`, Mac, 30 fps): `BG3_OVERLAP=27` 8 of 150 pictures, with the longer physics step 17, the longer step alone 0, neither 0. The next update moves the rope while
  this frame is still being drawn. Seen in version 27; 11 shares the cause as far as known and hasn't been looked at there. So the early start stays off, whatever it gains (log 259, version 27 in turns, not swapped: late pictures 2.4 instead of 5.5%).
- **Log 260** (end battle, each update over 30 ms): 87 of them. In 50 `ls::InstancingSystem` takes 6 to 40 ms (jumps of the camera), in 20 `ecl::GameAnalyticsSystem` 5 to 28 ms (somebody goes down; a record for statistics). These are the peaks; most
  late pictures (18%) have shorter updates.
- **Logs 261 and 262** (end battle, handheld clocks, 30 fps, `BG3_PHYSICS_STEP=2` in turns of 3 s, 262 with the sides swapped): regular ends. Mean per picture 34.21 instead of 36.38 ms and 35.47 instead of 37.70; late pictures 4.7 instead of 15.5% and
  11.1 instead of 23.6%. The most any single change has given in the battle. One physics job per drawn frame in all reports but the first of each run, which covers the loading. Default from the next program on, with `BG3_NO_RECORDS=1`; the battle with
  both and nothing in turns is log 265, the slow updates by system log 266.
- **The Mac game may seem to hang at its start** (79 to 90 lines in the log, `vkCreatePipelineCache`): macOS has dropped its compiled shaders and MoltenVK compiles all in `pipelines-0.bin` again, one after the other. It isn't stuck; let one start run through.
- **Logs 263 and 264** (Act 3, walking, `BG3_PHYSICS_STEP=2` in turns, 264 swapped): regular ends, no difference: 33.96 instead of 34.28 ms, and swapped 34.54 instead of 34.20; late pictures 3.7 instead of 5.7% and 7.1 instead of 5.3%. What differs is
  the way walked in the turns, not the step. There is little physics when walking (log 226), so nothing is lost either; the default stays for the battles.
- **Why the camera's jumps cost slow frames: uploads that are waited for** (Mac, `BG3_WAITS=in:1422058f0`, 60 jumps, `jump4`). `ls::InstancingSystem` puts repeated things (grass, stones, fences) together in groups as the camera gets near them. For
  each group it fills a buffer on the graphics chip, submits that alone (`142dbc1c0`) and waits: mostly for the lock on submitting, which the thread that draws or a loading thread holds, and for the chip. It computes next to nothing. The game has
  another way for the same uploads, in a list that goes ahead of the next picture, and one of its threads always uses it. `BG3_UPLOADS_ALONG=1` (`uploads_along.c`) sets that for this system. The same 60 jumps (`jump5`): 11 updates over 12 ms instead
  of 341, none of them with this system in it instead of 220. Off by default until the console has shown it: logs 267 and 268 (in turns, and swapped), 269 (slow updates by system, to be compared with 266).
- **The jumps filmed picture by picture** (Mac, `BG3_UPLOADS_ALONG=1`, eight jumps, `film` in the pad file with `BG3_FILM_MS=1`): nothing is missing in the pictures looked at right after a jump, and no picture differs more from the one before than the
  glide of the camera explains. 28 uploads went along with the picture in that time.
- **Log 265** (end battle, handheld clocks, 30 fps, everything as by default, so with the longer physics step and without the record for statistics): regular end. 34.7 ms per picture (28.8 per second), 7.4% of the pictures late, 0.85% very late. Before
  the longer step it was 36.4 to 37.7 ms and 15.5 to 23.6%. So the hardest battle of the game is about one frame per second below 30 on average; what is left to do there are the late pictures.
- **An early fight** (Mac, a copy of a save in the Hollow, level 2, all of the console's defaults, held at 30): started by attacking somebody. The guard's dialogue, the order of turns, an attack that hits, the change between party members and others joining in
  work. No crash in eight minutes, 8 updates over 20 ms. Few turns were played, so a longer fight with the enemies' turns is still to come.
- **Log 266** (as 265, with a line per update over 30 ms): 34.7 ms per picture, 7.3% late, the same as 265. 105 slow updates, 87 in log 260. `ecl::GameAnalyticsSystem` is in none of them any more (20 in 260), so `BG3_NO_RECORDS` does what it should.
  `ls::InstancingSystem` is in 87% and the largest piece in 81%, with 13.3 ms per slow update, so it makes most of the peaks that are left, and `BG3_UPLOADS_ALONG` is aimed at it. The log has no regular end because a tutorial window took the test script's presses for quitting; the game drew at
  30 fps until it was closed from the home screen.
- **The early fight, longer** (Mac, the Hollow, all of the console's defaults and `BG3_UPLOADS_ALONG=1`, 13 rounds): the enemies' turns, damage, conditions, somebody nearly dying, others joining in; no crash, one update over 20 ms. That one took 177 ms in
  `ecl::attack_range::EffectsSystem` (`1421eafa0`), once, just after the fight began. It isn't in the console's logs 260 and 266 (end battle); what it does there is open.
- **Log 267** (end battle, `BG3_UPLOADS_ALONG=1` in turns of 3 s): regular end, **no gain**: late pictures 6.9% with it and 6.4% without, very late 1.08 and 0.40%, 34.7 and 34.5 ms per picture. One run, sides not swapped yet (268). Whether the system waits for these
  uploads on the console at all, as it does on the Mac, log 269 is to tell.
- **Log 268** (as 267, sides swapped): regular end, again **no gain**: late pictures 7.8% on both sides, very late 0.64% with `BG3_UPLOADS_ALONG=1` and 0.42% without, 34.9 and 34.7 ms per picture. So it stays off, although it removes the peaks on the Mac. In log 266
  the system takes 12 ms in the middle and 54 at most in 91 of the 105 slow updates, 1.4 s in the whole battle; log 269 shows what it waits for there, if it waits.
- **The early fight with resting figures** (`BG3_PEOPLE_RATE=40:6`, `BG3_PEOPLE_CAST=300`, the Hollow). Mac, 17 minutes: the attack, the guard's dialogue, 18 rounds and more, a spell (Arms of Hadar: its ring, the saving throws, damage, slot and action used up), death saves, others joining in; no crash.
  **Console (log 349, program 344, handheld clocks, held at 30): the same up to the fight, then 16 rounds. 14 late pictures in 530 s, 0.1%.** The end of the log isn't regular: the script that quits had landed on "Load Game" and closed the game from the home screen; the game itself ran at 30.
- **A street fight in Act 3** (Mac, all of the console's defaults and `BG3_UPLOADS_ALONG=1`, held at 30, 17 rounds): Spike Growth on a guard, the arrest and its dialogue, the fight, reactions, the party beaten and put into Heapside Prison, which is another part of the level.
  No crash. The thorns lie where the target had run to, not where it was aimed at; nothing is missing. So battles now have been tried at the beginning, in Act 3's streets and in the last battle.
- **The street fight on the console** (log 350, program 344, handheld clocks, held at 30): Spike Growth on a guard, damage, the arrest's dialogue, 10 rounds, the party beaten and put into Heapside Prison. Regular end, no crash, 52 late pictures in about 540 s, 0.3%.
  **But the picture stood still five times for 117 to 300 ms**, each time while a step of the server took 150 to 330 ms (GameThread itself 15 to 30), and once for 350 ms when the wheel was first opened: 66 pipelines were built, 264 ms.
  In all five of the first kind **one worker computes 230 to 330 ms without a break** (`WT/High/WT_0`, once `WT_2`), so it is one long job, probably of the opponents' decisions (suspected; log 356 shows that it is the interface). `BG3_PROFILE_LONG=100:frame` keeps the stacks of every frame longer than 100 ms, whatever caused it
  (no `BG3_SYSTEMS` needed); a run with it is to name the job. The same on the Mac in the Hollow (16 rounds, frames over 70 ms) kept 14 frames and shows no such job.
- **Act 3 runs out of memory (log 351, program 344, all defaults): the game closed after about ten minutes, some six of them walking about at random.** Free memory for the game's own pieces was between 102 and 202 MiB all the time, with the graphics memory at 2118. Then a new part of the
  city was loaded, which took 222 MiB in 15 s, and `Allocation failed. Out of Memory.` followed. Earlier walks in Act 3 lasted three minutes at a time in the same streets, so none of them showed this (least room 104 to 204 MiB in logs 92, 343, 346, 350). The end battle has over 2 GB to spare.
- **Log 352** (Act 3, `BG3_DRIVER_SHADERS=1`: the game gets no pipeline cache from us, the driver reads shaders from its own store): regular end. **Least room for the game's pieces 276 MiB instead of 104 to 182, outside the blocks 500 instead of 140 to 174,** much more than the 122 MiB of our file. Loading takes the same time.
  Late pictures 2.7% against 2.0 and 2.2 (logs 343, 346, one walk): the driver's store is full (256 MiB, shared with other programs), so what isn't in it is built again each time, 10 to 50 ms while walking. Logs 353 and 354 try a store of our own, empty and filled.
- **Logs 353 and 354** (as 352, with `MESA_SHADER_CACHE_DIR=sdmc:/bg3-nx2/shaders`): the first start builds everything anew (1504 pipelines in long frames while playing, 313 ms at most). With the store filled (13,631 entries, 55 MiB) **late pictures are 2.2%, as before**; building shaders took 248 ms in long frames after loading
  (2 with our cache in memory, 219 in log 352), 92 in the worst. No regular end, both times because the script that quits didn't recognise "Quit Game" (repaired); the game ran at 30.
- **The memory saved lies outside the region the game's pieces come from:** 476 MiB least there in log 354, but only 150 in the region, hardly more than before. So the region has to grow: `BG3_HEAP_LEFT_MB=448` instead of 768 (log 355, 40 minutes of walking about).
- **`BG3_STAGING_MB=24`** (`tweaks.c`): the first block for uploads, 88 MiB, is a number in the game's program, and the game adds blocks when nothing fits. On the Mac in Act 3 64 MiB less, no further large block. Loading doesn't take longer: 79 and 80 s with 24 MiB, 114 and 81 with 88 (Mac, in turns).
- **Log 355** (Act 3, 40 minutes of walking about at random, the four settings `BG3_DRIVER_SHADERS=1`, `MESA_SHADER_CACHE_DIR`, `BG3_STAGING_MB=24`, `BG3_HEAP_LEFT_MB=448`): **it lasted, with a regular end and nothing refused to the game.** They are defaults now. But it is tight: room for the
  game's pieces falls from 574 to 110 to 230 MiB, 24 at the least. This isn't a leak: from 420 to 1260 s the pieces take 4732 to 4878 MiB, then a new part of the city adds 350 MiB within two minutes (782 MiB read in 15 s), and from there to the end they stay between 5118 and 5262.
  At about the same time the cache for archives shrinks from 160 to 32 MiB by itself. So a part of the city that is larger still could be too much; more has to be saved.
- **Log 356** (street fight in Act 3, the same four settings, stacks of all frames over 100 ms, about 14 rounds of a script, regular end): 62 late pictures. **The freezes are the game's interface, not the opponents' decisions; that suspicion under log 350 was wrong.** The long job builds elements, applies
  templates and measures (`Noesis::DependencyObject::Init`, `ApplyTemplate`, `Measure`), 90 to 300 ms on one thread, on which the frame waits. It comes about every 930 frames, which is one round of the script, and the script opens the wheel of actions once per round; when the wheel was opened by hand the
  counter showed 212 ms as well. So the picture stands still **when the wheel of actions opens**, everywhere and not only in battles, because the game makes it anew each time. No function stands out: the largest takes 6% by itself. Not solved.
  A save takes one frame of 1.6 s. (The script that quits ran beside the one that plays and hit "Quick Save"; the save is removed, and the script now refuses to.)
- **What of the wheel reaches the screen (logs 350, 356, 358).** Standing in Act 3, held at 30, each opening is a frame of 96 to 133 ms (358: ten, median 102), but the picture in reserve covers it: 1 late picture of 2300, and the display's times stay at 33.3 ms through the openings. In the street fight it doesn't: 25 and 21 openings, 26 and 22 late pictures with them, up to 350 and 466 ms.
  That is a fifth of all late ones there (114 and 124), among them most of the longest. Preparing the page with the game's own `PreloadState` doesn't help (log 359: median 101 ms). The other long ones: a save (1.5 s), and a few of 130 to 200 ms on GameThread, the server or the main thread, not looked into.
- **Log 357, Act 3 for 25 minutes with `BG3_SLIM_TEXTURES=1024`** (program 357, the presses of log 355): regular end, no error, pictures right. 186 MiB of room at the least; at the same times mostly about 200 MiB more than in 355 (796 against 574 after 4 minutes, 438 against 230 after 22), and the archives' cache never had to shrink. By the list of such textures 223 to 383 MiB were left out (calculated).
  **Its late pictures can't be compared with 355** (13.2 against 5.0% over the same time): the presses are the same, the ways aren't. In 355 the player was caught in one small room for most of it, in 357 they walked through the city. So the memory isn't a strict comparison either, though 357 saw more places. Speed is measured with the fixed walk of `ab_run.sh`, with, without, with, without: logs 360 to 363.
- **Logs 360 to 363, Act 3, 25 rounds of the fixed walk, with (360, 362) and without (361, 363) smaller textures:** late pictures 3.3 and 2.6% with, 3.2 and 3.3% without, over the first 445 s of each. Least room 946 and 782 MiB with, 632 and 544 without: 276 more on average. All four ended regularly. So it costs nothing that can be measured, and is a default now.
- **Logs 364 and 365, started from the launcher.** 364: Act 3 by an entry of the start list, 10 rounds of the fixed walk: regular end, 842 MiB of room at the least, 2.6% late pictures over the first 325 s (360: 2.8, 361: 3.1). The launcher leaves nothing behind that the game misses. The entry's own `BG3_RENDER_SIZE` came after the launcher's 480p, so this run was not at 480p.
  365: "Play" without the list, as a player has it, 480p chosen in the launcher: main menu, "Continue", the Nautiloid's first rooms, regular end. Drawn at 853x480, held at 30 (33.3 ms on average in the last reports), no frame counter. Docked, normal docked clocks: it says nothing about handheld mode.
- **Logs 366 to 369, the scenes and the end battle with the new defaults** (memory settings, large textures without their finest level). The crash up to the choice on the beach (366), Lae'zel's scene (367) and the helm (368) play. End battle (369): 1.1% late pictures over the same 716 s, as many as log 342 before; 2688 MiB of room at the least. 366 and 367 were closed from the home screen, as planned, so their logs have no regular end.
- **Log 269** (as 266, with `BG3_UPLOADS_ALONG=1` all the time): regular end. **Updates over 30 ms: 10 instead of 105, with `ls::InstancingSystem` 0 instead of 91** (log 260: 87 and 50). So the cause found on the Mac holds on the console too, and the note on 268 above is wrong in
  suggesting it might not. But the pictures don't come more evenly: 8.0% late instead of 7.3%, 34.7 ms both times. Long updates of the game are therefore not what makes most pictures late in this battle. (`[waits] in:1422058f0` gives impossible times in this run and isn't used.)
- **What makes pictures late in the end battle** (logs 265, 266, 269, 64,900 pictures): 48 to 52% of the late ones come in groups of five or more. In these the long frames mostly wait for the graphics chip's fences, then come frames
  with GameThread over 33 ms. By the chip's time per frame, over 300 frames: under 24 ms 1.6 to 1.8% late, over 30 ms 22 to 26%. Of 314 sampled frames of the logs 265 to 269 60 took the chip more than 30 ms, at 640x360. From the lightest to the heaviest quarter the main picture's pass
  grows by 3.2 ms, the shadow maps by 1.9, the depth pass by 1.2.
- **`BG3_UNSEEN` was off in many of these stretches:** where it ran it left out up to 29% of the picture's known triangles, but at 27 to 30 ms chip time boxes were tested in 17 of 34 reports only. `worth_it` wants 92% of the frame's time or 12 ms to spare on the busiest thread; in a battle neither is given.
  Logs 270 and 271 (running) compare it always on with off, sides swapped.
- **Logs 270 and 271** (end battle, `BG3_AB=unseen:3`, always on against off, second with swapped sides): both ended regularly. The chip's time 0.1 to 0.2 ms less, late pictures 7.6 and 5.5% with it, 9.1 and 6.5% without; the runs themselves differ by more (8.4 and 6.0%). Frames over 35 ms rather more with it.
  **No change to `worth_it`.** In turns of 3 s a part of the things isn't known yet each time (31 to 77% in the lines looked at), so a run with it on throughout could gain a little more.
- **Correction to "what makes pictures late" above:** "fences" in the lines of long frames adds up the waiting of all threads, those that load as well. Of 2206 long frames (over 45 ms; logs 265, 266, 269 to 271, after loading) 1348 have more than 5 ms of it, but in these GameThread itself was busy for
  44.5 ms in the middle, over 30 ms in 96%; images were made in 59%. In the others 38.1 ms and 86%. So GameThread is at the limit in nearly all of them, and that the late share rises with the chip's time shows no cause: heavier views cost both.
- **Logs 272 and 273** (end battle, all defaults, whole frames job by job, and samples): both ended regularly; late pictures 7.1%, with samples 11.3% (sampling costs time itself). Of 250 whole frames the slowest quarter takes 11.2 ms more than the middle half, 44.7 instead of 33.6 ms:
  **10.4 of it in the update, 0.7 in the drawing section.** Samples of 1475 slow frames against 11126 usual ones: GameThread computes roughly 31 instead of 22.5 ms and waits 2 ms longer (calculated from the shares). In the game's code it has 6.6 samples per frame more: 3.75 in the update,
  1.9 in the drawing, 0.9 before both; no system has more than about 0.5 of it, 170 grow by less than 0.1. Over all threads PhysX has 8.1 instead of 4.3, clothes 3.2 instead of 1.4, the threads that load (`WT/Low`) 9.8 instead of 3.1. **So there is no single cause, as when walking (log 226).**
- **Not a second update per frame:** `tools/profile.py --slow` shows the update (`142d1b9e0`) inside the queue `142af96a0`, more often in slow frames. That is a left-over return address in the update's own frame: the queue runs just before it at the same place of the stack. Of 101,326 samples of
  GameThread none has the return address behind the queue's call (`142d1b648`) together with the update; 11 are in the queue at all. The figures of `142af96a0` in that tool mean nothing.
- **Heavy stretches of the end battle against light ones** (logs 266 and 269, the third of the 300-frame reports with the most late pictures, 12 and 16%, against that with the fewest, 0.0 and 0.1%): GameThread's part 1.0 to 1.2 ms longer, nearly all of it the update. **The largest part of that, 0.65 and 0.73 ms, is
  waiting for the clothes' solver** (`1424830b0`): 2.2 to 2.6 ms per frame there, 1.9 and 2.2 on average over the battle, nearly all waiting. The next largest is `SoundOcclusionSystem` with 0.1. The graphics chip takes 0.9 and 2.9 ms longer.
  Logs 274 (`BG3_CLOTH_RATE=0:30`, upper bound) and 275 (`0:2,8:4,15:10`) follow.
- **More pictures in reserve wouldn't help here** (calculated from `[step]` of logs 265, 266, 269 and 272, turns being played): with one, as now, 4.7 to 6.0% late, measured 4.1 to 5.5; with two 4.3 to 5.5, with three 3.9 to 5.2.
- **Logs 274 and 275:** both ended regularly. Clothes almost still (`0:30`, only to measure): 4.9% late pictures instead of 7.1 to 8.0 (265, 266, 269, 272), waiting for the clothes 1.0 ms per frame instead of 1.9 to 2.2. Clothes less often (`0:2,8:4,15:10`): 8.0%, 2.1 ms, so nothing, though 3.2 instead of
  3.5 to 4.1 pieces moved per frame.
- **Why: GameThread waits for the longest piece, and resting makes pieces longer.** In log 272 4.2 pieces move per frame, each a job (`1473ff350`), queued for 0.02 ms, 0.94 ms long on average, the longest of a frame 1.91. Half of it is NvCloth's simulation, which makes time x frequency steps.
  Counted on the Mac in the end battle, held at 30 (`BG3_CLOTH_STEPS=1000`): 1 step for a piece that moves in every frame, 2, 4 and 8 for those that move in every 2nd, 4th and 10th (`BG3_CLOTH_RATE`; we pass on 0.25 s at most). That is 30 steps per second, inferred from the counts. So a limit of 2 changes nothing nearer than 15 m, a limit of 1 nothing nearer than 6 m.
- **`BG3_CLOTH_STEPS=<n>`** (`cloth_steps.c`, new, off): no more than n steps at a time, longer ones. Logs 276 (2, in turns), 277 (swapped) and 278 (1, in turns).
- **Logs 276 to 278** (end battle, `BG3_AB=steps:3`): all ended regularly. **At most two steps at a time: late pictures 6.0 instead of 6.6% and, with the sides swapped, 4.5 instead of 7.7%; frames over 35 ms 15.6 instead of 19.6 and 15.0 instead of 20.1%;** 0.54 and 0.10 ms less per frame. At most one: 6.4 instead of 7.7%,
  13.7 instead of 18.0%, 0.30 ms, so no more than two gives. Next: walking in Act 3 (logs 279, 280), and clothes close up on the Mac (`W/k/cape.sh`, all pieces resting every second frame, films with and without).
- **Logs 281 and 282** repeat 277 and 276: 4.1 instead of 7.6% late pictures, and 5.4 instead of 5.3. **All four together, two in each order: 5.0 instead of 6.8%; frames over 35 ms 3.1 to 5.1 points less in every one.** All ended regularly.
- **Logs 279 and 280, walking in Act 3:** 2.3 instead of 3.4% late and, swapped, 5.6 instead of 3.7: no difference beyond the scatter. Only 6 to 14% of the steps are saved there.
- **Log 283, the systems' times with at most two steps:** GameThread waits 1.26 ms per frame for the clothes instead of 1.84 (266) and 2.19 (269), with as many pieces moved (4.1; 3.5 and 4.2). In log 272, without a limit, 83 of 530 frames had a piece of 3 ms or more, while half of all pieces take under 0.65.
- **How it looks** (Mac, films of every picture, all pieces made to rest four frames though close to the camera, the cape of somebody running): one step instead of four swings a little less far; nothing goes through the body, nothing jumps. In the game this only happens from 6 m on (limit 1) or 15 m (limit 2).
- **Log 284, one step at most:** the wait is 0.95 ms, as with clothes almost still (log 274: 0.98), and all 4.1 pieces per frame still move. Late pictures 4.2% (283: 4.9; one run each). So one step is the default now, and the simulation has no more to give; what is left of the wait is the mesh that is seen.
- **Log 285, program 285 with only the defaults** (clothes in one step): end battle 34.0 ms per picture, **3.5% late** (one run; before the change 7.1 to 8.0% in 265, 266, 269 and 272).
- **What GameThread waits for most now are the animations:** `ecl::AnimationUpdateSystem` 2.66 ms per frame, 2.63 of it waiting (log 284). Its jobs (`14249bbe0`, 64 per frame in log 272, both groups) take 18 ms per frame over all threads, 19% of all busy samples (log 273). The wait follows from the sum, not from one long job.
  `BG3_PEOPLE_RATE` gained nothing standing in Act 3 (log 77), but there GameThread didn't wait for them. Logs 286 (everybody every tenth frame, only to measure) and 287 (`8:2,15:3,25:6`). On the Mac the end battle ran for 5 minutes with the latter: no crash, 10.8 figures moved per frame, 44.2 rested.
- **Figures that move less often, end battle, one run each (all ended regularly):**

  | Log | `BG3_PEOPLE_RATE` | Late pictures | Waits for the animations | GameThread's part |
  |---|---|---|---|---|
  | 284 | off | 4.2% | 2.66 ms | 16.8 ms |
  | 286 | `0:10`, everybody (only to measure) | 1.1% | 0.40 | 12.4 |
  | 287 | `8:2,15:3,25:6` | 0.8% | 0.45 | 12.4 |
  | 288 | `40:6`: only those that no view has, neither the picture nor a shadow | 1.7% | 0.84 | 14.0 |
  | 289 | `20:3,30:10` | 1.1% | not looked up | |

- **Part of that isn't the resting itself:** with 286 and 287 about 44 figures for scenes ("timeline dummies") never begin to move, 50 figures instead of 94, and `ecl::TimelinePostSystem` (1 ms) has nothing to do. On the Mac (`tl.sh`, in turns of 30 s) they begin as soon as nobody rests, and then stay.
  The game has a system of its own that puts them to sleep (`ecl::TimelineDummyAnimationThrottleSystem`, `142242ba0`); why resting leads to it isn't known. With `40:6` they do move (80 figures). They wake when needed: a conversation in Act 3 with 287's setting on the Mac ran as it should, every picture of a film moving.
- Next, in turns and swapped, `40:6`: walking in Act 3 (290, 291) and the end battle (292, 293).
- **Logs 290 to 293, `40:6` in turns** (all ended regularly). Late pictures with it and without: walking in Act 3 2.0 and 4.3%, swapped 3.6 and 3.8; end battle 1.6 and 4.6%, swapped 2.7 and 2.2. Together 2.5 instead of 3.7%. Frames over 35 ms: Act 3 9.0 and 15.4%, swapped 14.4 and 14.1; end battle 5.5 and 13.8%, swapped 8.1 and 13.5.
  So it helps, clearly in the battle, but by less than the single runs 284 and 288 suggested (1.7 and 4.2%): late pictures scatter by one to two points from run to run. **On by default from now on.** Mac: the end battle for 5 minutes with it, no crash; reactions, saving throws and summoning as usual.
- **Logs 294 and 295, program 294, defaults only** (both ended regularly): end battle 1.7% late pictures, 33.7 ms; walking in Act 3 3.4%, 33.9 ms; standing there 33.33 ms with 0.3% of the frames over 35. So walking in Act 3 is now the harder case.
- **Our own thread that puts models in a better order (`vk_index.c`) worked far too much:** 70 s of a core in the end battle (log 294), 74 s when walking in Act 3 (290), and it is among the four busiest threads in 98 to 123 of some 600 to 680 long frames there (290, 291, 295). Three causes:
  the file of known models was full at 8,192, so that in the end battle only 854 of 3,017 were known; each model in use was read again every 50 ms in turn, though none has changed in more than 200 logs since log 44; and for each model the thread looked through all of them.
  Now 32,768 fit, one is read again every 500 ms, and one look finds up to eight of a kind. Mac, end battle, about 2 minutes of playing: 5.9 s of work before, 2.3 with the file filled, 1.1 with all three, and as many models in a better order. `[index] of the work: ...` tells what it is spent on.
  The threads that make the frame go first anyway (`BG3_PREFER`), so what it gives in pictures is open: logs 300 to 303.
- **The beach, first fight of Act 1** (Mac, all defaults and `BG3_UPLOADS_ALONG=1`): walking there, the start of the battle, initiative, quick targeting, the enemies' dash and claws, being beaten and "Game Over" all as they should; no crash. The black preview in the list of saves is not ours, the cloud copy has no picture.
- **Again `BG3_UPLOADS_ALONG=1`, logs 296 to 299 (running):** with the other causes gone, `ls::InstancingSystem` is the largest piece in 81 to 114 slow updates per end battle (286 to 289, 19 to 27 ms each on average), so it may count now.
- **Where pictures are late when walking in Act 3** (logs 279, 280, 290, 291, 295, 94 stretches of 300 frames): in a few places, the same ones each time, elsewhere practically none. By the chip's time per frame: under 25 ms 1.4 to 1.8% late, 25 to 27 ms 4.7%, 27 to 29 ms 6.3%, **over 29 ms 16.4%**. The picture is drawn at 640x360 there,
  the smallest size allowed, so the size that follows the load has nothing left. But GameThread needs more there as well (28.7 instead of 23.4 ms in 18 against 62 usual frames), so this shows no cause yet; single frames with 28 ms of drawing weren't late elsewhere.
  Logs 304 and 307 (down to 426x240, only to measure: Zak's smallest size stays 360p) and 305 and 306 (`BG3_FAR_SHADOW=2`, in turns and swapped) are to tell whether less work for the chip helps.
- **Logs 296 to 299, `BG3_UPLOADS_ALONG=1` in turns, end battle, two in each order** (all ended regularly): late pictures 1.3, 1.7, 1.9 and 1.5% with it, 1.6, 2.4, 2.2 and 1.8% without, so 1.6 instead of 2.0%: little, but the same way in all four. Frames over 45 ms 0.76, 0.73, 1.08 and 1.25% instead of 1.86, 1.84, 1.89 and 1.36.
  In logs 267 and 268 it gave nothing; then 7% were late for other reasons. **On by default from now on.** Walking in Act 3 with it: logs 308 and 309 (in turns, swapped).
- **Logs 300 to 303, program 300, all defaults, the thread for models relieved** (all ended regularly): end battle 1.9 (the file of models being filled) and 1.3% late pictures (294: 1.7), walking in Act 3 2.0 and 3.7% (295: 3.4). So no difference that could be told from what scatters. The thread itself still uses 14 to 26 s of a core per run for looking.
- **A story-stopper of our own, found and fixed (Mac, 2026-12-28):** on the Nautiloid, outside the hull, the game says "Astarion started a conversation", and then nothing: no scene, no button works, for good. With none of our changes Lae'zel's scene plays at once.
  From a save just before it, one start for each set of settings: all on, stuck; only `BG3_PEOPLE_DISTANCE=30`, stuck; only `BG3_PEOPLE_RATE=40:6`, plays; all but these two, plays. So the scene waits until those who are to play in it have moved, they wait for it far away, and `people_distance.c` never let anyone move beyond 30 m.
  Now it only leaves them out of the picture, and `people_rate.c` moves them every sixth frame like everybody else whom nobody sees. With that and all other settings the scene plays. `BG3_PEOPLE_STILL=1` is the old way, only to measure what the difference costs: in Act 3 107 of 170 figures were held still by the limit, in the end battle 40 of 151 (logs 301, 302), so about a sixth of these now move per frame.
  All runs up to 307 still have the old way, so their figures are a little too good. **What to learn from it (see the second one below, too): nothing in the game may be stopped altogether, only slowed down, and each such saving needs a scripted scene as a test**, not only walking, fights and conversations with somebody standing there.
- **The Nautiloid played on with all defaults and that fix** (Mac, 2026-12-28, held at 30): Lae'zel's scene with its dialogue, the first fight with the imps up to the victory (shared turns, chance to hit, attacks of opportunity, fiery bolts, experience), the healing station, both climbs, autosaves, Shadowheart's scene at the pod, Lae'zel's words before the helm, the long scene at the helm and the battle there with its countdown.
  All as it should be, no crash. Right after a cut an armour can look coarse for a moment, as its fine textures are still being loaded.
- **Log 304, walking in Act 3, down to 426x240** (ended regularly, program 300): 2.4% late pictures, 302 and 303 at 360p had 2.0 and 3.7%. Late in the same places. At those places the chip's time was 21.5 ms in the two samples there. So a smaller picture doesn't help, and the processor is the likely limit there; 307 repeats it.
- **Log 305, `BG3_FAR_SHADOW=2`: says nothing about far shadows, a mistake in the setup.** It doesn't go with `BG3_SHADOW_PARTS` (the sun's shadows recorded on several threads), which was switched off by it for the whole run, and on the console it never recognized the far shadows (0 drawn, 0 taken over, as once before). 306 (swapped) is set up the same way: 7.3%.
  What it does show, by accident: without the shadows on several threads 8.8 and 7.3% of the pictures are late instead of 2 to 4%, in the same places and in more of them. That fits the processor being the limit when walking in Act 3.
- **The scene at the helm filmed with and without `BG3_PEOPLE_DISTANCE=30`** (Mac, everything else on, a picture a second, 36 pairs from the door to the first turn looked at): the same shots, nobody missing. An earlier pair of films was worthless: the door had stayed shut, as the route stopped half a step before it. The route in `naut.sh` is corrected as well, before its first use.
- **Logs 311 to 313, the Nautiloid on the console** (program 308, held at 30, handheld clocks): Lae'zel's scene plays to its dialogue (311, closed from the home screen there). The scene and the battle at the helm play as on the Mac (312, 313): 1.7% late pictures in each, the first figures for an early battle.
- **Logs 307 to 310, 316, 317:** 307 (Act 3 down to 426x240) 2.8% late, so with 304 on average 2.6 against 2.85% at 360p: resolution isn't the lever when walking in Act 3. 310, end battle with all defaults: 1.0%, the best so far. `BG3_UPLOADS_ALONG=1` in turns when walking in Act 3 (308, 309, 316, 317): -0.14 ± 0.11 ms per picture, no difference in late ones that could be told.
- **Logs 314 and 315, the game's systems when walking in Act 3** (3.1 and 4.3% late): GameThread's part grows from 14.5 to 18.6 and from 14.7 to 20.0 ms. `ecl::CharacterManager` +0.8 and +0.7, `ecl::UISystem` +0.2 and +0.3, the changes at the end +0.6 and +0.8, the rest in small pieces.
  In the updates of more than 22 ms (105 and 217) UISystem is nearly always among the longest, with 2.7 and 2.8 ms instead of 1.3 on average.
  **Every 10 seconds, standing or walking, `ecl::VisualSystem` (8 ms) and `ecl::ItemManager` (4 to 5 ms) both do something large in the same frame**: 33 times in each of the two runs, every 263 to 306 frames, and these are most of the slowest updates (30 to 36 ms). Standing, the frame has room for it; walking, it hasn't.
  That is one picture in 300, so at most 0.3 points of the late ones. What they do there isn't known yet; if it goes through all items, it could be spread over several frames.
- **A second story-stopper of our own, and it was a default: `BG3_PEOPLE_RATE=40:6`.** After the crash of the Nautiloid the level changes, and then the player just stands on the beach: no scene, for good. From the game's autosave at the transponder, without a press (`crash2.sh` on the Mac, `crash_sw.sh` on the console):
  - Mac: stuck in 10 of 10 runs with it (together with everything else, with only parts of it, and alone), plays in 5 of 5 without it, also with `BG3_PEOPLE_DISTANCE=30` alone.
  - Console: stuck with the defaults (318, more than four minutes), plays with `BG3_PEOPLE_RATE=0` (319): change of level, crash, the scene on the beach with its dialogue.
  - **Off by default from now on.** Figures beyond 30 m are still left out of the picture. What it costs is to be measured; in turns it had been 2.5 instead of 3.7% late pictures.
  - One run seemed to show that it plays with it alone. That run had died at the start (`GameThread stopped with error 5`, seen once, cause unknown) and had no pictures, and the script took "never saw the waiting screen" for "plays". It now wants at least 150 pictures before it says anything.
  - A way back, not proven: let every new figure move in each frame for a while first. With 2, 10 and 25 frames stuck, with 60 it plays (3 of 3, and Lae'zel's scene), and as many figures rest as before. But what the scene waits for in that time isn't known, 15 figures were asked for during only 61 to 90 frames, and the console may need longer. Not to be used before that is understood.
- In the shot of the crash scene with the table, the wood is sometimes smooth and grey for the first second or two, in runs with and without `BG3_PEOPLE_RATE`, and textured at once in others: its fine texture arrives late after the cut. Nothing is missing for good.
- **Logs 320 to 322, program 320, defaults without `BG3_PEOPLE_RATE`:** the crash, the change of level and the scene on the beach play on the console (322, closed from the home screen in the dialogue). Walking in Act 3 3.3% late pictures (320), within what the runs with it had (1.6 to 4.3).
  **End battle 3.0% (321), against 1.7, 1.9, 1.3 and 1.0 with it (294, 300, 301, 310)**: one run, but outside of what those scatter by. So it is worth getting back for everyone but those who play in a scene.
- **`BG3_PEOPLE_RATE` without the story-stopper (Mac, 2026-12-28).** `ecl::TimelineDummyAnimationThrottleSystem` goes through all those who play in scenes in every frame; a check there notes them, and they never rest. With that alone the scene on the beach played (4 of 4 runs with Lae'zel's), but the beach was to be seen for a second before it, which it isn't in the game itself:
  that system does nothing while the game loads, so the cast still rested behind the loading picture. Now nobody rests until it works. Then the crash scene plays in 3 of 3 runs without that second, Lae'zel's scene too, and 5 to 40 figures per frame still rest. On the console both scenes play with it as well (323 to the dialogue on the beach, 324 to Lae'zel's
  dialogue; one run each), and on the Mac the scene and battle at the helm.
- **The end battle was measured with figures missing (correction, 2026-12-28).** While far figures rested all the time (logs 294, 296 to 301, 310), the game had 149 figures there instead of 163: 14 who play in scenes never appeared, as on the beach. With stronger resting 119 (286, 287, 289). So the 1.0 to 2.4% late pictures of those logs are too good, and part of what resting seemed to give was that scene missing
  (GameThread's part 13.95 instead of 16.9 ms, 1.8 of it `ecl::AnimationUpdateSystem`, 0.5 `ecl::TimelinePostSystem`; logs 288 against 274, 283, 284). With everybody there: 3.0% (321), 4.3 and 4.0 (325, 326). **A saving must not change the number of figures: `[people] per frame: ... figures`, the same with and without it** (`W/k/figures.sh` on the Mac).
- **Those who play in scenes may rest once they have been there for 10 s** (`BG3_PEOPLE_CAST=300`, trial): 163 figures, 93 instead of 50 of them rest per frame; the crash scene (twice), Lae'zel's and the helm's play on the Mac. **Console, end battle, whole runs: 1.3 and 1.9% late pictures with it (334, 336), 5.5 without (335), and 4.6, 3.7 and 3.0 (330, 332, 321)**, with 163 to 165 figures either way.
  Since then a performer that comes back has its 10 s anew; that version passes the same on the Mac (163 figures, the crash twice, Lae'zel's scene, the helm). Acceptance on the console: 339 (crash), 340 (Lae'zel), 341 (helm), 342 (end battle), 343 (Act 3). **All three scenes play there, the end battle has 1.8% late pictures (342), the helm 2.8 (341), walking in Act 3 1.2 (343, one run; before 1.6 to 4.3). A default from now on.** Log 344: the crash and the beach play with nothing but defaults.
  **Better numbers:** the window of the values above depends on when the last report of a log came, so runs weren't compared over the same stretch. From the time of every picture, seconds 270 to the end of the shortest run: **end battle 0.9% in all three runs with it (334, 336, 342), 3.5, 2.9, 2.6 and 3.1 without (321, 330, 332, 335). Walking in Act 3 2.0 and 2.2 with it (343, 346), 3.5, 4.3 and 6.6 without (320, 345, 347).** The 1.2% of log 343 left out part of the walk.
- **Resting with all performers exempt gives nothing in the end battle.** End battle in turns of 3 s (325) and swapped (326): late pictures the same with and without (+0.05 points), 0.15 ms less per picture, over 35 ms 1.9 points less; about 98 of 128 figures rest in its turns. Whole runs with it had 1.0 to 1.9% late (294, 300, 301, 310), without it 3.0 (321), in turns 4.3 and 4.0.
  Whole runs in alternation: with it 3.1 and 4.6% late (329, 331), without it 4.6 and 3.7 (330, 332), and 3.0 (321). **So with the performers exempt it gives nothing that could be told from what scatters.**
- **The thread for models looks for work twice instead of ten times a second** when there is none: 0.28 s of looking instead of 0.89 in the same 150 s of Act 3 (Mac, one run each), as many models in a better order. On the console looking took 25 s of a core in Act 3 (log 320), now 10 (327, 328). No gain in pictures is expected, only less work.
- **What happens every 10 seconds (running, logs 327, 328):** the spike of `VisualSystem` and `ItemManager` doesn't show on the Mac. `BG3_PROFILE_LONG=<ms>:<function>,...` keeps only the stacks of frames in which a system took longer, so that they aren't lost among all the others.
  **The cause (log 333): PhysX ray casts**, about 9 ms per spike. `VisualSystem` and `ItemManager` each call `142c6b720`, `142c766e0`, `143435a40` in that frame, which goes over the tiles of the game's half-metre grid within an object's box and casts rays for each (read from the code; which object isn't known). So something in this street changes every 10 seconds, and is worked out twice.
  It isn't ours, belongs to this place and is worth 0.3 points of late pictures at most, so it stays. GameThread doesn't wait meanwhile and isn't outside the game's code; that the stacks of 327 and 328 hardly showed it is because the profiler reads only 8 KiB of a stack, and these chains are longer. Late pictures of 327, 328 and 333 are the profiler's doing.
- So "slowed down, never stopped" isn't enough either: **a saving that touches figures has to pass both scenes, Lae'zel's and the crash, on the Mac and on the console, before it becomes a default.**
- **Saves go to the Steam cloud from within the game (logs 373, 374, `--play`):** six quick saves of the test campaign, all in the cloud, 6 to 7 s each, no late picture while sending. **Every quick save freezes the picture for 1.13 s** (four of four, log 374): that is the saving, not the sending. Not looked into yet. While the game still says "Saving...", it doesn't obey "Quit Game".
- **The freeze at every save: 1,255 ms, now about 590 (logs 377 to 379, three saves each at docked clocks; frame times of the saves: 1255 and 1254, then 714, 722, 710, then 597, 595, 583).**
  Two parts: the game renders the scene eight times in a row for the preview picture (35 ms each), and packs it as WebP on its main thread (about 890 ms of computing).
  Four fifths of the packing was libwebp reading the picture one byte at a time from memory that the processor doesn't cache. `BG3_SAVE_PICTURE=1` (`runtime/src/save_picture.c`) copies it into ordinary memory first (6.7 ms);
  `BG3_SAVE_METHOD=0` packs with less effort (49 KB instead of 41, no difference to be seen). Both are defaults. **Fewer renders don't work:** with three the preview is nearly black, with two darker still (Mac). Left: 300 ms of rendering, 220 on the main thread.
- **Steam's cloud for this game holds 2,000,000,000 bytes and 1000 files.** The test saves filled what was left of it. A full cloud is now said in the launcher and in the log, and isn't taken for a failure (seen on the console with the real, full cloud).
  **The game deletes the oldest quick save of a campaign when there are more than 25** (seen on the card, log 379: `QuickSave_0` and `QuickSave_1` of the test campaign). The sync now deletes these, and only these, in the cloud, too (rules in `launcher/README.md`). Tried with the real cloud: Mac, one quick save beyond 25, 1 sent and 1 deleted there; Switch (log 380), the two oldest went. The other 104 files there kept their checksums.
- **Crash in logs 375 and 380: it was the profiler.** Only with `BG3_PROFILE` and only while a save was being sent (380: the tenth of ten saves); eleven saves with uploads without the profiler went well (381). Cause: the sender reads files and the network into 16 KB on its own stack. While one of the system's services fills such a buffer, the system takes its full pages away from the program, and it does so when the service gets to the request, not when the call is made. The profiler asked whether the stack could be read and copied it afterwards, with the thread running again. Shown with `BG3_STACK_TEST=1` (382): copying while the thread is held, 6.0 million times in 20 s, no crash; the old way crashed within the next 20 s with the same error 2168-0002. Now the stack is copied while the thread is held, and of a thread that is in a call of the system only the page with the end of its stack. The original situation again, eleven saves with uploads and the profiler on, went well with it (383). The network's memory, suspected before, had nothing to do with it. The report on a program that stands still (`os_stuck_report`) still reads the old way: it is only for measuring.
  Suspected, not shown: the profiler asks whether a stack can be read, then reads it, and the memory may be gone in between. That the system holds on to the network's memory after `socketExit` was measured and **isn't so** (`BG3_NET_TEST=1`, five times: free at once).
  The network now stays on once it was used, all the same. To be tried again with real uploads, with and without the profiler, once there is room.
- **The console translates the game's code itself (log 391): 26.9 s with 5 threads, 38.3 with 3,** docked at 998 MHz, the same file as on the Mac bit for bit. From the launcher at the first start (392) and after an update of the translator (395); the game starts by itself after it.
- **With the new translation two savings were off (logs 393, 394; 5.6 and 3.2% late pictures walking in Act 3 instead of 1.1 and 2.1).** The translator wrote LDAPR where `BG3_QUICK_LOADS` had made it of LDAR only after the hooks had looked at the code; the cloth beside the update and the interface's empty loop didn't recognize theirs, said so in the log and left it alone. The translator writes LDAR again: the same words as in all tests before, but for the fingerprint. `tools/test_hooks.sh` finds this in a second. With it the large peak is gone (2.9 and 3.7%, logs 396 and 397).
- **The program with the translator in it isn't slower (logs 398 to 405, old and new in turns).** For an hour it looked 1.5 ms slower per frame, from averages over the whole walk; but the figure takes a slightly different way each time. In the stretches that are the same in every run GameThread takes 19.4 to 20.0 ms standing and 24.9 to 26.2 in the walk's first minute, with no order between the programs. Late pictures in the walk scatter from 1.1 to 3.7% between runs of the same settings; two runs of each say little.
- **`memcpy`, `memset`, `memcmp`, `memmove`, `strlen` and the maths functions were Rust's plain ones from the first build on,** 8 bytes at a time, for the program and for the game, because its library came first when linking. Now the console's own. They took 0.9% of GameThread's time and 6% of the drawing thread's (profile of log 333). Gained: perhaps 0.2 to 0.4 ms of the drawing thread's 9 while walking (404, 406), nothing sure elsewhere. 406 is the published build: GameThread 19.4 ms standing, 24.7 in the walk's first minute, 2.4% late pictures.
- Tried without gain, taken out again: the 16 MiB table of functions in memory of its own from a multiple of 2 MiB on (405); `lto = "fat"` instead of `"thin"` (402).
- **Download on the console: `Models.pak`, 8.9 GB, at 21 MB/s over the line with 10 connections, stopped once, the same byte for byte as the installed one.**
- **Longer list table for the buffers (`vk_index.c`, log 407).** Every draw looks up its buffers; Act 3 has 18,600 to 21,000 of them. In 4096 lists a search went past 3.1 entries on average (11 at most), in 32768 past 1.26 (4 at most; `BG3_INDEX_STATS=1`, Mac). On the console nothing of it can be told from the scatter (GameThread 19.8 ms standing, 24.9 walking, main 5.8 and 8.6). It stays, as it costs 224 KiB and nothing else.
- **The same 10 seconds of the walk in Act 3 are slow in every run (seconds 266 to 276, 46 to 71 late pictures, frames of 36 to 39 ms; profile of the long frames in log 408).** The graphics chip isn't the limit. The game's update takes 15.6 samples of about 1 ms in slow frames instead of 12.0, and that is spread over many systems: the interface +0.4, `ecl::CharacterManager` +0.4, rays into the physics scene +0.3, the rest less each. No single thing to take out.
- Run 407 first opened another program of the homebrew menu, as the tile was chosen by counting. `start_game.sh` now compares the title before it opens anything.
- **Logs 409 and 410 (Zak, handheld, started from the launcher with its defaults and the frame counter): the first real handheld run since log 44.** 30.0 fps in most reports of 15 s, 1100 / 561 / 2133 MHz as in all runs with handheld clocks. Of 10,582 frames 2.97% took over 35 ms and 0.73% over 45, loading included.
- **Log 410 ends in a crash: the inventory beside a Traveller's Chest in the camp.** The same steps crashed the Mac at the first try (an Act 3 camp save): `unknown target 0x142b64686`. **Cause: a `switch` that the translator didn't find.** The game works out the address of the case once before a loop and jumps to it in every round, 39 instructions later; `jump_tables.rs` looked back over 24 instructions and one way only, and then took the jump for a call at a function's end without a word. The cases were never translated.
  Now it looks for the instruction that sets the address, however far back, through loops and copies between registers, and reports a jump whose address is worked out in several places. All 8,700 computed jumps of the program were gone through by hand or script: three were affected (`2b64683`, and `54b86a4` and `54b8723` in one other function). 2348 tables, none left over. Test: `a_switch_worked_out_before_the_loop`.
  With the new translation on the Mac: moving items one by one and several at once, sorting, the item's menu, "Take All": no crash. **Still to come: the same on the console**, and the system's report about the crash of log 410, which the next start writes into its log.
- **New target (Zak, 2026-12-29): 480p at 30 fps, 24 in conversations.** 360p is too blurry in handheld mode, 600p looked great but ran poorly.
- **Act 3 at fixed 480p with handheld clocks (log 419, one run): 3.2% late pictures** walking, against 2.7 to 3.2% with the size that follows the load (406 to 408). The graphics chip works 27.2 instead of about 25 ms per frame.
- **From the press to the conversation's first camera in the city (log 420, with `BG3_SERVER_HURRY`):** 1.06 to 1.81 s, 1.37 on average of three. Not compared without it there.
- **The end battle ran at 24 fps from beginning to end (log 421): our mistake in 016eeea.** Scene cameras counted as a conversation, and this battle has two of its own all the time. While the character that is being steered is in combat it no longer counts (`conversation.c`, list `7c33930`; on the Mac it goes from 0 to 1 when the battle loads, and the battle then runs at 30.0 fps with both cameras there).
  In the same run the chip took 30.2 ms per frame on average at 480p, of 33.3: little room. Largest passes: G-buffer 4.7 ms, shadow maps 3.8, FSR 2 2.2, what can be seen through 2.0 (almost five times the picture's pixels, in two or three passes per frame).
- **Flat clothes at the start of conversations (logs 417, 418, 420):** after a cut the game first sends streamed pieces, 128 per frame at most, for about 0.6 s, then whole textures, mostly 4096x4096, for 1.5 to 4.5 s: about 700 million texels for one conversation. In the 15 s around it 929 MiB came from the card.
  Leaving out the finest level before reading isn't possible: each file is one LZ4 block with the finest level first (all but 25 of 8413 in `Textures.pak`).
  Allowing more pieces at once by the number in `142ebcf50` changed nothing (Mac: 27, 11 and 34 frames of exactly 128 pieces with 128, 256 and 512 allowed), so that isn't the limit. Taken out again.
- **Flat clothes, a first part (logs 422 to 430; judged by one conversation, and too favourably: see logs 446 to 456).** The game shows its own tiny stand-ins (`LowTex.pak`, `_lowtex`) until the real texture has been read. The same conversation in Act 3, one run each, from its first camera to the last large texture:
  about 5.5 s before (log 422); 3.7 s when the rest of a slot is read along (423; 1743 instead of 6075 reads); **2.5 s with `TexturesSmall.pak`** (428; 704 instead of 1070 MiB from the card in the 15 s around it). Threads that read ahead brought nothing in two tries (426, 429) and are out again. The picture is the same, as the level that is missing was thrown away before.
  Making the archive takes the console 62 s (427). The whole way as a player has it, from "Play" over preparing to the title: log 430.
- **What the card can do (log 425, `BG3_CARD_TEST=1`):** one thread 156 MiB/s in steps of 64 KiB, 262 at 128, 443 at 512, 568 at 1 MiB, 743 at 4 MiB; a read takes 0.3 ms before the first byte. Two threads at 1 MiB 824, more threads no faster.
- **480p in the end battle, held at 30 (log 424):** 3.2% of the pictures late over all, 5.1% in the heavy second half, where the chip needs 36 to 38 ms. Coarser shading of what can be seen through (`BG3_EFFECTS_RATE=2`) saves 0.3 to 0.4 ms there: off.
- **Log 431, end battle at 480p, handheld clocks, `BG3_SET` on the game's options in turns (`BG3_AB=set1/set2/set3:3`):** ambient occlusion 1.27 ± 0.23 ms of the chip's time, god rays and bloom nothing. All options lie in one object, `*(7d6b180)`: AntiAliasing 77, CAS 81, SSAO 5a, ShadowQuality 43, CloudsQuality 49, FogQuality 4a, SSSS 4b, BloomEnabled 4d, GodRays 58, ModelDetail 3c, DetailDistance 3d, AnimationLODDetail 3e, InstanceDistance 3f, DynamicCrowds 42, DOF 50, its quality 54.
  **In the heaviest views a single pass takes 5.8 to 6.3 of 36 ms: what can be seen through.** 8 to 11 million pixels, 26 times the picture, in and around the cloud of "Hunger of Hadar" with fires beside it. Its time goes by its pixels, about 0.55 ms per million. On average it is 1.7 ms, which is why it never stood out.
- **Log 432: far shadows every second frame 1.41 ± 0.26 ms, ambient occlusion 1.57 ± 0.26.**
- **Log 433, all three in turns, 73 pairs:** ambient occlusion 1.29 ± 0.25 ms, far shadows 1.39 ± 0.23, smoke at 2x2 0.73 ± 0.26. In the 25 pairs above 32 ms: 2.0 ± 0.6, 0.8 ± 0.5, 1.7 ± 0.5.
- **Log 434, smoke at 4x4:** 1.07 ± 0.19 ms, above 30 ms 2.2 ± 0.5. The list by pipeline: four draws of the cloud of "Hunger of Hadar" alone shade 7.6 million pixels in 3.3 ms, with only 628 triangles.
- **Logs 435 and 436, pictures of a fire:** at 4x4 flames fall into blocks, at 2x2 they are slightly grainy. So 2x2.
- **Log 437, the end battle with all three as defaults, held at 30:** 2.3% of the pictures late instead of 3.2 (log 424), 3.6 instead of 5.1 in the heavy second half. One run each, and single runs differ by as much; what the savings are is known from the turns above.
- **What is still late in the end battle (`W/k/late_why.py`, pictures seen late beside the log's long frames):** in log 437 GameThread computes for more than 33 ms in 74 of the 107 that have a long frame beside them, pipelines are made in 19. Standing still in `vkQueueSubmit` for 30 to 130 ms (all threads together; the driver has eight places) looks bad in the log but explains 4: the game is ahead of the screen then.
- **Logs 438 and 439, profiles of the long and of all frames:** slow frames have more of everything. Named parts of GameThread's 6.6 more samples: physics 1.25, rays 0.5, letters drawn for the first time 0.3, the last only in single frames (two of 116, 17 and 35 ms).
- **Log 440, `BG3_JOINT_ROUNDS=4` in turns: nothing gained** (`docs/ideas.md`). 5 to 23 bodies with joints are awake, 1 to 3 islands per step.
- **Log 442, a conversation at 480p with handheld clocks, held at 24 (camp, Withers): none of 2400 pictures late,** 100 s of close-ups and answers. Log 441, the scene before the battle at the helm: none of 800 late, but 10% in the change from it to the battle. ("Late" is now counted by the rate: at 24 per second pictures stay for two and three refreshes in turn, and only four are late.)
- **Log 441, the battle at the helm at 480p, held at 30:** 8.5% of all pictures late, in episodes: about 2 s in which every frame takes 50 to 80 ms, and none late for 5 to 15 s in between. No waiting for the graphics chip there; a worker computes 30 to 50 ms without a break and `main` 20 to 30. By only ending turns the party loses after four rounds.
- **Logs 443 to 445, what the episodes at the helm are: the physics of the fallen.** The game asks for 64 rounds of the solver for them, and up to 19 bodies with joints touch, with 300 groups of contacts, all on one thread. Log 444, at most 4 rounds in turns of 3 s: all five episodes of the battle fell into the game's own turns. **`BG3_JOINT_WORK=2000`** (groups times rounds per island; no fewer than 4 rounds because of it) limits only large heaps and is now the console's default: log 445, the same battle: 33 pictures late instead of 387 (one run each). Lae'zel's scene and the helm's play on the Mac, the helm's also on the console.
- **Logs 446 to 456, flat clothes at the start of a conversation: the cause.** For the figures of a scene the game keeps a list of textures (`142eb4cd0`, lists at +0xfc0), and every frame it asks the texture library (Granite) for all pieces of each from level 1 on, seen or not. In the Lower City these are 22 to 24 textures at the cut, mostly whole bodies and underwear beneath clothes and the armour of companions who aren't in the picture: about 4700 pieces in 1.3 s, through a library (Granite) that has places for only 64 on their way. They count as used in the library's cache, which has 128 MiB here.
  - What is measured: without the change hardly anything of her robe is asked for until 1.6 s after the first picture, and then it is there within 30 ms, never refused (log 455). With it, the robe's levels 2 and 3 are asked for within the first half second, by the list (456). So it isn't the card that is slow. Whole textures come at the same times in both.
  - What is not known: why the picture itself asks so late. Not the library's own coarsening when its cache is too full (`142ebdb80`): its limit is -1 in this game, which turns it off (`[cache]` lines, Mac).
  - More places alone (`BG3_TILES_AT_ONCE=256`, logs 449 to 451): four times as many pieces per frame, but her scales come no sooner.
  - The list a level coarser (`BG3_TILES_AHEAD=2`): 1430 instead of 4700 pieces. Her scales were there in the first picture (454, 456), against 2.0 s without it (453, 455; first noted as 1.65, as the clock started when the health bars were gone, a picture after the cut). **Over eleven runs (453 to 456, 458, 460 to 465): with it at once in 5 of 5, without it in 2 of 6, else after 2.0 to 2.1 s.** By chance alone that would come out so in 1 of 22 cases. One of those two (464) is good by the number only: her scales are there but coarse until about 2 s; just 458 is right from the start. The time differs from run to run, so two runs each say nothing. Without the detailed log (460 to 465) it is the same.
  - **Why it is a race (log 455):** the library hands at most 128 pieces per frame to the graphics chip. With 256 on their way what has arrived beyond that is thrown away and read again: 1953 of 4739 around the cut. And the game asks ahead only until about 1 s after the cut; of her robe's level 2 only 24 of 72 pieces had come by then, the rest 2 s later. `BG3_TILES_A_FRAME=256` lifts the 128 (Mac, Lae'zel's scene: 229 instead of 3361 read in vain, the scene plays). On the console (466 to 471): at once in 3 of 3 runs at the game's own level and in 3 of 3 a level coarser, with no more or longer long frames at the cut. **Both are on by default:** three runs don't show that the one alone is enough.
  - Zak's test case: the save "Lower City - 63h 51m", up the stairs of the temple, where the conversation starts by itself. `BG3_TILE_STEPS=2` logs who asks for pieces, which ones come, and how long they took.
- **Logs 472 to 474, all new defaults together (program 472):** walk in Act 3 at 480p 2.8% late pictures (3.2, 2.7 and 2.8 in 419, 457 and 459: no change); Lae'zel's scene plays, 0.2% late; the scene at the helm and its battle play, 0.3% late (the party fell, as the test only ends turns, and the game went back to its title).
- **Act 3's slow 10 seconds: GameThread waits, it doesn't compute more (log 459, every frame logged).** Frames 7000 to 7200 take 38 ms with 28 ms of GameThread's computing, 10 ms without it; frames 7800 to 7900 take 33 ms with 29 and 3.5. In the long frames of log 408 half of its time outside the game's code is in `142d1af20`, where it waits for the drawing. Which jobs these are: log 475 (`BG3_TURNS=2`).
  Log 475 measured nothing of it: `BG3_RENDER_SIZE` was still in the start entry, and `BG3_TURNS` doesn't go with it (`walk480_turns.sh` now sets it to nothing).
  - **Which jobs these are (log 476):** two on the longest way are both longer there, as there is more to draw. Per frame, slow against usual: what the camera sees (`1424e8540`) 5.2 against 2.8 ms, the longest recording job (`142884800`) 6.8 against 3.6,
    the second (`1423aae30`) 5.3 against 2.9. In single slow frames the first two take 6 to 6.6 and 7.4 to 9.6 ms, and the longest recording job ends 1.5 to 2.5 ms after the others.
  - What they do (profile of log 408, `k/inside.py`; without the other jobs they help with): `1424e8540` is about 40% our box test, `142884800` 70% our code and the driver, 9% of it `bg3_depth_draw` and 7% `find_without_lock`, both waiting for memory.
    The box test's own "in the first job" in the log only has the boxes within the lists, not the calls of the whole function; so it looks smaller there than it is.
  - **Planes that leave out none of sixteen boxes are skipped (`quick_boxes.c`, log 477, in turns of 3 s): 2.82 instead of 3.34 ms per frame for all box tests (-0.52 +- 0.06, 14 blocks),** 14.6 instead of 20.0% of frames over 35 ms (23 turns each). Same
    result to the bit. Part of `BG3_QUICK_BOXES=1`; `BG3_AB=planes:3` compares.
  - **Fetching ahead for the recording brings nothing (logs 478 to 480), taken out again (commit ab4c159 has it).** Tried were the index buffers, with a list of what was bound in the last frame (95 to 100% right on the Mac), and the game's own list of draws
    (things and materials of the next two). Log 480, 14 blocks, time per bound index buffer: -24 +- 95 and +130 +- 153 ns of 6,700 (depth only) and 8,700 (picture) with the first, -51 +- 72 and -126 +- 104 with the second.
  - **What it was instead (log 408, `k/lines.py`):** in `bg3_depth_draw` 55% of the samples are behind one compare-and-swap that also lets go of all writes before it (the driver's commands), 37% behind the read of an entry that the other recording
    thread has just written. Counted for the whole program (`k/orders.py`), only our read/write locks have more of these; they are called from all over the game.
  - Without that exchange (each kind of draw has its own word, written in one half and read in the other), 1.1% less per draw in the depth-only pass and 1.4% in the picture, mean of logs 481 to 484 (each by itself 1 to 2 standard errors). 8% was expected:
    the time only moved on, as what is waited for are **the driver's writes**.
  - **The driver's commands in cached memory (`tools/patch_driver.py`): 5,534 and 5,639 ns per draw instead of 6,058 and 6,063 in the depth-only pass (-7.8%), 7,607 and 7,413 instead of 7,864 and 7,882 in the picture (-4.6%)** (logs 482 and 483 against 481 and
    484, order old, new, new, old). About 0.2 ms less for each of the two. The driver wrote each word past the processor's cache. It has a flag for cached memory and writes command blocks out of the cache itself at `vkEndCommandBuffer`, but doesn't
    ask for it. One instruction of the finished program is changed after linking, and the build fails if the code around it isn't what it was. `BG3NX_DRIVER_AS_IS=1` builds without.
  - **Sets are bound only for the stages that the game's pipelines have (`BG3_BIND_STAGES=1`, on by default): -166 +- 84 ns per draw in the depth-only pass (-2.7%), -189 +- 122 in the picture (-2.4%)** (log 485, 14 blocks). `vkCmdBindDescriptorSets` counts for all
    stages, and the driver goes through 16 constant buffers for each of five groups; the game only has vertices and pixels. 13% of the sets bound are bound already with the same offsets (Mac, Act 3); left as it is.
  - What is left in the longest recording job (profile of log 486): single reads that no cache has, one for each vertex buffer, set and pipeline. As fetching ahead brought nothing, they stay.
    But it was asleep in `svcArbitrateLock` surprisingly often. **The console's own mutex goes to sleep at once when it is taken, and the one that has it must then call the system, too.** Only ours and the driver's are such, the game's locks try a hundred
    times first. The one of `unseen.c`, taken for each large thing by all recording threads: 1.67 ms per frame of waiting for each other, 121 times of 551, 14 us each, though it is held for 1 to 2 us (it had been in the log's `[unseen] work` line all the time).
  - **Trying for up to 10 us before sleeping (`quick_lock.c`, `BG3_LOCK_TRY_US=10`), log 488, 14 blocks: depth-only pass -254 +- 59 ns per draw (-4.3%), picture -386 +- 97 (-5.0%); frames over 35 ms 11.28% instead of 18.98%, 99% under 41.2 instead of 45.0 ms**
    (23 turns each). Again in log 489, together with a try limited by time for the game's own locks (their hundred pauses are over in less than a microsecond here): **ours 0.42 +- 0.26 ms less per frame and 4.6 +- 4.0 points fewer over 35 ms**; the
    game's +0.06 +- 0.26 and nothing: only 23 of them per frame are taken when somebody wants them. So ours are on by default, the other is out again.
  - **All of it on by default (program 490), the acceptance runs:** Lae'zel's scene (log 490) 0.13% late pictures, the same number of figures moved and resting as in log 473; helm battle (491) 0.63 and 0.48% (0.29 and 0.33 in log 474), the same
    number of figures; walking in Act 3 (493) 2.5% (2.8 in log 472, 3.3 in 457; within what runs differ by).
  - **The crash while loading Act 3 (first in log 492, 2168-0002): the driver's commands in cached memory, fixed.** With that change 3 of 9 starts crashed (logs 490 to 498) and one hung (508); with the driver as it is, and all else on, none of 9
    (499 to 507, `BG3NX_DRIVER_AS_IS=1`). Log 508 has what comes first: the graphics chip stops (`completion join failed`, channel error 8), and the program goes down 52 s later. The other three logs don't show that, so that they had the same cause is assumed.
    Most likely (not seen directly): the driver lets the graphics chip cache all memory that the processor caches. The chip fetches commands ahead, before it has run the one that empties its cache, so for a block used before it could get the old commands.
    `gpu_cache.c` now maps such memory uncached for the chip. **Logs 509 to 522: 14 of 14 loads reach the world, no graphics error in any log.** With one failure in three starts that would be luck in 1 of 290 series.
    **The gain is still there (log 523, one walk): 5,801 ns per draw in the depth-only pass and 7,403 in the picture,** 4.3 and 6% less than with the driver as it is (481, 484); before the fix it was 7.8 and 4.6% (482, 483).
    Ruled out on the way: memory that is gone for a moment while the kernel changes what lies beside it (log 508: 15,000 to 89,000 changes in each of six cases, no fault).
  - **"Processor speed: higher" (`BG3_CPU_MHZ=1200`) works docked (log 524):** 998 to 1190 MHz once the world is played, the graphics chip and the memory as before; the system takes it back at HOME, on return it is set again, and after quitting it is 998.
    Not tried yet: handheld mode (does the system keep it, heat, battery).
  - **What it brings (logs 525 to 530, walk in Act 3, two walks each, in the order 1100, 1292, 1190, 1190, 1292, 1100): 62 and 44 late pictures of about 4,000 at 1100 MHz, 29 and 31 at 1190, none at 1292.**
  - **The shares given for this walk so far (`same.py`, "0 to 340 s") count the loading, too:** about 170 late pictures each time. In play alone (`play.py`, from second 205 on): 3.5% in log 457, 2.2 in 472, 1.6 in 493, 1.5 in 523, 1.6 and 1.1 in 525 and 530.
  - The log is written to the card only every 15 s, so its last lines say nothing about where a crash was. `BG3_LOG_SOON=1` writes at once.
- **Where the late pictures of the Act 3 walk are: nearly all in the same seven seconds of every run** (264.5 to 272 s in logs 525, 530, 532, 536; 31 to 43 of 33 to 62), in one view, the
  third turn of the walk, to and fro. There the game runs at a steady 27 to 28 per second, 36 to 37 ms per picture; elsewhere the walk holds 30. The mean over the whole walk hides that.
  The chip needs about 31 ms there and the far shadows are already drawn only every second frame. Both sun maps empty (log 537, not held, one pair of turns): 33.9 instead of 36.3 ms. At
  1292 MHz the same seven seconds have no late picture (526, 529) with the chip as fast as before, so the processor decides. Slow pictures (log 487) have no single cause: on GameThread
  everything takes a third longer, most of all rays through the physics (0.8 instead of 0.35 samples per frame).
- `W/heavy_run.sh` and `k/heavy480.sh` stay in that view for the whole run: from now on savings are measured there (logs 543, 544).
- **Log 537, the most that keeping shadows could bring** (maps empty in turns, walking, not held): near map 0.34 ± 0.51 ms, far map 0.50 ± 0.51 per picture; of the chip's time 2.3 ± 0.4
  and 3.4 ± 0.4. 538 repeats it with the turns swapped.

- **Log 538, the same with the turns swapped, and both together** (30 pairs, walking): near map 0.47 ± 0.34 ms, far map 0.69 ± 0.34 per picture; of the chip's time 1.9 and 3.5 ± 0.3. As the
  maps were quite empty, a real cache would save a part of this. Not built.
- **Logs 535 to 540: two ideas for the graphics driver that gain nothing** (one Act 3 walk with each, one without). The main picture's depth with the driver's table of hidden blocks from
  the first pass on: chip 26.1 against 26.5 ms per frame. The 480p images compressed: 26.5 against 26.4. Both taken out again.
- **People hidden beyond 20 m pass the two story scenes** (Mac with the console's settings; Switch: logs 541 and 542): Lae'zel's scene has the same 15.5 figures moved, 12.5 at rest and 10
  playing as with 30 m (490), 0.27 against 0.13% late; at the helm the scene and ten turns of the battle run, 0.61 and 0.43% late. In the launcher as "Distant characters: Hidden sooner";
  whether it is good enough to look at is for Zak to say, walking around. (That the slow seven seconds are the same in every run was known already, see log 408 above and
  `ideas.md`, "Act 3's slow places".)
- **Log 543, two minutes in the slow view of Act 3 alone** (`heavy480.sh`, not held, 23 pairs of turns, 34.3 ms per picture on average): **people hidden beyond 20 instead of 30 m: 1.13 ± 0.44
  ms, and 12 ± 4 points fewer pictures over 35 ms (of 34%)**, nothing of the chip's time. Near sun map empty 0.84 ± 0.44, far one 0.82 ± 0.41 (upper limits; the chip's time 2.2 and 1.6).
  So 20 m is the largest single saving found there that is ready to use.
- **Log 544, the same held at 30, with samples:** 426 of 3,444 pictures late, 27 to 29 per second. GameThread computes 26.3 ms per frame, ServerWorker 25.9, the drawing's workers 16, 13.6, 12.5
  and 10.8, the cores are 57 to 80% busy. The profile is in `q-3/544`, 194,000 stacks: the first of this view alone.
  - **What GameThread does in the late pictures of 544 (417 of 40.8 ms against 2,808 of 33.4): it computes 30.0 instead of 25.2 ms (+19%), spread over everything, and waits 10.8 instead of 8.3.** Of the waiting for the drawing (9.9 ms), one thread
    alone is at work for 3.2 ms, two for 3.0, more for 3.1, none for 0.6. The largest single thing it waits for alone is 0.5 ms (`145cbf8e0`, on the main thread). No one job to split or to take out, as the table "Act 3's slow places" in
    `ideas.md` already says for the whole walk. Threads stuck in the driver (its eight places for submissions) are 6% of that waiting on the main thread, 1% in usual pictures.
- **Log 545, the walk with 1190 MHz and people hidden beyond 20 m, one run: 13 of 4,005 pictures late (0.3%).** Each alone: 29 and 31 (527, 528), 33 and 33 (532, 533); neither: 62 and 44 (525, 530). First run of program 545, which is the published
  state (without the two switches taken out): ended regularly, no errors.
- **Log 546, the slow view of Act 3, not held, `BG3_QUICK_SPHERES=1` in turns of 3 s (what to load, without working out what is settled):** the two tests take 0.117 and 0.148
  instead of 0.279 and 0.240 ms per frame. Per picture 0.24 ± 0.30 ms, 27 pairs: too little to show. Same results as the game's own, so it is on by default.
- **Log 547, the same view held at 30, `BG3_SPEAKERS=2` in turns of 3 s (not waiting for the sound engine to be told about the speakers):** the lock was taken in 223 of 500 asks. Per picture +0.32 ± 0.54 ms,
  27 pairs: no gain shown. 384 of 3,466 pictures late (11.1%; 12.4% in log 544, the same view without it). The times of the turns with waiting are missing: there were fewer than 500 asks. On by default for the waits it
  avoids (log 544: 89, of up to 8 ms).
- **Log 548, the usual walk in Act 3 with both on (program 549), normal clocks, held at 30:** 29 of 4,046 pictures late (0.7%); without them 62 and 44 (525, 530). One walk. No errors, regular end.
- **Logs 549 and 550, the usual walk docked with the docked clocks, 480p to 600p:** 1 late picture of 4,039 with the processor at 998 MHz, 0 of 4,040 at 1523 (`BG3_DOCKED_MHZ=1523`). Degrees at the end (board, chip, skin): 46.1, 53.6, 44.4 and 46.9, 54.3, 45.2,
  still rising in both, and the second began warmer. A long run has to show where it ends (`W/k/soak.sh`). The rate is set and taken back as planned.
- **Log 551, the walk at handheld clocks with FSR 1 (`BG3_UPSCALER=1`):** 40 late pictures (FSR 2: 29, log 548), the chip's time 18.5 instead of 22 ms on average over 14 frames each. So a cheaper upscaler doesn't make Act 3 steadier at 480p; it could make room for more pixels.
- **More pixels at the same rate, handheld clocks, the usual walk in Act 3 (logs 553, 554):**

  | Log | Upscaler, sizes | Late | Drawn at |
  |---|---|---|---|
  | 548 | FSR 2, 480p | 29 of 4,029 | 480p |
  | 553 | FSR 2, 480p to 600p by the load (`0,4:28`) | 37 of 4,025 | 480p throughout: the rule never expected 600p to fit |
  | 551 | FSR 1, 480p | 40 of 4,023 | 480p |
  | 554 | FSR 1, 480p to 554p by the load | 40 of 4,023 | 554p for 74 of about 140 s |

  A change of size costs one or two pictures of 45 to 80 ms (five changes in play in 554). The step to 600p is calculated at 25 % more time of the chip, to 540p at 12 %; so 540p was added in the place of 240p (mode 3, `render_size.c`), to be measured with FSR 2 (`0,3:28`).
- **Many loads in one session, on the Mac (Act 3, `W/k/again_mac.sh`):** with every load the game's allocator reserved about three more ranges of addresses, and every eighth doubles their size: 18.7 of the 32 GB there are after five loads, with about 5 GB of memory in
  use throughout. Ranges from 1 GiB are refused now (`pieces_too_large`), and it asks for what it needs: 8.4 GB of addresses from the third load to the eighth, all nine loads fine. The program's memory went from 8.7 to about 10 GB over eight loads; how much of that is the
  Mac's graphics driver isn't known. On the console: log 552 without the fix.
- **Log 552, the same on the console, still without that fix (prog-552, docked, 998 MHz):** nine loads, 0 errors, regular end. Memory stays level: 7.5 to 7.8 GB taken from the second load to the ninth, 0.87 to 1.25 GB of room for the game's pieces; 18.5 of 32 GB of addresses
  at the end. **A reload takes about 100 s,** and for most of that the server's thread is busy all the time (31 of 33 ms per frame, the loading screen at 30 fps, the bar at 100 %) while the others have little to do; the processor is at 1523 MHz then. Shorter only with less work
  on that thread.
- **What a reload does (Mac, profile in steps of 5 s, `W/k/prof_phase.sh`):** the stretch in which only the server's thread works, about 5 s on the Mac and about 30 s on the console, goes at least half to Osiris, the story engine (libOsiris, `15007...` to `1500b...`), which seems to read its whole
  state back in: strings and GUIDs into its tables, facts into its databases. The largest function takes 7.3 %, a dozen take 2 to 7 % each. Over the whole reload nothing of the server's takes more than 6 % by itself. So no quick gain; put aside until after the early build.
- **Log 555, 40 minutes in Act 3, docked with the processor at 1523 MHz, 480p to 600p:** 87 of 72,131 pictures late in play (0.1 %), 0 errors, regular end. The temperatures level off after about 15 minutes: board 49, chip 57, skin 47 degrees (highest 49.8, 57.6,
  47.9). So `BG3_DOCKED_MHZ=1523` is a player's default now. Memory taken stays at about 8.4 GB from minute 25 on, addresses at 5.7 of 32 GB. **Not level, though (looked at again the same night): the game's own memory still grows,** by 18, 23 and 8 MB a minute in minutes
  10 to 20, 20 to 30 and 30 to 40 of walking about, 4.6 to 5.2 GB; the largest free piece fell from 788 MB at minute 5 to 91, room for the game from 810 to 308. Whether it stops by itself needs a run of an hour and a half.
  On the Mac it is the same (43 minutes, `W/k/mem_mac.sh`): standing 4370 to 4390 MiB for eight minutes, walking 20 MiB more per minute, 5080 to 5230 at the end. In log 355 the growth ended at that level (5118 to 5262 for 20 minutes), so it may be the parts of the city that have been seen, and not a leak.
- **Logs 556 and 557, the usual walk at handheld clocks, FSR 2, with 540p (`0,3:28`) and 600p too (`0,3,4:28`):** 37 and 44 of about 4,040 late (480p only: 29, log 548; 37 in 553, which stayed at 480p). Drawn at 540p for about 36 s of the walk in both, at 600p for no
  time worth naming. So 540p costs little, but there is room for it only part of the time.
- **Log 558, Arm's ASR ("performance") in turns with the game's FSR 2, handheld clocks, 480p (prog-558):** its first run on the console, 0 errors, regular end. The chip's time 25.1 instead of 26.4 ms (23 turns each); over 35 ms 10.4 instead of 14.4 % of the pictures. In
  that program one step of the game's FSR 2 still ran beside ASR for nothing, and the masks for fire and glass were stale; repeated with that put right in log 561. The game's FSR 2 runs without `BG3_QUICK_FSR` in these turns, so 0.2 to 0.35 ms slower than usual.
- **Log 559, ASR alone, the same walk and program:** 56 of about 4,040 late, 0 errors, regular end; its chip has less to do, but the walk isn't steadier for it.
- **Log 560, FSR 3.1 in turns with the game's FSR 2, the same walk (prog-561, with the steps in the right order):** its first run on the console, 0 errors, regular end, 56 of about 4,040 late in the whole run. The chip's time 26.75 and 26.64 ms (24 turns each); over 35 ms 13.7
  and 11.8 % of the pictures.
- **Logs 644 to 647 (2026-12-30, program 640, handheld clocks):** the talk with Withers with FSR 3.1 (644) and with ASR (645): held at 24, 0 late, pictures clean. **ASR for 25 minutes in Act 3 (646), sizes 480 to 720: no dark picture** in about 770, one every 2 s, so a shorter flash isn't ruled out; 0 errors; 6.3 % late, where FSR 2 had 1.6 % (642), on
  another route. **ASR and FSR 2 in turns at 540p (647), 45 turns each:** the chip's time 27.61 and 28.55 ms, over 35 ms 8.5 and 11.0 %, over 45 ms 0.75 and 1.36 %. So ASR itself isn't what made 646 slower.
  **The same walk again with ASR (648), 15 minutes:** 1.8 % late. In the pictures of 646 the party comes back several times to the fountain in front of Sorcerous Sundries, with the magicians' show and its crowd, 26 to 29 frames a second there: probably that, not the upscaler. The spot is one to measure by itself when speed is worked on again.
- **Log 561, ASR once more with the steps in the right order:** 0 errors, regular end; the chip's time 25.05 instead of 26.42 ms (23 turns each), over 35 ms 10.1 and 15.6 % of the pictures, 53 of about 4,040 late in the whole run. **All four runs with another upscaler built in and
  watching (558 to 561) have 53 to 56 late, the runs without 29 to 44,** the difference in the second place (17 to 23, otherwise 0 to 13). So keeping track of what the game binds may cost something; to be looked at.
- **Stills in Act 3, 480p, on the Mac (`W/k/still.sh`, `still_pick.py`):** FSR 3.1 and ASR are practically the same picture as the game's FSR 2 when nothing moves; FSR 3.1 a touch smoother. A difference would have to show in motion.
- **Story scenes with FSR 3.1 on the Mac:** Lae'zel's scene and the one at the helm play through, 0 errors, 22 of 23 pictures of the scene (FSR 2: 21 of 23). The fight afterwards holds 30 with both. (A first run fell to 19 there: the Mac was busy with a backup.)
- **After the loading screen of Act 3 the world is not complete yet (Mac, eight starts, a picture every second, `W/k/dress_mac.sh`, `empty.sh`):** only the ground at first, then the houses, then the party's clothes. Until the houses are there: with none of our changes 7 and 9 s, with all savings 25, 15, 16
  (without `BG3_SERVER_US`) and about 10 s, with those that concern loading 15, with `BG3_SERVER_US=150000` alone 0. So it is in the game itself and differs much from start to start; ours may add some seconds, which so few starts can't show. The rarer ticks of the server are not the cause. On the Switch it still has to be looked at: pictures every second from the loading screen on.
- **The upscalers in motion (Mac, Act 3, 480p, the camera turning without a stop, the same views drawn by both; `W/k/turn2.sh`):** 0 errors, all three very close. FSR 3.1 smooths the dots better with which the game fades roofs and walls, and is a little softer (the measure for sharpness 3.3 to 4.3 where FSR 2 has 3.8 to 5.4).
  With sharpening at 50 (`BG3_UPSCALE_SHARP`; the game asks for 0) it is a touch sharper than FSR 2: 3.5 to 6.4 against 3.1 to 6.1, without halos; that is its default now.
  ASR is as sharp as FSR 2 and shows the dots like it. Stills of a moving picture don't show flicker; that has to be judged on the screen. An earlier "turning" run was none: the script had the stick's name wrong.
- **Log 562, the published build started by the launcher, to the title screen:** fine. The processor stays at 998 MHz there: 1523 begins with the played world. To be seen with this build in a played world, docked: `[clock] processor ... to 1523 MHz`.
- **Where the late pictures of this walk are (`W/k/late_when.py`, nine runs):** 24 to 39 of them always in the same 7 to 10 seconds (second 265 to 275 of the shown pictures), whichever the upscaler and size; the next most in one place at 325 to 335, 0 to 21, which is most of the
  difference between runs. In the first, log 548 has the main thread at about 36 ms per picture for seconds. That stretch is known (log 408): its time is spread over many systems, without one cause. So what is left on this walk is the processor in one or two places, and a few late pictures more or less between single runs say little.
- **The beach on the Mac, ASR and the game's FSR 2 compared (`W/k/smoke.sh`):** coarse dots in flying sparks, small dark spots and flat smoke just after loading are there with both, so they aren't the new upscaler's.
