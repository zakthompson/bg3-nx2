# The launcher

One page before the game: play, and a few options for those who prefer a better picture to an even frame rate. The plan is in `docs/roadmap.md`.

- `options.c`: the options, and `settings.txt`, through which they reach the game. Tested by `tests/launcher_options_test.c`.
- `page.cpp`: the page, with borealis; `steam_view.cpp`: the one behind "Steam cloud". `main_mac.cpp`: the same on a Mac, to work on it (`tools/build_launcher_mac.sh`).
- `main_switch2.cpp`: the console's side, a program of its own (`tools/build_launcher_switch2.sh`). "Play" has the homebrew loader start the game, as the homebrew menu does. Tried on 2026-12-28: the page, a choice, the QR code and "Play" work.
- `steam_wire.c`: Steam's messages, without any network. Tested by `tests/steam_wire_test.c`.
- `steam_net.c`: the connection to Steam, with libcurl and zlib. `steam_try.c` tries it on a computer without signing in: `clang -std=gnu11 launcher/steam_{wire,net,try}.c -lcurl -lz -o steam_try`. It asks for a sign-in by QR code and got the address for one from Steam (2026-12-28).
- `steam_login.c`: the sign-in and the file it leaves on the card (`steam.txt`: **whoever has it can use the Steam account**). `steam_cloud.c`: the list of saves, and fetching one, checked against its size and SHA-1; it can only read. Both have tests without Steam.
- `cloud_try.c`: lists and fetches saves on a computer that has a sign-in already: `clang -std=gnu11 launcher/cloud_try.c launcher/steam_{wire,net,login,cloud,sync,run}.c -lcurl -lz -o cloud_try`.
- **Tried with a real account on a Mac (2026-12-28):** signing in with a kept key, the list (104 files, 95 saves, 1.8 GB), and the 12 newest files, which are the same byte for byte as Steam's own copies. On the Switch 2, with the key made on the Mac: signing in, the list, "Sync now" (about 8 s for a save), and one of these saves loaded in the game. All 98 were fetched on both (Mac 5 minutes; Switch 2 16 minutes, in two goes, as the first broke off part of the way for a reason that wasn't noted then): the same checksums. Not tried: confirming the code while the launcher's own page shows it.
- `steam_sync.c`: the rules, without a connection (`tests/steam_sync_test.c`): compares the card, the cloud and what both had after the last sync. Deletes nothing on the card, keeps a copy of what it replaces, leaves alone what has changed on both sides.
- `steam_run.c`: a sync with these rules: sends first, then fetches. A save counts as sent only when a new list from Steam shows it with its checksum (`tests/steam_run_test.c`, against a made-up Steam). Tried with a real account: new saves, replacing one, and that nothing else changed.
- `steam_view.cpp`: the worker that does this by itself when the launcher starts, and again every 30 s while there is no connection.
- **The game sends too** (`platform/os/save_sender.c`): 5 s after a save has been closed, 60 s after the start for what was made offline, and before the program ends (at most 40 s). It never fetches: nothing may change under a running game. Tried on the Switch 2 (logs 373, 374): a quick save is in the cloud 21 s after the button, one made just before quitting is sent before the program ends (home screen 7 s after "Yes"), and no picture was late during three sends (standing still on the Nautiloid). Closing the game from the home menu leaves the rest to the launcher.
- **Changed on both sides:** the page says so, and Y asks for one save after the other: this console's, the cloud's, or later. The choice holds for exactly these two versions. The other one is kept in `copies`; if that fails, nothing is replaced.
- **Cloud full:** a save that doesn't fit stays on the console, and the page says so. 
- **What the game deletes by itself** (it keeps 25 quick saves per campaign) is deleted in the cloud, too. Only if all of this holds: the game itself has deleted the file while it ran here (it is noted in `sync.txt.gone`; a file that is merely missing on the card, or a new card, deletes nothing); it is a quick save or autosave by its name (never one the player has named, never Honour Mode's); the cloud still has exactly the version of the last sync. Deleting comes before sending, as it makes room.
- `launcher.txt` beside the settings has a line for each sync and why one broke off; never a token.
- Every session needs a number of its own at the sign-in: without one, a second sign-in ended the first session of the same account (tried with two side by side). Not tried yet: beside Steam itself on a PC.
- The previews of saves aren't in the cloud, so the game shows a black field for a fetched one.
  Of two confirmations by phone, through a separate tool, the first failed for a reason that isn't known. Steam replaces a code after 20 to 25 s when asked about it; one that isn't asked about could still be confirmed within the minute.
- `qrcodegen/`: the QR code library of Project Nayuki, version 1.8.0 (MIT).

For the console it also needs devkitPro's curl and zlib (`switch-curl`, `switch-zlib`); that curl uses the system's own TLS and certificates.

It needs two libraries beside each other in `~/.local/share/bg3-nx2/deps` (or `BG3_LAUNCHER_DEPS`), both at fixed commits:

| Folder | From | Commit | Licence |
|---|---|---|---|
| `borealis` | https://github.com/zakthompson/borealis | `6bd27895d190bf9ae1f34b9fc9da367c195f4edf` | Apache 2.0 |
| `sdl3-brls` | https://github.com/XITRIX/SDL | `cca2894a6791954a1bbe5a5b502c6b6322535c58` | zlib |

## The options

- **Resolution:** "Dynamic Resolution" (the default for handheld and docked) draws at 480, 540, 600, 660 or 720 lines, as large as the graphics chip has time for. It never goes
  below 480: 360 was too blurred on the console's own screen (Zak, 2026-12-30). Every size can also be fixed. How it chooses: `runtime/src/render_size.c`.
- **Button Layout:** "Xbox" (the default) swaps A with B and X with Y, so that a button does what the game's own picture of it says. "Switch" goes by the letters.
- **Processor speed** is for handheld mode only. Docked it is always 1523 MHz, the highest the system gives to games.
- "Distant characters: hidden sooner" (from 20 m) is gone: too aggressive, it looked strange in play.
- A choice in `settings.txt` that the launcher doesn't know any more, such as 360p, counts as the default; pressing "Play" writes the file anew.

## What the options cost

This is older than the sizes above: 360p and "hidden sooner" don't exist any more, and the default was 480p.

Measured on 2026-12-28 on the console at handheld clocks: the same walk through the Lower City in Act 3, seconds 270 to 383, held at 30 frames, one run each and two with the defaults (logs 384 to 390). A picture is late if it stands longer than 39 ms.

| Choice | Late pictures | Frames per second |
|---|---|---|
| Everything at its default of then, 360p to 480p by the load | 1.1 and 2.1% | 29.9 and 29.7 |
| 360p | 2.4% | 29.7 |
| 480p (the default since 2026-12-29) | 3.5% | 29.6 |
| 600p | 23.7% | 27.0 |
| Shadow distance: far | 6.5% | 29.1 |
| Distant characters: always move | 1.8% | 29.8 |

- "Processor speed", measured on 2026-12-29 (docked, everything else at handheld clocks; the same walk from the moment the save is there, about 4,000 pictures, two walks each, logs 525 to 530). Battery life and heat in handheld mode have not been measured yet.

  | Choice | Late pictures |
  |---|---|
  | Normal, 1100 MHz | 62 and 44 (1.6 and 1.1%) |
  | Higher, 1190 MHz | 29 and 31 (0.7 and 0.8%) |
  | Highest, 1292 MHz | 0 and 0 |
- "Distant characters: hidden sooner" (beyond 20 m instead of 30), the same day and walk: 33 and 33 late pictures instead of 62 and 44 (logs 532 and 533 against 525 and 530). In the slowest view alone, a picture takes 1.1 ± 0.4 ms
  less (log 543). It passes the two story scenes that hold up when figures are slowed down too much (logs 541 and 542).
  Together with "Processor speed: Higher" (1190 MHz): 13 late pictures, 0.3% (one walk, log 545).
- "Upscaling: FSR 1" (2026-12-29, handheld clocks, 480p, the same walk): 40 late pictures, with FSR 2 29 (logs 551, 548; one walk each, so no difference). The graphics chip has
  about 3.5 ms less to do per frame, but on this walk the processor is what is late. It can help where the graphics chip is the limit.
- "Upscaling: Arm ASR" (2026-12-29, the same walk, in turns with FSR 2): the graphics chip's time is 25.05 ms instead of 26.42 (log 561). It made the picture go black at times, which came
  from bright light: a value of exactly 1.0 became 65,504 on the way back from the 8-bit picture. Repaired on 2026-12-30.
- "Upscaling: FSR 3.1" (2026-12-29, the same walk, in turns of 3 s with FSR 2, 24 turns each): the graphics chip's time is the same within 0.2 ms, 26.7 and 26.6 ms (log 560). While they take turns FSR 2 does without our quicker shader for it, which
  saves 0.2 to 0.35 ms; so FSR 3.1 costs up to about half a millisecond more than FSR 2 as it is played.
- Docked, 480p to 600p by the load: 1 late picture of 4,039 with the system's clocks, none of 4,040 with the processor at 1523 MHz (logs 549, 550).
- "Ambient occlusion: always" came later and wasn't measured on this walk. In the end battle it takes 1.3 to 1.6 ms of the graphics chip's time per frame (logs 431 to 433).
- 600p and far shadows clearly cost something. 480p perhaps a little: it is just outside of what the two runs with the defaults differ by.
- 360p is no better than the size by the load here: what is late then isn't late because of the resolution.
- That distant characters always move can't be told from the defaults on this walk. In the end battle it can: 0.9% late with fewer updates, 2.6 to 3.5 without (`docs/console-queue.md`).

## The first start

"Play" looks at the game first (`game_files.c`: names and sizes of the 59 files it needs) and says what is missing. Then at `bg3.nxi`:
if there is none, if it is cut short or if another translator made it, the launcher makes a new one (`runtime/src/translate.c`, `rt/`)
and starts the game after it. About 30 s on the console and 1 GB of memory. The program files are compared by SHA-256 before that. Leaving
the launcher meanwhile stops it, and an older translation stays until the new one is complete.
On the Mac: `BG3_LAUNCHER_GAME` and `BG3_LAUNCHER_BIN`, see `main_mac.cpp`.

## Downloading the game

If files are missing, "Play" offers to download them (`game_load.c`; Steam's part is `steam_depot.c`, unpacking `unpack.c`).
It signs in with the key of the Steam cloud, asks for the key and the list of files of both depots, and then fetches the pieces
of the 59 files, about 1 MB each, over 10 connections. A piece is decrypted, unpacked and compared with its SHA-1 before it is
written. A file is called `.part` until all of it is there. `download.bin` remembers which pieces are; it is written only
after the pieces themselves are safely on the card. So a break, a stop or a power cut costs a few pieces at most. After a lost
connection it tries again by itself every 15 s; a full card or an account without the game end it with a reason.

What was found on the way:

- **The console gives a program 12 sessions with the network service, not 24,** and a thread that waits for data holds one. With
  24 or 40 connections the download broke off.
- Speed on the console (docked, Wi-Fi, 30 s each): 8.4 MB/s with 4 connections, 21.7 with 12. The Mac had up to 37 with 20.
  Through the page with 10 connections: 8.7 GB of files in 6 minutes, about 1 h 45 min for all by its own estimate. **All 59 files (155.2 GB) took just under two hours in one go (2026-12-30) and are the same as the installed ones.** The screen stays on; stopping takes less than 5 s.
  `Models.pak`, 8.9 GB, was loaded to its end and is the same byte for byte as the installed one.
- The console's library refuses `pthread_detach` (error 88), and `std::thread::detach` then throws, which ends the program. Threads are joined or kept instead.
- **FAT32 has no files of 4 GB.** If the card refuses one, the four larger files are made in parts, the way the console itself knows (`big_file.c`); files split on a computer are joined when the launcher looks at them. `BG3_SPLIT_TRY=ON` and `BG3_LOAD_TRY=ON BG3_LOAD_SPLIT=ON` try both on a console with the game, on any card.
- **The game's texts in other languages** (`language.c`) are one small depot each, with a folder of its own in `Data/Localization` and a `language.lsx` that names it. The game opens only the folder of the language in that file, so several can lie side by side, though those of Japanese, Korean and Chinese bring a font under the same name. The launcher fetches the folder and changes only the name in the file. The file's size therefore says nothing; `game_files.c` reads it instead.
- **Names with letters outside ASCII** (`platform/os/card_names.h`): the console's file service refuses some and leaves others out when a folder is listed. The game, the launcher and the sync see the real names; on the card they lie in plain letters. A record of the sync from before 0.2.0 forgets such saves, so that they are fetched again. Tried with the real Steam cloud on 2027-01-01: a save with a Japanese name sent, the same byte for byte, and fetched again on the console.
- A file must grow with its pieces. With its full size from the start, the Mac's disk (HFS+) took 21 s to close it.
- Tests: `tests/steam_depot_test.c` and `tests/game_load_test.c` (made-up servers that fail, send rubbish and are cut off). To try it on a console that has the game: `BG3_PAGE_TRY=ON` or `BG3_LOAD_TRY=ON` with `tools/build_launcher_switch2.sh`; both use `bg3-nx2/load-try`. The page's build compares everything with the installed game when it is started once more after the download (`page_try.cpp`).
