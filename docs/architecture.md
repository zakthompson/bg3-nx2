# How it works

```
once, at the first start   bg3, libOsiris.so, libBink2x64.so (x86-64)  ->  translator  ->  linker  ->  bg3.nxi
every start                loader + engine + bg3.nxi  ->  the game's code runs, and its library calls go to the runtime
```

The console does both itself. For tests, a computer can make the same `bg3.nxi` with `bg3-aot` and `bg3-link`.

Nothing is translated while playing: that starts faster, needs less memory, and a fault shows up while translating. So every address the game
can jump to must be known in advance. `switch` tables and C++ exception handlers are worked out by analysis; an address that was missed ends the
program with a message that names it.

| Folder | Contents |
|---|---|
| `jit/` | The translator, in Rust. `bg3-aot` translates whole programs; `bg3-link` joins the result into one image |
| `rt/` | The engine: loads the image and finds the target of indirect calls. For the console and the Mac |
| `runtime/` | Loads the game's Linux executables and stands in for the libraries they use |
| `platform/os/` | Linux behaviour that is the same everywhere: descriptors, waiting, memory pages, controller events |
| `platform/switch2/`, `platform/mac/` | What differs: memory, files, threads, display, sound, controllers |
| `tools/` | Scripts for building, testing, fetching the game's files and sending them to the console |

The Mac version is a test harness. It runs the same translated code with the same runtime, so most faults are found
without the console.

## Translated code

Every x86-64 register has a fixed ARM64 register, so translated functions pass values between each other directly.

| ARM64 | Holds |
|---|---|
| `x0`-`x15` | The 16 general x86-64 registers |
| `v0`-`v15` | The 16 XMM registers |
| `x19` | State of the current game thread (`SeCpu`) |
| `x20` | Table used to look up the target of an indirect call |
| `x21` | The game's thread-local storage base |
| `x26` | Table of runtime helper functions |
| `x18` | Never used |

x86-64 guarantees more about the order in which threads see each other's memory writes than ARM64 does. The translator
adds the stronger ordering only to functions that use atomic instructions.

The code expects the game at fixed addresses: `0x140000000` for `bg3`, `0x150000000` for `libOsiris` and `0x158000000`
for `libBink2`.

### The upper parts of XMM registers

x86's scalar float instructions keep the upper part of their target; ARM64's clear it. Keeping it costs an extra
instruction, on which every later use of the result has to wait. `jit/src/lanes.rs` finds out where that isn't needed:
where nobody reads the upper part later, or where it is zero anyway. That removes 71 % of these instructions (150,000 to
44,000). On an M4 the game's total load doesn't change measurably; the console hasn't been measured.

It relies on the System V calling convention: nothing is passed in XMM8-15, nor returned in XMM4-15. `build_aot.sh`
checks this and lists the functions that seem to deviate. For the current game these are 27 that read such a register
on entry and 88 after a call. All direct calls of the 27 were
checked. Most callers don't set the register at all; where one does, it is for its own use, and the called function
overwrites it, or only lets an undefined upper part pass through. Functions that read one
after a call are translated without the assumption. After a game update, look at the list again if it has grown.

The test `unread_lanes_make_no_difference` runs random programs with and without this. After changing the rules, run it
with `BG3_TEST_PROGRAMS=150000` in a release build: a wrong rule for a single shuffle can take that many to show.

### Addresses that must be known in advance

- **Functions:** from the exception tables' list of functions, symbols, relocations, and references found in the code.
- **`switch` statements:** the translator follows the code before the jump to find the table and its length. Where the
  code has no length check, it takes entries for as long as they lead into the same function.
- **C++ exception handlers:** the game brings its own unwinder, which works on the game's stack and then jumps to a
  handler. Each handler is an extra way into its function. A call that comes back with "go to handler H" checks
  whether H belongs to its own function; if not, it returns to its caller with the same message.
- **`longjmp`:** the game's Lua uses it for errors in scripts, even while starting a new game. The place behind each call of
  `setjmp` counts as an exception handler, found through the import table.

### Where the x86 code was: the map of entries

Nothing in the game reads its own code, so the loader leaves that part of each image empty, and the engine puts something
useful there: the 4 bytes at a function's original address are the offset of its translation. An indirect call is then
`ldr w16, [target]; add x16, x20, x16; blr x16`, with no search. Offset 0 leads to a trampoline that searches the function
table, which also covers functions with another calling convention. The addresses that stand for library functions
(`BG3_TRAMP_BASE`) are in such an area too.

- A wrong function pointer crashes at that pointer, as on x86, or ends in "unknown target".
- 35 functions start less than 4 bytes after another one and aren't in the map. `bg3-link` checks that no pointer in the
  game's data leads to them.
- It costs 86 MB, the size of the x86 code. In a small test a call takes 7 to 25% less time when its target is hard to
  predict, and the same otherwise. If memory gets short, going back to the table is an option (`ENTRY_MAP`).
- The translator's own engine, for tests and `tools/cpubench`, uses the table (`--no-entry-map`).

Crash reports look at the bytes before a return address and read them from the file (`bg3_elf_read_code`).

### Network

There is none, but the game's server and client talk over UDP even when one person plays alone, both in this process.
`platform/os/fds.c` has UDP sockets that only reach each other; the console's network isn't touched. Everything else is
refused, so multiplayer and the Larian account don't work.

### Reading the archives

Linux keeps recently read files in memory; the console doesn't, and the game relies on it. For each small tile of a virtual
texture it reads the 1 MB block around it, and comes back to the same hundred or so blocks up to 150 times. It also maps
some 46,000 small files inside the archives, which on the console are reads. `platform/os/archive_cache.c` keeps 160 MB of the
archives in 1 MB slots, filled whole for texture blocks and in parts of 128 KB otherwise. Larger reads go straight to the
card. It gives memory back when little is free. What it does is in the console's log every 15 seconds.

`BG3_CARD_MBPS=90 tools/run_mac.sh 100` imitates an SD card of that speed. The first menu then appears after about 40 s, and
after more than 60 s without the cache (`BG3_CACHE_MB=0`).

### Worker threads

The game makes one worker thread for urgent work and one for the rest on fewer than 8 cores, four of each on 8, six from 10
on. The console has 6 cores for games, but the game is told 8, as on a Steam Deck: the first menu then appears after about
35 s instead of more than 55 s (on the Mac, with the imitated SD card). `BG3_CPUS` changes the number. Thread priorities
stay off, as on Linux without special rights. The console's are strict: a thread that spins for a lock would keep a less
important one from ever letting go of it.

On the console, the system's mode for loading screens (faster CPU, slower graphics chip) is on from the start until there is
little to read and the cores are less than half busy. The log has the clocks. `BG3_FAST_LOAD=0` leaves it out.

`BG3_READ_LOG=<file>` lists every read from the archives. Up to the first level the game asks for 3.5 GB, 2.6 GB of it
distinct, and the cache reads 3.3 GB. Replaying that list with other sizes of cache, blocks and parts gained 3 % of the
estimated time at best.

### Idle workers

A worker without jobs looks at its queues and at the clock over and over for a while before it sleeps. In the first level that
took 17 % of a core on an M4. Whoever reads the clock 32 times in a row less than 4 µs apart now naps for 50 µs in between
(`now_or_nap` in `runtime/src/libc_nx2.c`). `BG3_SPIN_NAP=0` turns it off.

### What the graphics chip spends its time on

On the console, `BG3_GPU_CACHE=0` leaves the game's models out of the graphics chip's cache, as the driver does by itself, and
`BG3_VK_CHIP_ONLY=0` leaves its largest texture in memory shared with the CPU.

`BG3_SHOW_FPS=1` draws the frame rate and the longest frame of the last three seconds in the top left corner
(`runtime/src/vk_fps.c`). The console program does so unless `settings.txt` has `BG3_SHOW_FPS=0`.

`BG3_VK_PROFILE=1` prints the time and triangles of each pass every 10 s, and the gaps between passes (2: also the order; 3: also every draw). The
scene behind the first menu has 11.6 million triangles a frame with the settings that the game picks for a chip it doesn't
know. Depth, shadows and the G-buffer take 17 of its 26 ms on an M4, while pixels cost little. With everything on low it is
9.3 million triangles and 23.5 ms. Low is what `platform/os/first_settings.c` writes before the first start. FSR works too
(`ResolutionUpscaleType` 1 or 2 in `graphicSettings.lsx`), but won't help much where triangles are the limit. The heroes in
that menu always have full detail; whether the game itself is lighter remains to be measured.

For a wrong picture there is `BG3_VK_TRACE=<file>` (`runtime/src/vk_trace.c`). Creating `<file>.go` records the commands of
the next three frames, and `tools/vk_trace.py <file>` lists the passes of one: which images each reads and writes, the
barriers, which images share memory (`=#n`), and reads of images without contents (`!`). If `<file>.go` isn't empty, every
large image and volume is also saved after each pass that writes it (`<file>.N.raw`), and if the folder `<file>.shaders`
exists, every pipeline's shaders go there. The first fault found with it: MoltenVK 1.4.2 loses the memory dependency of
`vkCmdWaitEvents2KHR`, so on the Mac those waits become barriers.

### What we change in the game's drawing
- `runtime/src/tweaks.c` replaces single instructions of the translated game before it starts, for limits that have no setting. An
  entry applies only if the expected instruction is there. `BG3_SUN_CASCADES=1..4`: the console uses 2, the game would use 4.
- `runtime/src/spv_index.c` rewrites shaders that choose between the textures of an array with a branch for each. Only the pass that
  puts together the virtual textures does so: 762 reads in the code become 21. `BG3_INDEX_TEXTURES=0` turns it off. The test
  makes its own shaders (`tests/spv_index`); it needs spirv-tools.
- `BG3_HIDE_WORLD=1` (set on the console) leaves out the world's triangles while the game draws the tall view of the character, as
  in the inventory, whose page covers the screen.
- `BG3_NO_ZPRE=3` (set on the console) leaves out of the depth pass what the G-buffer pass can draw with its own depth: everything solid, and what has
  holes only around the character while those are switched off (`depth_pass.c`). 0.5 to 1.3 ms of the graphics chip's time per frame (logs 212 and 217).
  Grass and flowers are left out too: only the depth pass's shader cuts them out of their triangles by the alpha of their texture, so their G-buffer
  pipelines get twins whose shader does the same (`alpha_cut.c` adds a comparison to the SPIR-V). A twin is used where both passes drew a model with
  the same texture in the frame before. `BG3_PLANTS_ONCE=0` turns this part off, `BG3_DEPTH_LOG=1` counts the triangles of each kind.

### Shaders between runs

The game keeps its own shader cache, but saves it only when it ends in an orderly way. `runtime/src/vk_cache.c` therefore
stores the driver's pipeline cache (`pipelines-0.bin` in the settings folder) whenever it has grown and compiling has
paused, and loads it at the next start. On the Mac this cuts the time to the first menu from about 90 to 30 seconds.

On the console this file isn't used any more (`BG3_DRIVER_SHADERS=1`), because it stays in memory as a whole: the driver keeps its own store on the
card instead, in `sdmc:/bg3-nx2/shaders` (logs 352 to 354).

## Memory on the console
libounce's allocator puts the heap into one large pool, except for at most 128 MiB. Requests with an alignment over
64 KiB never use the pool, only what is left beside it. The game's image wants 2 MiB, and the game's own allocator
32 MiB, so `platform/os/blocks.c` takes regions of 288 MiB without an alignment and cuts aligned blocks from them. The
gaps cost about 400 MiB for 4.3 GiB of requests, and smaller blocks can still use part of that.

`tests/console_heap_test.c` runs libounce's own `malloc.o` on the Mac, with the console's heap size and the requests of a
real session. Anything about console memory can be tried there first.

## Library calls

Each function the game imports gets a small stub that enters the runtime: C library, threads, SDL2, audio or Vulkan.
Vulkan calls go on to the console's driver.

## Models in a better order

The graphics chip computes vertices in batches of up to 32 and shares nothing between batches, so the order of a model's triangles
decides how many vertices it computes twice. `runtime/src/vk_index.c` copies each index buffer of the game some frames after its
first draw, a thread sorts the triangles (`index_order.c`, Tom Forsyth's method), and later draws use the copy: about a fifth fewer
vertices. The Mac went from 18.4 ms per frame to its limit of 60 frames per second.

- Only draws of a whole buffer from its start, which is how the game draws nearly all of its models.
- Only pipelines with lists of triangles, a depth test and no blending. The game's shaders don't use the number of a triangle.
- The game writes through mapped memory, so each buffer is compared with what was sorted before the copy is used, and again every
  now and then. One that changed goes back to the original for good. None has so far.
- A copy goes when the game destroys its buffer. `BG3_INDEX_ORDER=0` turns it all off.
- To measure: write `indices` into `<trace file>.go` (`vk_trace.c`), then give the `.idx` file to `index_order_test`.

## Simplified models in shadow maps

Shadow maps take about half of all triangles, some with only 256x256 pixels. For them `vk_index.c` makes a second copy of a model with
fewer triangles, from the same vertices (`shadow_model.c`: edges collapse in the order of the error they make, open borders stay as
they are). `BG3_SHADOW_MODELS` is the error allowed in millimetres, 40 by default, 0 for none; small things keep to a hundredth of
their size. Only pipelines that read nothing but a position of three floats use them, so models with holes in their textures and
characters, whose positions are packed, cast their full shadows. In the first level 2.7 million vertices become 1.1.

## Smaller copies of the large textures

Each file in `Textures.pak` is one LZ4 block with the finest level of the texture first, so that level is read even though nobody needs it
at 480p. `platform/os/small_textures.c` writes the 6023 textures from 1024 pixels on again without it, into `Data/TexturesSmall.pak`: 3.3
instead of 11.4 GiB. The launcher makes it when it prepares the game (62 s on the console). The game uses it by itself, as it takes a file from
the archive with the highest priority; nothing is patched, and without the archive everything works as before. Then `BG3_SLIM_TEXTURES`,
which leaves the same level out of the graphics memory (`vk_slim.c`), is off, or a second level would go.

`archive_cache.c` also reads the rest of a 1 MiB slot along when somebody goes through a file in small steps (`BG3_READ_AHEAD=0`: not).

## When the game's place in memory is taken

The translation is made for the game at 0x140000000. The console's kernel places its regions at random when the homebrew menu starts,
in about 6 % of the cases over that address (estimated from the layout rules, one of twelve starts seen). Then the whole game goes a
multiple of 4 GiB higher, and `runtime/src/move_code.c` corrects the addresses in the translated code while it is loaded. A normal
start doesn't change the code. `BG3_MOVE=1` forces a move.

Nine numbers in the game only look like addresses; `move_code.c` lists them. After an update of the game or of the translator, make a
second translation 4 GiB higher and compare with `tests/move_code_check.c`. For this version none of 375,228 functions differs.
