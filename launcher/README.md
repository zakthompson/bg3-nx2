# The launcher

One page before the game: play, and a few options for those who prefer a better picture to an even frame rate. The plan is in `docs/roadmap.md`.

- `options.c`: the options, and `settings.txt`, through which they reach the game. Tested by `tests/launcher_options_test.c`.
- `page.cpp`: the page, with borealis; `steam_view.cpp`: the one behind "Steam cloud". `main_mac.cpp`: the same on a Mac, to work on it (`tools/build_launcher_mac.sh`).
- `main_switch2.cpp`: the console's side, a program of its own (`tools/build_launcher_switch2.sh`). "Play" has the homebrew loader start the game, as the homebrew menu does. Tried on 2026-12-28: the page, a choice, the QR code and "Play" work.
- `steam_wire.c`: Steam's messages, without any network. Tested by `tests/steam_wire_test.c`.
- `steam_net.c`: the connection to Steam, with libcurl and zlib. `steam_try.c` tries it on a computer without signing in: `clang -std=gnu11 launcher/steam_{wire,net,try}.c -lcurl -lz -o steam_try`. It asks for a sign-in by QR code and got the address for one from Steam (2026-12-28).
- `steam_login.c`: the sign-in and the file it leaves on the card (`steam.txt`: **whoever has it can use the Steam account**). `steam_cloud.c`: the list of saves, and fetching one, checked against its size and SHA-1; it can only read. Both tested without Steam. **Nobody has signed in yet**, so what comes after the QR code is untried.
- Not there yet: fetching and sending saves.
- `qrcodegen/`: the QR code library of Project Nayuki, version 1.8.0 (MIT).

For the console it also needs devkitPro's curl and zlib (`switch-curl`, `switch-zlib`); that curl uses the system's own TLS and certificates.

It needs two libraries beside each other in `~/.local/share/bg3-nx2/deps` (or `BG3_LAUNCHER_DEPS`), both at fixed commits:

| Folder | From | Commit | Licence |
|---|---|---|---|
| `borealis` | https://github.com/zakthompson/borealis | `6bd27895d190bf9ae1f34b9fc9da367c195f4edf` | Apache 2.0 |
| `sdl3-brls` | https://github.com/XITRIX/SDL | `cca2894a6791954a1bbe5a5b502c6b6322535c58` | zlib |
