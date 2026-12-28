# The launcher

One page before the game: play, and a few options for those who prefer a better picture to an even frame rate. The plan is in `docs/roadmap.md`.

- `options.c`: the options, and `settings.txt`, through which they reach the game. Tested by `tests/launcher_options_test.c`.
- `page.cpp`: the page, with borealis. `main_mac.cpp`: the same on a Mac, to work on it (`tools/build_launcher_mac.sh`).
- `main_switch2.cpp`: the console's side, a program of its own (`tools/build_launcher_switch2.sh`). "Play" has the homebrew loader start the game, as the homebrew menu does. **Not yet tried on a console.**
- Not there yet: the Steam cloud.

It needs two libraries beside each other in `~/.local/share/bg3-nx2/deps` (or `BG3_LAUNCHER_DEPS`), both at fixed commits:

| Folder | From | Commit | Licence |
|---|---|---|---|
| `borealis` | https://github.com/zakthompson/borealis | `6bd27895d190bf9ae1f34b9fc9da367c195f4edf` | Apache 2.0 |
| `sdl3-brls` | https://github.com/XITRIX/SDL | `cca2894a6791954a1bbe5a5b502c6b6322535c58` | zlib |
