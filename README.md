# bg3-nx2

An experimental port of Baldur's Gate 3 to the Nintendo Switch 2, as homebrew.

**It does not run the game on the console yet.** There is nothing to install. See [Status](#status).

It starts from the game's own Linux (Steam Deck) build. The game's x86-64 code is translated to ARM64 ahead of time, on
your computer, from your own copy. A small runtime on the console then stands in for Linux: it loads the game and gives
it memory, threads, files, graphics, sound and input. The game already draws with Vulkan, and so does the console's
homebrew driver, so graphics calls are passed on instead of being emulated.

This is a fork of `baldurs-gate-3-android` by zwaetschge, which does the same on Android. The original repository is no
longer available; this fork was made from [a copy](https://github.com/Russianranger/baldurs-gate-3-android). The
translator and most of the runtime are that project's work.

> **This repository contains no game code or data**, and nothing made from it. You need your own copy of the game.
>
> Not affiliated with or endorsed by Larian Studios, Wizards of the Coast or Nintendo. Baldur's Gate 3 and the other
> names are trademarks of their owners.

## Status

| Part | State |
|---|---|
| Console checks: running translated code, memory, Vulkan, SD card | Passed on a real console |
| Translating the game | All 376,281 functions and 215,662 C++ exception handlers; the only unsupported instructions are AVX/BMI variants, which the runtime doesn't offer to the game |
| Running the game's code in the Mac test harness | Reaches the first menu screen, with sound and controller; 60 fps while loading, about 39 on that screen (limited by the Mac's GPU) |
| Console program | Builds; the game hasn't been run with it yet |
| Gameplay | Not yet |

The biggest open question is speed: the console's CPU runs at about 1.1 GHz in handheld mode. The target is a steady
30 fps in handheld for Acts 1 and 2. Measurements are in [docs/feasibility.md](docs/feasibility.md).

## What you would need

- A Switch 2 that runs homebrew through [kaiHEN](https://github.com/ouncebrew/kaihen)
- Baldur's Gate 3 on Steam, in its Linux build (about 155 GB)
- That much free space on the console's SD card

## Documentation

- [Building and testing](docs/building.md)
- [How it works](docs/architecture.md)
- [Findings and measurements](docs/feasibility.md)
- [Plan](PLAN.md): goals, phases and performance ideas. It was written before the first tests; where they differ,
  the findings are right.
- [Decisions](docs/decisions/)
- [Contributing](CONTRIBUTING.md)
- [The Android project's own documentation](docs/android/README.md)

## Licence

[MIT](LICENSE), like the project it came from. Other components are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
