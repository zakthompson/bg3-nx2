# The next update during the drawing (`BG3_OVERLAP`)

**Result: no.** Built in the right order, it runs stably and gains nothing: the update never gets to run beside the drawing. Off unless
`BG3_OVERLAP` is set, and there is no reason to set it on the console.

The idea: GameThread updates the level, lets the drawing start, and then waits (or helps) until the last job of the drawing has ended, on the
console about 13 ms of each frame. It could begin the next update in that time.

## Why it can't work this way

- The animations of the characters that are seen are jobs in the group at `147d200c8`. The game sets that group up to begin only after the
  group at `147d200c0`, which holds the last job of the drawing (`38edcee`): the recording still reads the bones.
- Systems at the start of the update go through what those jobs marked as changed. The first is `ecl::spatial_grid::UpdateSystem`, the fifth
  of 317 before `ecl::CharacterManager`; then picking, items, `ls::AnimationBlueprintSystem`, `ecl::animation::EventDispatchSystem`.
- So GameThread has to wait for the animations, and they wait for the drawing. Measured on the Mac with the drawing made slower: beside the
  drawing the update ran 0.00 ms, in 0 of 1778 frames.
- Without that wait it does overlap, but systems miss changes, and the lists of animation events could be used from two sides at once and
  crash. That is concluded from the code and the watcher's notes; no run has shown it.

It would take a copy of the bones and positions of the last frame for all that the recording reads, so that the animations needn't wait.

## Settings

    BG3_OVERLAP=1               the variant described here
    BG3_AB=overlap:20           in turns with the game's own order, every 20 s ([ab] lines with BG3_SHOW_FPS=1)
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
reads and writes what. About 16 frames in Act 3, standing, walking and turning.

| Shared | Who | What is done |
|---|---|---|
| Positions, bounds, lights, camera | the recording reads them; `ecl::CharacterManager` and later systems write them | the update waits before that system |
| The game's clock (`147d9deb0`) | recording jobs read it late; the loop's start sets it | ten places read a copy made at the signal |
| Lamps and particles | their jobs run before the update's systems | held back |
| Marks "this component changed", events | the animations' jobs write them; 13 early systems use them | GameThread waits for those jobs first, which ends the overlap |
| The physics scene | the physics job steps it during the drawing; picking and view checks ask it | nothing: both sides take the physics library's own read/write lock |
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
- The watcher saw 16 frames, no fight, no dialogue, no loading and no change of level. It sees 8 bytes at a time, not the stacks or the
  driver's memory, and the game runs much slower while it looks, which changes who meets whom.
- One write of job `1423ee570` (`1424988b0`) against an atomic read of the drawing (`142608e80`), seen once or twice, isn't explained.
