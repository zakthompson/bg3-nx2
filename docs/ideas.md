# Ideas for more speed

The goal: a locked 30 fps in handheld mode (33.3 ms per frame), in the end also in Act 3. Nothing is off the table.
"Measured" is from the console's logs. "Guess" is a guess, and says so.

## Settled: Act 3's slow places (read this before looking into them again)

Walking through the Lower City, 84 to 92% of the late pictures fall into 22 to 26 of 185 seconds, at the same places on every walk (logs 343 and 346).

| Is it ... | Answer | Logs |
|---|---|---|
| the size of the picture? | no: as many late pictures at 426x240 (2.6%) as at 640x360 (2.85) | 304, 307 |
| the loading of the next streets? | no: it happens there, but with all loading threads on one core the frames get 0.4 ms shorter at most | 227, 228 |
| one of the game's systems? | no: nearly everything on GameThread takes about a third longer. The interface has 2.2 ms (median) in slow updates, the characters 2.0 | 226, 314, 315, 348 |
| the interface, updated every second frame? | no: it takes messages that exist for one frame only. Only its layout (`145fa9070`) could be left out, about 0.2 ms (calculated) | 348 |
| the ray casts every 10 seconds? | 0.3 points of late pictures at most, in one street only | 333 |
| the game's server, which computes on another core meanwhile? | no: GameThread takes 0.04 ms more per ms of the server's work, 1 ms at most (1497 frames of equal length, each against its neighbours). Without that care it looks like 3.5 ms, as the server gets more done in a longer frame | 459 |
| single long frames? | no: only about one late picture in ten has a frame over 45 ms, against half of them in the end battle | 320, 343 to 347 |
| more processor? | yes: that helps, but isn't allowed for (1100 MHz) | 239 to 241 and the runs at 1200 and 1300 |

So what helps is less work everywhere, such as figures that rest. Tools: `same.py` compares runs over the same stretch of time, `late.py` finds the frames of late pictures (the frame three before the picture). A line `LONG frame` alone
says little: when the queue to the display runs dry and fills again, there is one of 65 ms without a late picture.

## Where the time goes (first room of the Nautiloid, handheld, logs 22 and 24)

Graphics chip, 28 to 34 ms per frame:

| Part | Median | Most |
|---|---|---|
| G-buffer and depth | 9 to 11 ms | 12.4 |
| Compute passes: lighting, fog, FSR 2 (about 3.4) and others | 7.5 to 9 ms | 9.9 |
| Shadows of the sun | 3.3 ms | 5.5 |
| Shadows of lamps | 1.7 to 2.4 ms | 8.3 |
| Other passes | 1.3 ms | 2.1 |

Processor, ms per frame: GameThread 12 to 16, ServerWorker 14 to 16, four workers 5 to 11 each, the thread that draws 6 to 7. Six
cores are 35 to 60% busy at 1100 MHz.

What triangles cost (measured, medians of 138 frames from logs 17 to 25):

| Pass | Million triangles | ms | ms per million |
|---|---|---|---|
| Depth of the main picture | 2.10 | 3.6 | 1.7 |
| G-buffer | 2.11 | 4.2 | 1.9 |
| Velocity | 0.49 | 1.1 | 2.2 |
| Sun shadows | 2.34 | 3.4 | 1.5 |
| Lamp shadows | 1.65 | 2.0 | 1.4 |

The times contain pixels, too, so fewer triangles save less than these numbers say.

So this small room leaves almost nothing over on the graphics chip. In the pool scene the processor is the limit: 17 frames in a
row took 46 to 61 ms while the graphics chip waited (log 25). Act 3 is known for its load on the processor.

## Act 3 (Lower City, measured on the Mac on 2026-12-25; not run on the console yet)

A save of Zak's from the Steam cloud, in a profile of its own: `BG3NX_PROFILE=mac-act3 tools/run_mac.sh <seconds> -continueGame`.
`tools/list_saves.py` lists all saves by level. One place near Sorcerous Sundries, walking about; a crowded square is still to come.

| | Nautiloid | Lower City |
|---|---|---|
| The game's own code, samples of 1 ms per frame | 7.7 | 19.3 |
| of these ServerWorker, a single thread | 1.2 | 7.6 |
| GameThread | 2.0 | 4.2 |
| Workers (high and low) | 3.2 | 6.3 |
| Memory of the whole program | 6.15 GB | 9.29 GB |

- **Memory:** the console has 8.9 GB, of which the Nautiloid takes 7.2. So Act 3 is about 1.4 GB too large (calculated).
  On the Mac, giving back what the game's allocator has freed brings 9.29 GB to 8.56, and low textures with a graphics limit of
  2 GB to 8.24 (one run each, still growing slowly). The console can't give anything back in pieces yet; the start "Memory test"
  tells which way works there. `platform/os/pieces.c` (`BG3_PIECES=1`) is the layer for it: large ranges of addresses that get
  memory in pieces of 2 MiB when the game's allocator announces their use, and lose it again when it gives them back. On the Mac Act 3
  loads and runs with it: 4.48 GB in pieces, 98% of that in use, 9.03 GB for the whole program. It costs no time (7.12 and 6.75 samples per frame, without it 7.09 and 6.72). On the console the Nautiloid
  runs with it; Act 3 loaded, then the graphics driver got no memory although 780 MiB were free (`console-queue.md`, logs 27 to 30).
- **How much it would be on the console** (calculated from the Mac, parts that only the Mac has left out): the game's allocator holds
  4.48 GB in Act 3 in pieces; on the Nautiloid it holds 2.38, for which the console gives 2.77 and about 0.4 in gaps today. The
  other parts are nearly the same, so Act 3 needs 7.2 + 1.3 = about 8.5 GB. The first estimate, 1.4 GB too much, counted MoltenVK's
  shaders (over 0.5 GB) and the Mac's larger pages for 48,000 small file pieces.
- **About 1.5 GB of the Nautiloid's 7.2 on the console have no known owner:** the game asks for 1.75 GB of graphics memory, and
  with all other known parts that makes about 5.7. The monitor's line "memory, MiB" now splits it up.
- **Why it is tight:** the game asks for 8 GB of memory and a graphics card with 4 GB of its own on a PC. Here both share 8.9 GB.
- **The server's thread** does six times the work, on one core. But it doesn't hold up the picture: it ticks by itself, 30 times per
  second, and measures how long the last tick is ago. A tick in Act 3 takes about 15 ms on the Mac, so the console will hardly
  manage 30 of them. No function takes more than 5% of it: half of it is hundreds of small systems, `142af88a0`
  (`tools/profile.py --tree-from 142afc770` shows them). `BG3_SERVER_US=66666` makes it 15; on the Mac the picture stays at 60 frames per second either way.
- **The graphics chip** has less to do than on the Nautiloid: 0.7 to 1.0 million triangles in the main picture instead of 3.4, and 1.4
  to 2.9 million in the sun's shadows.

How other games were brought to this console is in `research-ports.md`.

## What fills the memory in Act 3, and what could go

From a snapshot of the running game on the Mac (Lower City, low textures, memory in pieces; `tools/heap.py`): 4514 MiB in pieces, 4381
of that announced by the game's allocator.

| Part | MiB |
|---|---|
| In use by the game | 3784 |
| of that blocks up to 1 KiB | 1498 |
| 1 KiB to 1 MiB | 1476 |
| larger ones | 811 |
| Free blocks inside pages that are partly used | 207 |
| Ends of pages into which no block fits | 141 |
| Free spans that still have memory | 212 |

- **The allocator wastes little.** The last three rows can't be avoided entirely, and there is no single setting that would bring more than
  part of the 212 MiB.
- **No kind of object stands out.** The most frequent one takes 45 MiB, then it goes on evenly through hundreds of kinds.
- **Two maps of where people can walk** take 225 and 140 MiB. They lie in two pools of fixed size, which the game takes at its start (`14338cf90`, `14338d280`) and fills from the level's files, packed there with LZ4. 40% of each is one entry repeated, but in pieces so small that only
  51 MiB would be free if whole blocks of 64 KiB were shared.
- **Little is there twice:** pages of 4 KiB that are zero 268 MiB, one repeated pattern 255, copies of another page 153. All of that is scattered.
- **It compresses well:** a sample of 114 MiB in units of 64 KiB shrinks to 35% with LZ4. On the Mac packing one takes 47 us and unpacking 13.

**What is used at all** (`BG3_TOUCH`, Lower City on the Mac, about 30 s standing and 90 s walking; in units of 16 KiB, MiB):

| Block size | Used | Not used |
|---|---|---|
| up to 1 KiB | 1044 | 606 |
| 1 KiB to 1 MiB | 776 | 927 |
| 1 to 16 MiB | 175 | 250 |
| the two maps for walking | 55 | 313 |
| other large ones | 80 | 0 |

1726 MiB lie in units of 64 KiB of which nothing was used; those pack to 31% (every eighth tried), so about 1.1 GB could be saved. While walking into new
streets 10,000 such units were used for the first time within 45 s, 14 MiB per second. Fetching them back would cost this much
unpacking plus a fault each, if the console let the program handle faults at all, which it doesn't. The two maps alone looked like
the simplest first step (they aren't, see the table below): 259 of their 368 MiB weren't used in units of 64 KiB and pack to 16 MiB, so about 240 MiB saved for about 1000
fetches in those 45 s. In units of 2 MiB, as our pieces are, only 70 MiB would go.

| Idea | Gain | State |
|---|---|---|
| A cache for streamed textures of 384 instead of 640 MiB (`BG3_TILE_CACHE_MB`) | 263 MiB wherever textures aren't at their lowest (measured: logs 28 and 29) | built, default on the console. The game means to choose by the size of the graphics memory, but takes the console's chip for an integrated one and then counts only heaps that aren't the chip's own. There are none, so it assumes 4096 MiB and takes 640 |
| Smaller still | measured on the console in Act 3: room for at least 236 instead of 24 MiB more of the game's memory while walking (logs 75 and 77, other runs) | in the starts for Act 3 with all savings. The cache is one image of 144 instead of 418 MiB. On the Mac in Act 3 (lowest textures, one short walk) 128 looks the same as 384 and doesn't upload more: 3350 and 3354 million texels since the start. Not a default before a longer look |
| Take what hasn't been used for long out of memory: packed with LZ4, or on the card | see below; the largest there is | not possible unnoticed: the console doesn't pass faults on to the program (log 37). What is left is to do it where the game's functions for one kind of data are known, such as the two maps |
| Swap for chosen data: the two maps for walking (368 MiB, 259 of them unused on a short walk) packed in memory or on the card, fetched by the functions that read them | about 240 MiB (calculated) | put aside. `BG3_TOUCH_WHO=140:240` lists who uses them (Mac, Act 3, loading and a minute of walking): 70 functions, 20 of them both maps, many in the middle of finding a way; each would have to fetch first. In Act 3 both pools were used to the last MiB, so there is no free end to do without either. 0 to 11 MiB are in use within 0.3 s. Smaller textures give about as much for far less. The card is fast enough on average (0.33 ms per 64 KiB read, so 220 blocks per second while walking are 7% of the time), but 30 reads in one frame would take 10 ms, so better packed in memory. |
| Large textures without their finest level (`BG3_SLIM_TEXTURES=1024`, `vk_slim.c`) | 102 MiB on the Mac in Act 3 after loading, 390 to 288 MiB with the same number of textures; about 200 on the console after a longer walk (calculated from log 77). In Lae'zel's scene on the Nautiloid images take 647 instead of 801 MiB, all graphics memory 1168 instead of 1424 (Mac, one run each); by the list of such textures 349 MiB at the end of the scene (calculated) | **default on the console since 2026-12-28**: at the tightest moment of the same walk through Act 3 946 and 782 MiB were free, without it 632 and 544; late pictures 3.3 and 2.6% against 3.2 and 3.3% (logs 360 to 363). Lae'zel's scene, the helm and the crash play on the Mac. Faces filling the picture look the same but for a trace of skin texture. A layer before the driver makes such an image half as wide and high and moves all levels by one; the game knows nothing of it. `TextureDetail` is at its lowest already |
| Nearly all memory in one region, small requests from its beginning and large ones from its end (`blocks.h`) | in Act 3 700 MiB were free but in pieces too small for the graphics driver; against the console's allocator on the Mac 6 instead of 1 more blocks of 64 MiB fit | built, default on the console |
| No memory behind the addresses of the game's x86 code, 86 MiB | none that way | tried on the Mac, crashes at once: the first 4 bytes of each function there say where its translation is (`rt/src/engine.rs`, `publish`), and 374,746 functions leave hardly a page free. Packed four times closer, by `(address - start) / 4`, it would take 22 MiB (65 less, calculated); that needs a new translation, two more instructions per indirect call, and all functions at multiples of 16 |
| Say the same graphics budget whatever is free | 28,816 blocks become 290 when memory is low (Mac); on the console the graphics chip can cache them again: 55 against 600 million triangles per second | built |
| Graphics memory in blocks of 64 instead of 256 MiB (`BG3_VK_BLOCK_MB`) | with the smaller texture cache 452 MiB on the Nautiloid: 1728 to 1276 MiB (measured on the Mac) | built, default on the console. The game's allocator (VMA) asks for half when a block is refused, so nothing in the game is changed. Empty now: 54 instead of 203 MiB |
| The usual limit for graphics memory in Act 3, instead of 2048 MiB | none in memory (2012 and 2002 MiB), but 290 instead of 12,186 allocations; only large ones can be cached by the console's graphics chip | built: starts 1 and 2 have the usual limit again. The lower one only drove the game over its budget, where every little thing gets memory of its own |
| Let images that aren't needed at the same time share memory | none | the game does so already: 52 MiB of images in a block of 32 |

## Frames that take too long

| Idea | Gain | State |
|---|---|---|
| Wait for uploads without locking out the thread that draws (`vk_wait.c`) | 34 to 43 of about 95 long frames per log end together with such a wait | **default on the console** (`BG3_ASK_FENCES=1`): held at 30 in Act 3, walking, 2.7 instead of 3.8% of the frames over 45 ms, nothing over 35 (six runs, half of them with the sides swapped, logs 222 to 238). Pictures late on the screen: 5.2 and 5.7%, within chance. Nothing to gain without the cap or on the Nautiloid |
| Send uploads along with the picture (`BG3_MERGE_UPLOADS`) | none: 32.3 against 30.7 ms on average on the console, as many long frames (log 36, two turns each), but not held at 30. Held at 30, 12 of 31 long frames wait about 20 ms midway behind five or six uploads (log 35) | off; to be compared held at 30 (starts 3 and 4) |
| Keep the better orders of models in a file (`order_cache.c`) | 10 s of a core after each loading; our thread was among the four busiest in a fifth to a third of the long frames (logs 35, 36) | built |
| Fewer submissions per frame: our frame counter has one of its own | one place of 8 | open |
| One queue for everything (`vk_one_queue.c`) | none: 2.4% of frames over 45 ms, against 0.9 to 1.4% | tried; reconsider with the wait above |
| Keep the wheel of actions instead of making it anew each time it opens | the picture stands still for 90 to 300 ms each time (log 356) | tried, no gain. It is the interface's own work (Noesis), spread over the whole library; the largest function takes 6%. The game's interface files know `PreloadState`, which prepares a page ahead and is used for dialogues only. Used for the wheel whenever it closes (a changed copy of `Mods/MainUI/GUI/StateMachines/Controller.xaml` beside the packages, which the game takes instead of its own) the longest frame at opening is 15.0 instead of 20.7 ms on the Mac and at closing 19.0 instead of 14.6 (medians of ten, one run each, much scatter): shifted rather than saved. **On the console nothing is gained: median 101 instead of 102 ms** (logs 359 and 358, 12 and 10 openings standing in Act 3), and three openings took 225 to 322 ms. So the time probably goes into what happens when the page is put into the picture, not into making it (concluded, not measured). The buffer covers it outside fights. Left: hiding the page instead of taking it out, which needs changes in the game's program |
| Pool scene: find out what the threads compute | up to 28 ms in 17 frames | profiler written (`BG3_PROFILE`), not run on the console yet |

These counts are from the times at which the game hands its frames over. It can hand over two at once and then wait for twice as
long, while the screen shows them evenly. `vk_fps.c` now counts when the chip is done with a frame. On the Mac with the driver's
model that left no frame over 45 ms, where the old way counted 1 to 3%. How many are left on the console isn't known yet.

## Processor (what Act 3 needs most)

| Idea | Gain | State |
|---|---|---|
| Collect the Lua scripts' garbage only when there is some (`lua_lazy.c`) | measured on the Mac: 17% less time in the game's own code, ServerWorker 28% less | **default on the console**: 0.69 ± 0.14 ms standing, 0.26 ± 0.25 walking (log 147). Before that: together with `vk_wait.c` slightly worse on the console (28.9 instead of 28.4 ms); nothing alone. In Act 3 the rounds take 3.8 to 5.1 ms of processor time per frame over all threads (log 139) |
| Search for groups of things: fetch the coming ones ahead | **nothing** (log 90: 27.29 against 27.30 ms, 48 pairs of turns) | tried and taken out again (commit 8e2195c has it). The four functions take 1.7 ms of 28.3 on the main thread (log 91), 0.8 of them in their loop. The lists hold no empty groups; in three of the four functions they have only 1 to 9 entries (Mac, Act 3), so there is little to fetch ahead, and in `142739b20`, with 105 entries each, it doesn't show |
| Better translated code: ordered memory accesses | functions that synchronize threads take 24 to 26% of the time in the game's own code, the ordered accesses in them about 9% (Mac, both levels; the profiler only knows groups of 16 bytes) | first step built: the way for unaligned addresses moved to the end of the function, one instruction and one jump less each. `LDAPR` had been ruled out here because it might overtake a locked instruction before it; that was wrong for the instructions we use (`CASAL`, `SWPAL`, `LDADDAL`: Arm's memory model orders everything after their store). In log 78 the samples at or right behind ordered loads are 6.9 of the main thread's 29 ms in the game's code, 3.9 on the server's thread and 2.1 on the workers, cache misses included, so that is the most it could save. Built: `BG3_QUICK_LOADS=1` turns every `LDAR` into `LDAPR` while loading, so a load no longer waits for the stores before it; x86 allows just that. `=2` also makes accesses in large functions plain when they are over 1 KiB from a `CMPXCHG` or `PAUSE`, at the risk of rare hangs. **Measured on the console** (logs 84 to 86): 1.1 ms of 27.1 with `=1`; the 0.2 more with `=2` are within the noise (two identical runs: 0.2 apart). `=1` is on in every start. The translator now does both by itself (`LDAPR` always, the second with `SE64_JIT_TSO_NEAR=1`), and can then leave out three instructions per access: 22% of the time in the game's code is in functions that get a quarter to a half shorter by that. That image (`bg3-near.nxi`) saves 0.7 ms more standing, just above the noise (log 88), and nothing in long walks (35.7 against 34.6 ms, logs 92 and 93); the usual one stays standard |
| Better translated code: a call's return address without a constant from memory | at most 0.45 ms on the main thread, 0.35 on the server's (log 100, by instruction) | each call loads the address it returns to twice from constants behind the function; in code that seldom runs that is a cache miss of its own. The 16 bytes with such a load take 2.3 times the time of the 16 bytes before them. Three instructions with the number in them would do. It moves every place that our hooks sit in, so only together with other changes to the translator |
| Ask for memory before the game's loops over the kinds of entities get to it | none: log 111, -0.08 ± 0.21 ms standing, +0.17 ± 0.33 walking | tried, stays off: `BG3_FETCH_AHEAD=1`. The three loops do take 1.3 ms per frame on the main thread (log 100), but having the data asked for up to four kinds ahead changes nothing that can be measured. Passing over kinds without anything for the query in our own code, too: nothing either (log 144, -0.11 ± 0.26 walking, taken out). **Don't try these loops again** |
| Better translated code: flags, repeated address calculations, inlined calls | flags: under 1%, not worth it. The others: not measured | open |
| Put the functions that run most next to each other in memory | little | not built: 90% of the samples (log 139) are in 811 KB of 64-byte lines, half of them in 44 KB, and 95% in 28 pages of 2 MiB. Another order of functions leaves the number of lines as it is, and so few pages are no trouble |
| Replace hot functions of the game by our own ARM code | guess: large for a few | open; needs the same profile |
| Let the game's server think less often (`server_tick.c`) | measured on the console, docked: 2.4 ms of 42.6 with 150 ms between two ticks | `BG3_SERVER_US=150000`: 6.6 instead of 11.4 ticks per second (it wants 30 and doesn't get there). Not a default: how people and scripts react hasn't been tried |
| Fewer or simpler people in the crowds of Act 3 | measured on the console, docked: 1.7 ms of 41 in turns, about 3 ms between two runs | the game's setting `DynamicCrowds=0` takes all passers-by away. Not a default yet |
| Animate far people only every second to fourth frame and keep their last pose in between | animation is 13.6% of the game's own code in the first room (measured on the Mac), surely more in a crowd | the game has a number for it, 0, 3 or 6 by the setting `AnimationLODDetail`; 12 together with the next row's 0.05 gained nothing in Act 3 on the Mac (19.0 instead of 19.3 samples). Our own way is built (`BG3_PEOPLE_RATE`, `people_rate.c`) and gains nothing standing in Act 3 once people beyond 30 m are left out (log 77): 35 of 45 figures rested, the frames took as long. The workers do that work, and the main thread is what holds up the frame. **In battles GameThread does wait for them (2.7 ms per frame): for figures that no view has (`40:6`) 2.5 instead of 3.7% late pictures in turns (logs 290 to 293). Those who play in scenes only rest 10 s after they have begun to (`BG3_PEOPLE_CAST=300`), because scenes wait for them. A default since 2026-12-28: end battle 0.9% late pictures instead of 2.6 to 3.5 (logs 321, 330 to 342), walking in Act 3 2.0 and 2.2 instead of 3.5 to 6.6 (320, 343 to 347).** |
| The same for cloth (`BG3_CLOTH_RATE`, `people_rate.c`) | measured on the console, docked: 1.1 ms of 31.3 standing in Act 3 (`0:2,15:4,25:10`); walking not clear yet. Cloth holds up the main thread for 1.7 ms standing and up to 3.5 in stretches with walking (log 65) | built. On the Mac only one piece moves per frame while standing at the start of Act 3, on a companion 11 m from the camera, and 1 to 8 while walking. So near figures have to take part to gain anything while standing. Filmed on the Mac at every second frame: no cloak hangs behind, but a leg shows through one now and then for 0.1 to 0.2 s; at every third frame more often. So the starts say `6:2,15:4,25:10`, which leaves close-ups as they are |
| The visible points of cloth four at a time (`BG3_QUICK_CLOTH`, `cloth_mesh.c`) | **measured on the console:** about 1 ms walking (34.18 against 35.52 ms and 33.75 against 34.69, logs 92 and 93) | about three quarters of the work on cloth isn't the simulation but `1424801f0`, which moves the points of the visible mesh along and works out a frame of three directions for each, one number at a time. Replaced by our own code for four points at a time; same result to 1 step of 32767 in the test, 106 instead of 387 ns per point on the console. On in every start |
| Fewer, longer steps in the simulation of clothes (`BG3_CLOTH_STEPS`, `cloth_steps.c`) | GameThread waits for the longest piece, 1.9 ms per frame in the end battle; half of that is the simulation, and pieces that rest between make 2, 4 or 8 steps at once instead of 1. Upper bound (clothes almost still): 4.9 instead of 7.1 to 8.0% late pictures (log 274) | **on**, one step at a time: GameThread waits 0.95 instead of 1.84 to 2.19 ms in the end battle (log 284), as if the clothes stood almost still; with two 1.26 ms (283) and 5.0 instead of 6.8% late pictures (276, 277, 281, 282). No difference walking in Act 3 with two |
| Don't let the main thread wait for cloth: take its result a frame later | at most about 1.2 ms walking: with quick cloth the item has gone down to 1.24 ms (0.77 standing, log 94). `phx::PhysXSceneClothSolverUpdateSystem` was the largest item on the longest way through the update while walking, 2.74 ms against 0.87 standing (log 82, before quick cloth) | idea. Cloth would trail the body by a frame; whether one sees that depends on whether it is simulated relative to the figure or in the world. To be read in the code first |
| Slot search in `14653fc40` (called by `146638430`) | at most about 0.3 of its 0.67 ms | looked at: for each thing it goes through a list of slots of 112 bytes for the oldest one. No safe and simple change found; left alone |
| Move the distance from which the game itself switches people off (there since its Patch 3) | unknown | found for passers-by (the system at `1439f1c60`, whose switch is `DynamicCrowds`): they appear within 30 m of a player and go beyond 34 m. The 34 m are the number 1156 (34²) at `1b76154`, which only this system uses as such, so `BG3_SET=1b76154=f400` would make it 20 m; the 30 m (900 at `1b75ea4`) are shared with 8 other places. The system itself takes 0.2% of the processor time, so only fewer people to animate and draw can gain something. The other people of the level have no such distance; see `people_distance.c` below |
| A faster processor clock | measured docked, standing in Act 3: 10 ms of 42 at 1523 instead of 998 MHz | put aside (Zak, 2026-12-25): at most an option for docked play later, once heat and power are measured; not for handheld mode. Work goes on at the normal clocks. The test stays in the code (`BG3_CPU_TEST`, `BG3_AB=clock:30`), but not in the list of starts |
| People beyond a distance not drawn (`people_distance.c`) | measured on the console, docked, when they weren't moved either: 1.0 ms of 42.9 at 30 m | `BG3_PEOPLE_DISTANCE=30`. **They must be moved now and then:** never moving them stopped the story on the Nautiloid (Lae'zel's scene waits for them), so `people_rate.c` does it seldom. Only the way along the ground counts, or the view from above, about 50 m up, would leave out everyone, the party as well. The check of the lists follows pointers for 9400 entries per frame, which may cost part of the gain (suspected). `ecl::activation::CullingSystem` turned out to have nothing to do with it |
| Start the longest drawing job first (`hold_first.c`) | measured on the console, docked: 1.0 ms of 38.4 | `BG3_HOLD_FIRST=1`; changes only the order of what is ready. Not a default yet. Since the second shadow map is split up, its parts are ready 2.5 ms (standing) to 3.4 ms (walking) before a thread takes them (log 95), but starting them first gains nothing now: walking +0.5 ± 0.3 ms, standing -0.1 ± 0.4 (log 96, turns of 3 s). Stays off |
| Culling that begins sooner | not known yet; splitting the longest recording job (`142884800`) would give 0.7 ms at most (simulated from log 97) | the drawing section takes 10.1 ms standing and 12.1 walking (log 95; 24 before the shadow maps were split up). Nearly everything waits for `1424e8540`, which is done only after about 7 ms while walking and takes about 5 of them itself (log 97), on whichever thread it runs. Other jobs run inside it make up about 0.6 ms; it doesn't wait (logs 98 and 99), so it computes. At what, the next profile must show: the older ones missed much of what runs while all cores are busy. Ruled out as the only cause: the culling (`145e84df0`) waiting for a thread, and the lock of the occlusion test following the end of `1428a16e0`. `BG3_TURNS=2` and `tools/timeline.py` show single frames |
| Several threads record the sun's second shadow map (`shadow_parts.c`), index buffers looked up without a lock (`vk_index.c`) | measured on the console, docked: 4.9 ms of 37.5, both together | `BG3_SHADOW_PARTS=5`, `BG3_QUICK_BIND=1`. Not a default yet |
| Less per recorded draw: the driver's commands in cached memory (`tools/patch_driver.py`), sets bound only for the stages in use, mutexes tried for before a thread sleeps (`quick_lock.c`) | measured on the console, Act 3 (logs 481 to 489): -4 to -8% (the chip must not cache that memory, too: it crashed while loading, see logs 492 to 523), -2.5%, -4 to -5% per draw; the locks alone 0.42 +- 0.26 ms per frame | on by default |
| Less per recorded draw: what the next draws need fetched ahead; the game's own locks tried for longer | measured: nothing (logs 478 to 480, 489) | taken out again |
| Test the level's boxes against a view sixteen at a time (`quick_boxes.c`) | 1.2 ms per frame in Act 3 (measured, log 64: 30.7 instead of 31.9 ms) | `BG3_QUICK_BOXES=1`, not a default yet; same result to the bit. Since log 104 views with 17 planes go the fast way, too: 1.1 ms less processor time over all threads, nothing to be seen in the frame time. One box around each sixteen would decide half of the groups (counted on the Mac), but the game changes about 4 of 355 lists per frame, with 15% of all boxes, and one would have to know when. Splitting the tests over several threads: at most 0.5 ms in `1424e8540` to share out (log 103) |
| Send binds to the driver only once a draw follows, and none twice | nothing | counted on the Mac in Act 3: of 8580 binds per frame none binds what is bound already, and only about 330 (4%) are replaced before a draw. Not built |
| A larger table of models in `depth_pass.c` | nothing | 371 of 16,384 places taken, 1.00 looked at per draw (Mac, Act 3) |
| Let GameThread's update of the next frame overlap with the drawing of the current one | Act 3 walking: 34.5 to at best 29.7 ms on average (calculated from log 230, an upper bound). **Measured with `BG3_OVERLAP=11`:** −0.65 ± 0.09 ms (four walks), late pictures 1.2 instead of 3.8%, 3.3 instead of 5.8% and 1.8 instead of 7.1% (logs 242, 243, 249), in the end battle 6.1 instead of 12.7% (246, one run). The first variant, `1`: nothing | off, as the game crashed in two of four walks on the console. The cause found on the Mac is removed (jobs that collect the scripts' garbage ran beside the update that added them), to be shown on the console. Nearly all of the gain comes from the animations beginning early; the update still hardly meets the drawing (`docs/overlap.md`) |
| Put the hot functions that the translator still builds the slow way onto its direct way | they are 1,781 of 375,228 functions, but 9.7% of the samples in the game's code and 12.4% on GameThread (log 60); Act 3 standing 29.0 instead of 31.3 ms (log 77) | **done, default** (ef99de4); the largest are PhysX's ray through its tree `1457399c0` and `14758ecd0` |
| Step the physics once per frame instead of twice (`physics_step.c`) | walking in Act 3 the job's work is roughly 3 ms per frame over all threads (samples of log 226), so perhaps half of that; more in battles, where GameThread waits for it (suspected) | `BG3_PHYSICS_STEP=2`, `BG3_AB=physics`. In the end battle on the Mac at 30 fps the engine takes 0.71 instead of 1.17 ms per frame over all threads (7169 and 7213 frames in turns); two battles without a crash, bodies looked right in the pictures. On the console (logs 261 and 262, sides swapped): 2.2 ms less per picture both times, late pictures 4.7 instead of 15.5% and 11.1 instead of 23.6%. **Default on the console.** Walking in Act 3 it changes nothing (263 and 264, swapped: 0.3 ms less and 0.3 ms more). The game steps by 1/60 s, up to three times per frame, so a slow frame makes the next one slower |
| Uploads of groups of repeated things along with the picture (`uploads_along.c`, `BG3_UPLOADS_ALONG=1`) | peaks when the camera jumps: on the console 50 of the 87 updates over 30 ms in the end battle had this system in them, with 6 to 40 ms (log 260) | works on the Mac (11 instead of 341 updates over 12 ms in 60 jumps), and on the console (10 instead of 105 updates over 30 ms, log 269), but there it brings no fewer late pictures: 6.9 and 7.8% with it, 6.4 and 7.8% without (logs 267 and 268); off. The same way might serve the loading threads, whose uploads hold up the thread that draws; not tried **On since 2026-12-27: with the larger causes gone, 1.6 instead of 2.0% late pictures and 0.96 instead of 1.74% of the frames over 45 ms (logs 296 to 299)** |
| No record for the maker's statistics when somebody goes down in a battle (`ecl::GameAnalyticsSystem`, on GameThread) | 5 to 28 ms in 20 of the 87 longest updates of one battle (log 260), nothing in all other frames | `BG3_NO_RECORDS=1`: the system returns at once. Read from its code: it does nothing but put the record together and hand it over. Built and tested as a piece; the console comes next |
| Leave out the loop in the UI at `145fb402b` that compares every item with a list that is empty (`ui_loop.c`) | about 0.5 ms on GameThread while walking (calculated from log 78) | `BG3_UI_EMPTY=1`: while the list (`+0xf2c`) is empty the collection counts as empty, a way that the game's code has itself. Its cost is now in the small functions that fetch and drop an item |
| Give GameThread's systems more threads | little: the systems form nearly one chain, as each that only GameThread may run waits for all before it (`143b55820`); GameThread waits for almost nothing (0.2 of 5.1 ms on the Mac) | not worth it; making single systems cheaper is. `BG3_SYSTEMS=1` measures them all, start 15 |
| Another order for the update's systems | **0.5 ms at most** of 13 by what the systems say they use, 3.3 if those that may use anything used nothing (both calculated from log 142, 432 systems) | the second number is an upper limit that can't be reached: what the 57 systems that may use anything really use isn't known. One of them matters alone, the interface (`14240e980`), 1.06 ms at most: that is what `BG3_CLOTH_BESIDE=2` goes for (**0.82 ± 0.23 walking, log 143; 0.68 ± 0.26, log 144; default**). After it GameThread's own work is the limit, 8.6 ms |
| Fewer characters per frame in `ecl::CharacterManager` (`143736e70`), the longest system for GameThread only, 1.5 ms | not known | looked at, not built. `143736eb0` goes through about a dozen queries, several of them about news of one frame, and calls some hundred small functions; the time is spread over all of them (0.2 ms its own). Leaving out characters would lose news |
| Run some of the update's systems only every few frames | log 112: 0.56 ± 0.14 ms standing, 0.94 ± 0.31 walking | default on the console (1.4 ms together with GameThread first, log 113): `BG3_SLOW_SYSTEMS=3`. Two of the three could miss what was added or removed while they were left out; fixed, one of them (picking) replaced by `MSIdleSystem`. Most other systems take components that exist for one frame only |
| Leave out some of the update's systems only in frames that are late already (`BG3_LATE_SYSTEMS`) | 51 instead of 84 of 250 frames over 35 ms with 2 ms less (calculated) | **measured, no gain** (logs 232 to 235, sides swapped): −0.08 ± 0.18 ms. Three systems, 1.7 ms together. The interface (1.3 ms) can't be left out blindly: 20 of its 29 sub-steps need news of one frame. Off |
| PhysX builds its search trees more slowly (`tree_rate.c`) | 2.6 ms per frame in Act 3 (measured, log 62: 30.6 instead of 33.2 ms) | `BG3_TREE_RATE=4`, not a default yet. PhysX steers towards a number of steps per tree (`14573a180`) and would undo it, so that number is multiplied too. A factor of 16 saves no more (2.0 ms, log 63). Open: walking, fights |
| Let GameThread go on before the drawing's commands are recorded | rejected | The recording reads the positions and materials of the scene's objects themselves, not copies (read in the code), and GameThread changes them |
| Larger pages for memory and code | none | measured on the console: they are large already |
| Prefer the threads that hold up the frame. The game gives up on priorities at the start (`nice()` range too small) | log 114 with the six threads that make the frame: 1.4 ± 0.2 ms standing, 2.9 ± 0.3 walking, half as many frames over 35 ms; log 110 with GameThread alone: about 0.65 | default on the console: `BG3_PREFER=GameThread,main,WT/High/WT_0,…`. Loading and the server get what the frame leaves |
| Wake the game's workers sooner: the thread that wakes them goes first, and a waiting job wakes one that sleeps instead of one that works | log 145: up to 4 ms per frame a worker sleeps though a job is ready | built and measured, no gain (logs 147 to 149): the gaps shrink by 40%, the frame doesn't, as it waits for other jobs. Out again. Don't try again |
| Let only one or two threads load at the same time while walking | 0.4 points fewer frames over 33.3 ms (calculated from log 149) | not built: more than one is busy in only 6.6% of the frames, and what is put off costs the same later |
| What is hidden behind other things (Masked Occlusion Culling), written natively | 0.8 ms of processor time per frame on the drawing threads (log 139); two to three times as fast on the Mac, same answers | no gain on the console (log 146: +0.24 ± 0.26 ms walking, −0.21 ± 0.15 standing). Out again |
| Cheaper sound: the engine (Wwise) computes on a thread of its own | about 7.5 ms of processor time per frame, 2.2 of it the room reverb (`AkRoomVerbFX`; log 139, Act 3, all threads added up) | not built. Nothing in the frame waits for it as far as known, so it would leave more to loading and the server and save battery, not shorten the frame by itself |
| A higher clock for the processor | 1523 instead of 1100 MHz would be 38% | last resort (Zak, 2026-12-26): only if nothing else brings the last few frames, and not to be run before asking again. The console reports a range of 115 to 1702 MHz, so steps between are probably possible (all rates seen are multiples of 12.8 MHz; none between has been tried). Calculated roughly from log 49 for a frame of 32 ms in handheld: 1200 MHz 2 ms, 1300 MHz 3 ms, as long as the graphics chip isn't the limit |
| The same, measured for its effect only (Zak, 2026-12-27; `BG3_HANDHELD_CPU`, logs 239 to 241) | Act 3 walking, held at 30, handheld clocks: 1100 MHz (nine runs) 34.5 ms on average, 31% of the frames over 35 ms (25 to 37), 3.8% over 45; 1190 MHz (one run) 34.0, 24%, 1.7%; 1292 MHz (one run) 33.7, 20%, 1.1% | not a default. The clock alone wouldn't lock 30 there: with 17% more, one frame in five is still too long |

## Graphics chip

| Idea | Gain | State |
|---|---|---|
| Go below the game's lowest detail: `ModelDetail`, `DetailDistance` and `InstanceDistance` | none from `ModelDetail`: at 0.3 instead of 0.5 fewer draws but more triangles, the same time (log 157), and nothing gained on the Nautiloid (log 170); below that worse | `DetailDistance` is the smallest size on the screen that is still drawn: 0.016, 0.018, 0.02. No gain for the processor from 0.05 in Act 3; triangles not compared yet. `BG3_SET` changes such numbers while the game runs |
| Fewer lamp shadows | none | the four extra shadow maps of log 64 are not lamps but parts of the sun's second map, which our own `BG3_SHADOW_PARTS=5` makes. Lamps take 0.2 ms per frame on average, as the game draws them anew only rarely |
| Leave out of the sun's maps what throws no shadow into the picture (`sun_reach.c`) | on the Mac 17 to 55% of the second map's things, by the direction of view; measured on the console, docked: 1.2 ms of 28.7 standing at the start of Act 3, nothing at a second place where hardly anything was left out | `BG3_SUN_REACH=40`, in the starts with all savings. In very open places shadows more than 40 m away can be missing; from about 85 on the picture stays the same |
| The same for the sun's shadow maps: leave out what is behind other things as seen from the sun | the maps cost 2.2 ms per frame standing and 1.5 walking on the Nautiloid (log 188); 36 to 44% of their large triangles go (Mac). Act 3: 12% | on by default (`BG3_UNSEEN_SUN=1`), together with the row below: 0.48 ± 0.18 ms standing, 0.23 ± 0.29 walking (log 189), less than the triangles promise. The shadows stay the same |
| Leave out what has no pixel in the picture, found by the graphics chip itself | **Nautiloid: 1.4 ± 0.3 ms per frame walking, 1.7 ± 0.2 standing (log 184); Act 3: nothing (logs 178, 182)**, handheld clocks, only things of 3000 triangles or more | built (`unseen.c`, `unseen_box.c`), on by default since logs 183 and 184, but only while the graphics chip is what the game waits for. Up to 16 boxes around each thing left out are tested in every frame, so it is back after about two frames; walking on the Nautiloid more than 200 of 230,400 pixels were missing in 0.5% of the frames. If that is ever noticed: test the boxes after the depth pass and draw what can be seen in the same frame under conditional rendering, which the console's driver has (NVK, `VK_EXT_conditional_rendering`; not tried); another pass, and the game's draws would have to be repeated |
| Leave out what is hidden behind walls | nothing more to be had by switching it on: the game does it | it uses the library Masked Occlusion Culling in its SSE4.1 version (`147589000` to `14759ae00`): 1.5 to 1.7 ms of processor time per frame over all threads (measured on the console, log 60). Standing in Act 3 it takes away about 40% of the picture's draws and triangles: roughly 920 draws with it and 1,516 without, 2.2 and 3.7 million triangles (counted on the Mac, one place). The shadow maps don't change with it |
| Hidden pixels rejected in whole blocks (ZCULL) in the main picture, too (`BG3_DEPTH_CULL=1`, `depth_cull.c`) | not measured yet | the driver keeps its table from one pass to the next only for depth images that nothing but drawing can write to, and the game's allow copies (usage 0x27). So the G-buffer pass begins without the table that the depth pass filled. Seen in Just Cause 2's port (kierandevv/Just-Cause-2-Switch-2, MIT), which leaves that usage out. Built, off by default; helps the graphics chip only, and pixels, not triangles |
| Keep shadows of what doesn't move, and draw only the rest anew | guess: 2 to 6 ms, more with many lamps | open; best next step |
| Throw away triangles that can't be seen in a compute pass, once for depth and G-buffer | Doom Eternal: up to 5 ms; AC Unity: under 10% in the main picture | open; first count on a captured frame how many would go |
| Depth pass only with large things, the rest straight into the G-buffer | **at most 1.14 ± 0.04 ms of the chip's time standing and 2.47 ± 0.61 walking in Act 3** (log 199, everything left out); what can be had of it without changing the picture: Act 3 0.46 ± 0.05 standing, 1.33 ± 0.43 walking (log 212), Nautiloid 1.22 ± 0.04 and 0.65 ± 0.15 (log 217) | built, on by default on the console (`depth_pass.c`, `BG3_NO_ZPRE=3`): only what the next pass draws with its own depth. Nothing reads the depth in between |
| Leave out of the shadows what would cover only a few of their pixels; limit the lamps redrawn per frame | guess: the peaks of up to 8 ms | open |
| Simplified shadow models also where textures cut holes (`shadow_model.c`, `BG3_SHADOW_HOLES`) | Act 3 on the Mac: walls, roofs and ground were 2.3 of 3.1 million triangles in shadow maps and kept their full models. Now 2.47 million in all, 2.0 instead of 2.4 in the far map; calculated about 1 ms on the console | built, on by default; seams of the texture stay as they are, which limits it |
| Don't lose simplified and sorted models | the game unmaps memory once it has written a model, and the check then gave up on the model for good: 312 instead of 541 models left after two minutes in Act 3 | fixed: memory stays mapped until it is freed |
| The sun's near map only every second frame | under 1 ms: 140 of 1136 draws in Act 3 | not worth it |
| Far shadows of the sun only every second frame (`BG3_FAR_SHADOW=2`, `vk_far_shadow.c`) | **end battle at 480p: 1.41 ± 0.26 ms of the chip's time per frame on average, 1.6 ± 0.6 in its heavy views** (log 432) | on by default since then, but only while the graphics chip has too little time (`bg3_chip_busy`: from 90% of a frame on, until below 75), as what moves throws a shadow that moves half as often. It lay unused for days: on the console it never recognized the map, because the game rounds the sizes of its constants up to 64 bytes there (256 and 576 instead of 224 and 544). Works with `BG3_SHADOW_PARTS` now. The game moves this map by whole texels, so the earlier one is kept and three numbers of the light's matrix corrected |
| Ambient occlusion only close up (`BG3_CORNERS=2`, `corners.c`) | **1.27 ± 0.23 and 1.57 ± 0.26 ms of the chip's time per frame, 1.6 to 2.6 ± 0.6 in heavy views** (logs 431, 432) | on by default: only in conversations and scenes, and docked. From the high camera shade gets a little brighter and flatter |
| Smoke, fire and magic shaded for 2x2 pixels at once (`BG3_EFFECTS_RATE=2`, `vk_effects.c`) | **0.73 ± 0.26 ms of the chip's time per frame on average, 1.7 ± 0.5 in the heavy views of the end battle** (log 433) | on by default, only while the graphics chip has too little time: flames get a little grainy. Hair and glass, in the same pass, stay sharp. 4x4 saves 1.07 ± 0.19 and 2.2 ± 0.5 (434), but flames fall into blocks (435) |
| Fewer rounds of the physics' solver (`BG3_JOINT_ROUNDS=4`, `joints.c`; the game asks for 10 to 20) | **none: −0.05 ± 0.15 ms per frame, 3.0 ± 1.8 points more frames over 35 ms** (end battle, log 440) | off. The solver's rounds are 31% of the physics by samples, but spread over the workers. What the physics works on all the time are chains on the living: a mind flayer's face has four of 11 parts, a tiefling's tail is one of 8; the dead do go to sleep (`BG3_AWAKE_LOG=1`) |
| Fewer rounds only for large heaps of bodies with joints (`BG3_JOINT_WORK=2000`) | **at the helm of the Nautiloid 33 late pictures instead of 387** (logs 441, 445; one run each) | on. The game asks for 64 rounds for the fallen there; small islands keep all their rounds. |
| Textures that a scene asks for ahead of time a level coarser (`BG3_TILES_AHEAD=2`), places for 256 instead of 64 pieces on their way (`BG3_TILES_AT_ONCE`), and 256 instead of 128 per frame to the graphics chip (`BG3_TILES_A_FRAME`) | scales at once in 5 of 5 runs with it, in 2 of 6 without it, else after 2.0 to 2.1 s (Lower City, 453 to 465); with 256 per frame as well 6 of 6 (466 to 471) | on by default. Not frame rate but what Zak minded most |
| A faster way back from the texture library's own coarsening when its cache is full | none | the game has it turned off (limit -1) |
| No god rays, no bloom | none: −0.18 ± 0.23 and +0.15 ± 0.24 ms (log 431) | they stay on |
| Coarser versions of the figures from nearer on | none | counted in the end battle on the Mac (`BG3_INDEX_STATS=1`): figures are 1.17 of 3.35 million triangles in the picture's passes and 0.47 million in shadow maps. With distances for the levels of detail of 0.25 and 0.1 instead of 0.5 (`ModelDetail=1`, `BG3_SET=1b7531c=f…`) still 1.05 and 1.04: the game's figures have no coarser versions that would help. Making our own would save 1 to 1.4 ms (calculated); positions of figures are computed anew in every frame, which makes it much work |
| Lower error limit for the simplified shadow models: 160 instead of 40 mm | 0.3 of 1.7 million triangles, about 0.4 ms (calculated) | open |
| Simplified models in the main picture, too, for what is far away | guess: 2 to 4 ms; the chip is limited by triangles | dropped, calculated twice: in shadow maps an error of 10 mm saves only 10% of the triangles. With as much error as a pixel covers at the distance of each visible thing (360p; Mac, a minute of walking; only the shape, without normals and textures, so really less) 19% of the triangles in the picture would go on the Nautiloid and 16% in Act 3; with half a pixel 9 and 10%, with two 31 and 20%. Agreed limit: a third |
| A cheaper upscaler: Arm ASR or Snapdragon GSR 2 | guess: 1 to 2 ms | open; see below |
| Another render size | measured with handheld clocks while walking in Act 3: 853x480 instead of 640x360 costs about 3 ms per frame (6 ms of the graphics chip's time) | 480p with FSR 2 is the aim (Zak); the game has no render size that follows the load by itself, none was found among its names |
| The render size follows the load | measured with handheld clocks while walking in Act 3: 31.6 fps between 360p and 480p, against 32.2 at fixed 360p and 29.2 at fixed 480p | works (`render_size.c`, logs 158, 159, 161); a change costs one frame about 7 ms. Not the default yet. Docked with 600p is being measured; earlier acts are still to be measured |
| A cheaper FSR 2: its largest pass reads 35 points for each of the output's 921,600 pixels, 16 of them of the picture before | FSR 2 takes about 4.2 ms at 480p with handheld clocks, this pass 2.2. **5 filtered reads instead of 16: 0.22 ± 0.05 ms standing, 0.35 ± 0.38 walking** (log 194); 0.6 to 0.9 had been estimated, so neither the reads nor the arithmetic are what limits it | on by default (`BG3_QUICK_FSR=1`, `vk_fsr.c`). 5 instead of the other 9 reads isn't worth it |
| Render the eight pictures for a save's preview smaller | about 0.1 of the 0.58 s that a save takes (calculated: eight times about 26 ms of waiting for the graphics chip, log 383) | open; all eight are needed, with fewer the preview gets dark |

## Radical

| Idea | Gain | State |
|---|---|---|
| Frame generation: draw 20 to 30 pictures and calculate those in between | would help the processor, too; the game is mostly turn-based, so the delay hurts less | open; costs graphics time that isn't there yet |
| Game logic and picture in turns: draw from the state before while the next is worked out | hides peaks of the processor | open |

## Upscalers, for picture quality (looked into on 2026-12-25; nothing run yet)

- **DLSS: maybe.** The game's Linux version contains it, and NVIDIA has a native ARM library. It needs a driver function
  (`VK_NVX_binary_import`) which Mesa has but the console's driver was built without. So: rebuild the driver, stand in for a part
  of NVIDIA's own driver, and load the library. Nobody seems to have done it. Estimated at 2 to 3.5 ms, about like FSR 2: it might
  look better, but wouldn't be faster. No NVIDIA file may be in this repository; the player's own copy would be used.
- **Nintendo's own: no.** No public way to it was found.
- **Arm ASR, Snapdragon GSR 2: yes.** Both may be shipped. Quality from 640x360 is unknown.
- **Times (from NVIDIA's guide, scaled to this chip):** about 2 to 2.5 ms for DLSS's older models at 720p, nearly 5 for the newest.
- **First step:** provide the 15 functions with which the game calls DLSS ourselves. It would then hand over all that an upscaler
  needs, and any of them could be put behind that and compared with FSR 2.

## A buffer of finished pictures (built 2026-12-26: `BG3_BUFFER`, `vk_buffer.c`)

Held at 30, a frame that takes 38 ms was seen as a stutter even if the ones before it took 25: the pacer in `vk_bridge.c` starts its clock again after a late frame, so time saved is lost.
Now the system's window is asked for 30 per second (`nwindowSetFrameRates`) and nobody sleeps: each picture stays for two refreshes, finished ones wait, and the game waits only when no
picture is free. With the three pictures that were there already: 4.7% shown too long while walking instead of 7.7, and hardly any too short instead of 5.4% (log 135, measured on the screen). It costs up to 33 ms
of delay for each picture in reserve, which Zak accepts. It can't hide long stretches that take more than 33 ms on average.
Open: the game measures its own frame times for its movements, and those no longer match the even distances on the screen. Whether that can be seen, only a person can tell.

## Work done once, at installation (Zak's question, 2026-12-29)

What takes the space: virtual textures 84.3 of 155 GB, levels and story 15.2, speech 15.0, other textures 13.8, sounds 10.9, models 8.9, the rest 6.9.

| Idea | Gain | State |
|---|---|---|
| The few thousand functions that run most through a real optimizer (LLVM) instead of our direct translator | calculated roughly: 10 to 12% of the time in the game's code, if what is computing gets a quarter faster (a guess). Equal conditions on the Mac (`tools/cpubench`, three runs): translated code takes 1.4 times as long as native code for vectors and indirect calls, 1.6 for a hash map, 2.3 to 3 for small direct calls, 1.0 where memory is the limit. In Act 3 (logs 408, 486, 487) 40 to 50% of the time seems to be computing and the rest waiting at single places, mostly for memory; estimated from how samples pile up, corrected with made-up data, as the plain number (about 20%) comes out at half of the truth | **being tried (Zak, 2026-12-29).** For half of the main thread's samples it takes 55 functions, for 75% 251, for 90% 910. First on the Mac with some of them: time against today's translation. Our hooks sit in some, those stay as they are. Must fit the decision that the Switch translates by itself: at most a longer first start, or a part made once by us can't be shipped (it is the game's code) |
| The same without LLVM: teach our own translator to write less (one instruction for a comparison with zero and its jump, one alignment check per pointer instead of one per access, fewer copies, cheaper calls) | instructions that needn't be there carry 16% of the samples in the game's code on GameThread, 14% on ServerWorker, 15% on the job threads (log 486). An upper limit: the processor does many of them beside others, and a sample often waits for the instruction before | **low priority: a few tenths of a millisecond expected.** The comparisons (2.4 to 3.5 points of that) gain nothing: the Cortex-A78C runs CMP or TST with the jump behind it as one operation (LLVM's review D94457, after Arm's guide). A translation without most of the alignment checks has been measured: 0.7 ms standing, nothing walking (logs 88, 92, 93). Our own code for the main thread's search loops, too: nothing (log 144). An alignment check can only be left out if the way for unaligned addresses goes on in a copy of the block that has them all. Still preferred to LLVM: it works for all 375,000 functions, stays fast on the Switch and needs no second translator (the 60 hottest functions are only 44% of the samples and use 215 kinds of instructions). Every place our hooks sit in moves, so all in one go |
| Fewer objects in the levels: take out decoration without a role in the crowded parts of Act 3, or join what stands still into larger models | not known; unlike smaller textures it could help GameThread and the recording of draws, which are what is late | **put aside (Zak is on the fence, 2026-12-29):** a script can't tell decoration from what can be thrown, opened, walked on or used as cover. Also against it: leaving small things undrawn (`DetailDistance`) gained nothing for the processor. First count what the slow stretch consists of. Joined pieces must still fade when the camera is behind walls |
| Virtual textures without their finest level | space: up to about 60 GB (calculated: the finest level is three quarters of a texture's pixels); speed: next to nothing | put aside (Zak, 2026-12-29): perhaps a "small install" later; blurrier close up, above all docked |
| Faster loading through better compression | small: the card is waited for in about 20 of the first 135 s (log 499, all threads added up) | the rest is the game's own work |
| A faster processor as a choice in the launcher: normal, 1190, 1292 MHz | walking in Act 3 about 5, 3.1 and 1.6% late pictures (2026-12-27, an older version, docked) | built as "Processor speed" in the launcher (`BG3_CPU_MHZ=1200` or `1300`, rules in `platform/os/clock_plan.h`: never against the system's own slowing down), normal stays the default. Before a release: battery and heat in handheld mode, which only Zak can measure |
