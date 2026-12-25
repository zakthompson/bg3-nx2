# Ideas for more speed

The goal: a locked 30 fps in handheld mode (33.3 ms per frame), in the end also in Act 3. Nothing is off the table.
"Measured" is from the console's logs. "Guess" is a guess, and says so.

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

**We can't measure Act 3 yet: there is no save from it here.**

How other games were brought to this console is in `research-ports.md`.

## Frames that take too long

| Idea | Gain | State |
|---|---|---|
| Wait for uploads without locking out the thread that draws (`vk_wait.c`) | 34 to 43 of about 95 long frames per log end together with such a wait | built; being measured |
| Send uploads along with the picture (branch `merge-uploads`) | the uploads that take one of the driver's 8 places: 32 to 34 of about 95 | to be tried again: the Mac's model lacked the lockout |
| Fewer submissions per frame: our frame counter has one of its own | one place of 8 | open |
| One queue for everything (`vk_one_queue.c`) | none: 2.4% of frames over 45 ms, against 0.9 to 1.4% | tried; reconsider with the wait above |
| Pool scene: find out what the threads compute | up to 28 ms in 17 frames | profiler written (`BG3_PROFILE`), not run on the console yet |

These counts are from the times at which the game hands its frames over. It can hand over two at once and then wait for twice as
long, while the screen shows them evenly. `vk_fps.c` now counts when the chip is done with a frame. On the Mac with the driver's
model that left no frame over 45 ms, where the old way counted 1 to 3%. How many are left on the console isn't known yet.

## Processor (what Act 3 needs most)

| Idea | Gain | State |
|---|---|---|
| Collect the Lua scripts' garbage only when there is some (`lua_lazy.c`) | measured on the Mac: 17% less time in the game's own code, ServerWorker 28% less | built, on by default; the console is still to be measured |
| Better translated code: flags, repeated address calculations, inlined calls | guess: 10 to 20% | open; needs a profile of the console |
| Replace hot functions of the game by our own ARM code | guess: large for a few | open; needs the same profile |
| Let the game's server think less often than every frame | guess: up to half of ServerWorker | open; must not change the rules of the game |
| Fewer or simpler people in the crowds of Act 3 | guess: large there | open; the game has a setting `DynamicCrowds`, effect unknown |
| Animate far people only every second to fourth frame and keep their last pose in between | animation is 13.6% of the game's own code in the first room (measured on the Mac), surely more in a crowd | open; FF VII Rebirth does it on this console. Better than removing people |
| Move the distance from which the game itself switches people off (there since its Patch 3) | unknown | open; the threshold is to be found |
| Prefer the threads that hold up the frame. The game gives up on priorities at the start (`nice()` range too small) | unknown | open |
| A higher clock for the processor | 1523 instead of 1100 MHz would be 38% | only with Zak's consent: heat and battery |

## Graphics chip

| Idea | Gain | State |
|---|---|---|
| Go below the game's lowest detail: `ModelDetail`, `DetailDistance` and `InstanceDistance` | guess: 1 to 4 ms, and less work for the processor | being looked into: the game cuts the settings off at 2 (low), so the numbers behind them must be changed |
| Keep shadows of what doesn't move, and draw only the rest anew | guess: 2 to 6 ms, more with many lamps | open; best next step |
| Throw away triangles that can't be seen in a compute pass, once for depth and G-buffer | Doom Eternal: up to 5 ms; AC Unity: under 10% in the main picture | open; first count on a captured frame how many would go |
| Depth pass only with large things, the rest straight into the G-buffer | guess: 1 to 2 of 3.6 ms | open; perhaps the cheapest large test. Whatever reads the depth in between must be checked |
| Leave out of the shadows what would cover only a few of their pixels; limit the lamps redrawn per frame | guess: the peaks of up to 8 ms | open |
| Far shadows of the sun only every second frame | guess: 1 ms | open |
| Simplified models in the main picture, too, for what is far away | guess: 2 to 4 ms; the chip is limited by triangles | open; shadows have them already |
| A cheaper upscaler: Arm ASR or Snapdragon GSR 2 | guess: 1 to 2 ms | open; see below |
| Lower input resolution still | little: triangles stay the same | open |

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
