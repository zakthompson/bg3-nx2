# The first early build

Decided by Zak on 2026-12-29: from now on stability and polish come first, so that others can try it. Work on speed goes on later.

## What it is

A zip for the SD card (`tools/package.sh`) with the launcher, the game's program, the README and the licences. The repository stays private until Zak says otherwise.

## To do before it

| What | State |
|---|---|
| Own resolutions for handheld mode and docked, FSR 1 beside FSR 2, processor speed for handheld mode only | built, being tried on the console |
| Docked always with the processor at 1523 MHz, the highest rate that the system itself uses | on by default: 40 minutes docked level off at 57 degrees in the chip (log 555) |
| What the player changes in the game's graphics menu is still there at the next start | fixed (it was lost at each start from the launcher), to be tried on the console |
| Started without the launcher: the same settings as with it, not those for tests | built |
| Logs: the newest 20 stay | built |
| Says why it can't start: homebrew menu opened as an applet, the game's program missing | built, to be tried |
| Version number in the launcher and the log; icon of our own | built |
| Package, notices, licences | built |
| The whole game downloaded by the launcher in one go | needs Zak's yes: 128 GB into a folder for tests, with Zak's Steam sign-in, deleted afterwards |
| A long session: an hour and more in one go, with memory watched | 40 minutes docked in Act 3: 0.1 % late, no errors (log 555). **Memory is not level:** the game's own still grew by 8 MB a minute at the end, with room for 308 MB. In log 355 it ended at about this level by itself, on the Mac it only grows while walking. A run of an hour and a half has to show whether that ends. An hour in handheld mode: open |
| Fights: more spells, more kinds of enemies, a whole fight in each act | the helm on the console (594) and five minutes of the final battle on the Mac, everyone acting in turn, with fireballs, lightning, summons and reactions: no errors. No whole fight yet |
| Way to Act 2 | On the Mac (2026-12-30): from the Blighted Village through the gate at (−160, 332) into the Mountain Pass (level `CRE_Main_A`, never run before), 67 s of loading; the dragon scene at the broken bridge plays without a fault; the ambush of the undead near Trielta Crags runs turn by turn; quicksaves in the fight. 48 min at 30 fps without an error |
| Act 2 | On the Mac (2026-12-30, 06:05): from the mountain pass into the Shadow-Cursed Lands (`SCL_Main_A`), 40 s of loading; the first conversation, the arrival at the Last Light Inn with Jaheira's roots, and the courtyard at night look right and run at 30 fps. On the Switch: being tried. Moonrise Towers and the fights there not yet |
| Quitting ends on the HOME screen, not in the homebrew menu | stays so for now, the README says it: the game's threads can't be ended from outside, and the menu's loader needs its process empty |
| Signing out of the Steam cloud: the key is deleted on the card, but Steam isn't told | the page and the README say how to remove the device |
| README: how to report a problem, what is known not to work | written |
| The programs name no folder of the computer they were built on | `tools/package.sh` checks it |
| Loading again and again in one session | nine loads of Act 3 are fine on the console, memory stays level (log 552); the addresses that ran low are fixed |
| Loading a save while playing takes about 100 s in Act 3 | looked at: one thread does it, in many small parts, about 30 s of it the story engine reading its state. Stays so for now, to be told to players |
| The first load, from the start to Act 3 | was 145 s, is 97 now (578, 583; docked, one run each), without the time for which the title waits for a press. How long a load while playing takes now isn't measured |
| Zak's feedback of 2026-12-30 (sizes, button layout, icons, crash scene and more) | table in `docs/console-queue.md` |

## Known, and to be told to players

- About 160 GB on a card formatted as exFAT, and exactly one version of the game.
- Held at 30, in conversations at 24. In the city of Act 3 about 1% of the pictures come late.
- Textures at their lowest, as Act 3 fills the memory.
- Clothes and distant people move in larger steps; not those of the party, and not in conversations.
- The buttons follow the Xbox prompts, so A is the lower one, unless "Button Layout" says otherwise.
- Nobody has played it from start to end; of Act 2 only the beginning has been seen.
