# Building and testing

There is no playable build yet. These steps work today, on an Apple Silicon Mac.

## Setup

1. Install Rust 1.97.0 (`rustup toolchain install 1.97.0`). For console programs, also install devkitPro's devkitA64
   and the [ounce-devkit](https://github.com/ouncebrew/ounce-devkit).
2. Create `tools/env.local.sh` with one line saying where large files go:

   ```
   BG3NX_STORE=/path/to/a/big/disk/bg3-nx2
   ```

   Compiler output goes to `~/.local/share/bg3-nx2` instead; set `BG3NX_FAST` to change that.

Scripts use 3 parallel jobs at background priority, to leave the computer usable. `BG3NX_JOBS=8` changes the number;
`BG3NX_FOREGROUND=1` uses normal priority.

## Getting the game's Linux files

`tools/fetch_linux_data.sh` downloads them from Steam with your own account (about 128 GB to download, 155 GB on disk).
It can be stopped and run again. It expects
[DepotDownloader](https://github.com/SteamRE/DepotDownloader) 3.4.0 in `$BG3NX_FAST/depotdownloader-3.4.0/`.

## Commands

| Command | What it does |
|---|---|
| `tools/test_jit.sh` | Tests the translator by running its output on the Mac |
| `BG3NX_FOREGROUND=1 tools/cpubench/run.sh` | Compares the speed of translated and native code |
| `make -C platform/switch2/probe` | Builds the console check program (needs `DEVKITPRO` set) |

On the console, start homebrew by holding R while opening a game. Opened any other way, it doesn't get enough memory.

The Android build is described in [the Android project's documentation](android/README.md). It hasn't been tested in
this fork.
