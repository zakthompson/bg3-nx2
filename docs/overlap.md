# The next update during the drawing (`BG3_OVERLAP`)

**State, 2026-12-27: the crash's cause is removed, which cost most of the gain.** Before that, `BG3_OVERLAP=11` gained 0.65 ± 0.09 ms per frame in Act 3
on the console (handheld clocks, walking, logs 242, 243, 245, 249), but the game crashed in two of those four walks. With the fix (see "The crash")
three of three walks ended regularly (252 to 254; 253 with the sides swapped). The gain there: 0.21 ± 0.13 ms, late pictures 2.7 instead of 4.5%, 3.2 instead of 3.8,
1.7 instead of 4.8. Off unless `BG3_OVERLAP` is set. `1` runs stably and gains nothing.

Where the gain went: GameThread stands still until it is known what is seen (about 15 ms after the signal), and only then waits for the physics and the scripts'
garbage: from "goes on" to the sync 2.0 ms instead of 0.1, in frames over 35 ms 2.8. `27` (11 + 16) clears those groups with the game's own function
while the drawing still looks for what is seen, and does other jobs meanwhile. Not measured on the console yet.

Nearly all of the gain comes from the animations beginning early. The update itself still hardly meets the drawing.

**What it could gain in Act 3, calculated** from the 250 whole frames of log 230 (walking, held at 30, handheld clocks), if the next update began
as soon as what is seen has been looked for (`142608e70`):

| The update may run beside the drawing up to | average | slowest quarter | frames over 35 ms, of 250 |
|---|---|---|---|
| as it is now | 34.5 ms | 40.8 | 84 |
| 3.5 ms of its own work (`ecl::CharacterManager`, `9`) | 31.8 | 38.0 | 45 |
| 5.5 ms | 30.4 | 36.4 | 36 |
| 7 ms | 29.9 | 35.6 | 27 |
| the drawing's end (`11` stops at about 11 ms) | 29.7 | 35.0 | 26 |

These are upper bounds: nothing is lost to both sides sharing cores and memory. With 2 or 4 ms lost, 37 or 53 frames are over 35 ms in the last
row instead of 26. An earlier, much smaller estimate counted only the systems before `ecl::CharacterManager`.

The idea: GameThread updates the level, lets the drawing start, and then waits (or helps) until the last job of the drawing has ended, on the
console about 13 ms of each frame. It could begin the next update in that time.

## Why it can't work with the animations in their place (`1`)

- The animations of the characters that are seen are jobs in the group at `147d200c8`, which begins only after the group at `147d200c0`,
  which holds the last job of the drawing. See "Two groups, one function".
- Systems at the start of the update go through what those jobs marked as changed. The first is `ecl::spatial_grid::UpdateSystem`, the fifth
  of 317 before `ecl::CharacterManager`; then picking, items, `ls::AnimationBlueprintSystem`, `ecl::animation::EventDispatchSystem`.
- So GameThread has to wait for the animations, and they wait for the drawing. Measured on the Mac with the drawing made slower: beside the
  drawing the update ran 0.00 ms, in 0 of 1778 frames.
- Without that wait it does overlap, but systems miss changes, and the lists of animation events could be used from two sides at once and
  crash. That is concluded from the code and the watcher's notes; no run has shown it.

## Two groups, one function

The jobs of two groups have the same function, `14249bbe0`. `BG3_TURNS=1` now tells them apart ("animations in ..."). Measured on the Mac in
the game's own order (600 frames, Act 3, walking and turning; the numbers are for both reports together):

| Group | Jobs per frame | Begun before the last job had ended | Set up to begin after |
|---|---|---|---|
| `147c09dc8`, opened by the update | 133 to 137 | 80823 of 81062 | nothing |
| `147d200c8`, more jobs that those of the first add | 14 to 21 | 0 of 10472 | `147d200c0` |

- The 22 or so jobs that log 57 of the console shows from 3.8 ms on fit the first group: that report leaves out every job that begins after
  GameThread goes on, so it can't show the second group at all. On the console itself the two haven't been told apart yet.
- The field at +8 of what `1438ee2a0` gets is a list of the groups before it (read in the code, and seen). It is copied to +0x268 of the new
  group, which is also put into the list at +0x250 of each of those. `14249b830`, which lets a group begin, turns back if one in +0x268 is in
  use and not done; a group that is done calls it for all in its +0x250. With the field set to 0 nothing let the group begin any more, and the
  game stood still while loading.
- With `BG3_OVERLAP=1` it stays so: 0 of 7810 jobs of `147d200c8` began before the last job had ended (300 frames). While GameThread waits for
  a group (`142492000`) it does take any job of the same or a more urgent queue, also recording jobs (`142450da0`: 1.1 per frame, 1.7 ms).
  That isn't why the wait was so long, but it would matter once the animations begin earlier.

## Could the animations begin earlier

What the jobs of `147d200c8` write and a job of the drawing had read, by the job that read it last. Measured with the watcher on the Mac,
Act 3, characters close by, walking and turning: 3 frames, each with another third of the memory, so together all of it once. 5963 times 8
bytes. "Ends at": where that job ends on the console, 0 the signal, 1 the last job (log 58; the end there is 16.4 ms).

| Read last by | 8-byte words | Ends at | What |
|---|---|---|---|
| `1424e8540` | 4447 | 0.38 | positions, and probably the bones (`1424a6b30`, `1424e0e40`, `142495a80` write them) |
| `142930ff0`, looks for what is seen | 579 | 0.53 | positions |
| `142608e70`, `1428a16e0`, the drawing thread at the start | 104 | 0.52 | bounds, marks |
| `1423b0ab0` | 9 | 0.58 | one position |
| `142450da0`, recording | 54 | 0.91 | position and bounds of a few objects, by `147416900` and `1423a6320` |
| `142490ff0`, the last job | 767 | 1.00 | the list and the marks "has moved" (`14222e470`), which it empties |
| `14249bbe0`, the first group | 3 | - | counters |

- So there is a point: after the groups 58, 70 and 00 of each view, at 0.53 on the console, about 99% of it isn't read any more, apart from
  the last job's list.
- That list has to be emptied before the animations fill it again, or what moved in the new frame gets lost. GameThread can do the last job
  itself at that point, as `BG3_OVERLAP=2` does.
- What is left is about 63 words, half a KB a frame. In 7 other frames, each a third or less of the memory, 20 to 90 words that were read
  late at all, there also by `142884800` (`147416900`, `142888450`) and `1423aae30`. Without a copy these objects can be in two places in
  one picture. A copy would have to be made where `1424988b0`, `142494340`, `142495a80`, `142496c40` and `1424e0e40` write, and be read at five
  places: `147416900`, `142888450`, `1423a6320`, `1423aae30`, `1423b1de0`.
- What it could gain on the console is only calculated: at most the 0.66 ms before the update, which include the wait for these jobs, and
  the systems before `ecl::CharacterManager`, of which those with a known time take 2.5 ms together (log 65; part of that is on other threads, and about 180 small systems have no time). GameThread would be missing in the
  recording for as long.
- The watcher doesn't see the driver's memory. If these jobs write bones straight into a buffer of the graphics chip that changes with the
  frame, it wouldn't show up here.

### `BG3_OVERLAP=9` and `11`: the animations early

GameThread waits for those groups, does the last job itself, lets the animations begin (with the group before them taken out of the list for
that moment), waits for them and runs the update. With `9` it waits for the rest of the drawing before `ecl::CharacterManager`, with `11` only
before `ecl::AnimationUpdateSystem`. No copy of what the recording still reads.

It used to stand still in the city. Three causes, all removed:

1. The drawing thread waits for the last job's group itself, and a group wakes only one of those who wait for it.
2. `142492000` does other jobs while it waits. When it came back from one, the drawing had ended and cleared its groups, and nobody woke it.
   So GameThread only looks whether the drawing's groups are done, and does no jobs meanwhile.
3. The last job itself waits with `142492000`, for the group with what was seen (`147d209a0`), which it closes first. GameThread, running it early, took on
   another job there, and that was the last job in its regular turn. So it ran inside itself, counted the group down twice (to -1), and the outer one
   waited for ever. Now GameThread begins with it only when nothing else is left in that group.

With `9` the Mac then ran about 16,000 frames in the city; before, it stood still within about 1,000 in every run. `kill -USR1` makes a
game that stands still list these groups (`bg3_overlap_tell`).

What the watcher says about the systems against the late jobs of the drawing (3 frames, some of it while still loading, so little to go by): 408 of 457
systems share nothing with them. `ecl::CharacterManager` and the transforms share only the place of an object, five or six words, which the recording
reads (`1423aae30`, `142884800`). `142397410` reads what `1425fc8d0`
writes, but in the game's own order the two already run at the same time (399 times in the 250 frames of log 230). `ls::VisualSystem` and `14309c200` share
things only with loading jobs, which run beside them in the game too.

### The crash

The sync (`142491510`), where GameThread waits for the drawing, also waits for three other groups: `147d200b0` (the step of the physics), `147d200b8`
(what comes after it) and `147d200d0` (two jobs that collect the scripts' garbage, `145e84cd0` and `145e84d50`). The update adds their jobs
(`14293eed0`, `1429304f0`, `1427d4d80`), the next drawing begins them.

The game's function for waiting (`142492000`) does two things: it waits, and it clears the group. Until a group is cleared it counts as begun, and
what is added to it runs at once (`142931b30`). `BG3_OVERLAP` holds the sync back, and so the clearing. The update then added its garbage jobs to a
group that still counted as begun, and they ran while the same update used the scripts.

Seen on the Mac: GameThread crashed in `ecl::CharacterManager` in script calls (`14237e240` twice, `1421b7b40` once), and once a worker thread in the
collecting job (`1421af690` > `14229fa70`). A probe showed that GameThread makes new objects in just the two states in which the workers collect; it
caught no two of them at it at the same moment. The console gives no address, so that its crashes are the same is only likely.

A first repair only waited for the three groups before GameThread went on early. **That wasn't enough:** two of three walks on the Mac still crashed. Now
it also clears them, with the game's own function and in the sync's order. The report counts the jobs that the update adds and that are now kept
for the drawing. In the city that is eight per frame, six for the scripts and two after the physics; before, each of them ran at once. `tests/overlap_test.c` fails with the waiting alone.

With the groups cleared, five of five walks on the Mac ended without a crash: about 25 minutes with `BG3_OVERLAP=11` always on, nearly 1,600 frames in which
things moved before the drawing was through. With the waiting alone two of three such walks crashed within five minutes.

## Settings

    BG3_OVERLAP=1               the variant described here
    BG3_AB=overlap:20           in turns with the game's own order, every 20 s ([ab] lines with BG3_SHOW_FPS=1)
    BG3_OVERLAP=9, 11           the animations early (see above): being tested
    BG3_OVERLAP=2, 3            only for measuring: moving objects can be in two places in one picture
    BG3_OVERLAP=4               only for the watcher
    BG3_OVERLAP_SLOWER=<ms>     only for tests on the Mac, with BG3_TURNS=1: up to two jobs of the recording at a time sleep first

## How it works (`runtime/src/overlap.c`)

1. GameThread signals. The thread that draws gathers its inputs (clock, camera, what changed), opens all groups of jobs and adds the last
   job, about 1 ms later. Until then GameThread waits.
2. GameThread goes back to the start of its loop. There the game would wait for all of the drawing (`142491510`, "sync"). Only its first
   wait stays: for the animations.
3. The update runs up to `ecl::CharacterManager`, the first system that moves something that is drawn. There GameThread waits for the
   drawing, does what was held back, and goes on as the game would.
4. It never signals before the last drawing has ended, so no more than two frames are on their way, as in the game.

If something isn't as expected, a frame runs in the game's own order: in menus, while loading, or if that system wasn't in the last frame.
If any of the places it changes in the code does not hold the expected instructions, nothing is changed.

## What was meant to run during the drawing

The start of the loop with the clock, and the systems before `ecl::CharacterManager`: input, the game's rules on the client's side, lists of
the interface, sound, picking under the cursor, items. Held back until after the drawing: the rest of the sync, the jobs that move lamps and
particles on (`142492880`), and two queues of calls that other threads left for GameThread (`142af9670`, and the loop's own through
`142af96a0`; these run before the next signal). What is held back is kept in a list in its order; more than 32 has never been seen, and would wait
for the drawing instead of getting lost.

## What both sides share

Found with the watcher (`BG3_WATCH`, `platform/mac/watch.c`, `tools/watch.py`), which write-protects memory in single frames and notes who
reads and writes what (lines `last` also name the drawing's last use of each 8 bytes and its time, of 1000). About 20 frames in Act 3,
standing, walking and turning.

| Shared | Who | What is done |
|---|---|---|
| Positions, bounds, lights, camera | the recording reads them; `ecl::CharacterManager` and later systems write them | the update waits before that system |
| The game's clock (`147d9deb0`) | recording jobs read it late; the loop's start sets it | ten places read a copy made at the signal |
| Lamps and particles | their jobs run before the update's systems | held back |
| Marks "this component changed", events | the animations' jobs of `147d200c8` write them; 13 early systems use them | GameThread waits for those jobs first, which ends the overlap |
| The scripts' states | jobs of `147d200d0` collect garbage in them; the update runs scripts | GameThread waits for those jobs first and clears their group |
| The physics scene | the physics job steps it during the drawing; picking and view checks ask it | the physics library's own read/write lock, and GameThread waits for the step and clears its group |
| Calls left for GameThread (mostly frees) | any thread | held back |

## What is known

Measured on the Mac, Act 3, walking and turning:

- 11 minutes with `BG3_OVERLAP=1` always on, on top of `tree-rate` with `BG3_QUICK_LOADS`, `BG3_QUICK_CLOTH` and `BG3_UI_EMPTY`: 59829
  frames, 44226 of them by the new way, no crash; nothing was held back twice, nothing found no room. The pictures looked right. As the update
  hardly met the drawing, this says little about how safe a real overlap would be.
- In turns every 10 s, with slower recording: 18.57 ms with it, 18.37 without (12 turns each). No gain.
- Before the wait for the animations was in: 14.64 against 15.41 ms in one run, 12.94 against 12.51 in another. That shows no gain either.

Read in the code: the group's order; that no flags are lost at the places changed; that the held-back functions take one argument and give
nothing back; that the physics is guarded by its own lock.

Only suspected: what exactly would go wrong without the wait.

## What is still open

- `ecl::movement::MSIdleSystem` and `ecl::steering::SSSteerSystem` (0.83 ms on the console together) shared nothing with the drawing or the
  animations in the frames watched. Whether they could run on their own during the drawing hasn't been looked at.
- The watcher saw about 20 frames, no fight, no dialogue, no loading and no change of level. It sees 8 bytes at a time, not the stacks or the
  driver's memory, and the game runs much slower while it looks, which changes who meets whom.
- One write of job `1423ee570` (`1424988b0`) against an atomic read of the drawing (`142608e80`), seen once or twice, isn't explained.
