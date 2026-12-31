# Building and testing

These steps work on an Apple Silicon Mac. The game runs there, too, in a test harness, with the same engine and runtime as on
the console. How to install what comes out is in the [README](../README.md).

## Setup

1. Install Rust 1.97.0 (`rustup toolchain install 1.97.0`). For console programs, also install devkitPro's devkitA64
   and the [ounce-devkit](https://github.com/ouncebrew/ounce-devkit).
2. Create `tools/env.local.sh` with one line saying where large files go:

   ```
   BG3NX_STORE=/path/to/a/big/disk/bg3-nx2
   ```

   Compiler output goes to `~/.local/share/bg3-nx2` instead; set `BG3NX_FAST` to change that.

3. For the Mac test harness, unpack `MoltenVK-macos.tar` from
   [MoltenVK 1.4.2](https://github.com/KhronosGroup/MoltenVK/releases/tag/v1.4.2) into
   `$BG3NX_STORE/tools/moltenvk-1.4.2/`.
4. To send files to the console, add `export BG3NX_CONSOLE=<its address>:<port>` to `tools/env.local.sh`, and run an FTP
   server on it.
5. If wanted: `brew install glslang` and `tools/get_upscalers.sh`, for the upscalers FSR 3.1 and Arm ASR beside the game's own
   (`BG3_UPSCALE=fsr3` or `asr`).

Scripts use 3 parallel jobs at background priority, to leave the computer usable. `BG3NX_JOBS=8` changes the number;
`BG3NX_FOREGROUND=1` uses normal priority.

## Getting the game's Linux files

`tools/fetch_linux_data.sh` downloads them from Steam with your own account (about 128 GB to download, 155 GB on disk).
It can be stopped and run again. It expects
[DepotDownloader](https://github.com/SteamRE/DepotDownloader) 3.4.0 in `$BG3NX_FAST/depotdownloader-3.4.0/`.

## Commands

| Command | What it does |
|---|---|
| `tools/test_translate.sh` | Compares the translation that the console's version of the translator makes with the usual one |
| `tools/build_aot.sh` | Translates and links the game (about 10 seconds, after the translator itself is built). It reads `bg3`, `libOsiris.so` and `libBink2x64.so` from `$BG3NX_FAST/game-bin` |
| `tools/build_mac.sh` | Builds the Mac test harness |
| `tools/run_mac.sh 300` | Runs the game in it for 300 seconds. `BG3_SHOT_EVERY=5` saves a picture every 5 seconds |
| `tools/pad.sh down ry+` | Presses buttons and moves sticks in the running game |
| `tools/build_switch2.sh` | Builds the console program |
| `tools/build_launcher_switch2.sh` | Builds the launcher for the console; what it needs is in `launcher/README.md` |
| `tools/package.sh` | Puts both together with the README and all licences: a zip for the SD card. It stops if a program carries this computer's folders. The version is in `platform/os/version.h` |
| `tools/console.py code`, `data`, `logs <folder>` | Sends the program or the game's data to the console, or fetches the logs. Load `tools/env.sh` first |
| `tools/test_jit.sh`, `tools/test_platform.sh` | Test the translator and the platform layer |
| `BG3NX_FOREGROUND=1 tools/cpubench/run.sh` | Compares the speed of translated and native code |
| `make -C platform/switch2/probe` | Builds the console check program (needs `DEVKITPRO` set) |

`bg3.nxi`, the translated game, must come from the same version of the translator as the console program. Started from the launcher,
the console makes it by itself when it doesn't fit; without the launcher, send both after a change.

On the console, start homebrew by holding R while opening a game. Opened any other way, it doesn't get enough memory.

## Getting anywhere in the game for a test

`BG3_STORY=<file>` lets a test tell the game's story engine what to do, as the game's own scripts do (`runtime/src/story.c`). The lines of
the file are carried out and the file is deleted; what they gave is in the log under `[story]`. It looks when something happens in the story, so
walk a step if nothing comes. Off by default; meant for copies of saves, as it changes the campaign.

For pictures and films: with `BG3_HIDE_UI=1` a press of the right stick hides the interface and three more show it again, and a line `press`
in the file for `BG3_STORY` waits until the left stick is pressed, so that a scene starts on cue. Without these settings both sticks are the game's.

    find Teleport                                        names of functions with this text, and the kinds of their arguments
    ? GetPosition($host,,,)                              a question; empty places are its answers
    SetImmortal($host, 1)                                a call
    TeleportToPosition($host, -139, 70, -131, "", 1, 0, 0, 1, 1)
    TeleportTo($host, <identifier>, "", 1, 1, 1, 1, 1)   to a figure or place

`tools/story_names.py <save.lsv> <text>` prints the identifiers of the figures and places that the story knows, from one of your saves.
