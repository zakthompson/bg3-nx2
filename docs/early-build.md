# The first early build

Decided by Zak on 2026-12-29: from now on stability and polish come first, so that others can try it. Work on speed goes on later.

## What it is

A zip for the SD card (`tools/package.sh`) with the launcher, the game's program, the README and the licences. The repository stays private until Zak says otherwise.

## To do before it

| What | State |
|---|---|
| Own resolutions for handheld mode and docked, FSR 1 beside FSR 2, processor speed for handheld mode only | built, being tried on the console |
| Docked always with the processor at 1523 MHz, the highest rate that the system itself uses | on by default: 40 minutes docked level off at 57 degrees in the chip (log 555) |
| What the player changes in the game's graphics menu is still there at the next start | right on the console (2026-12-30, logs 611, 612): shadow quality raised in the game's menu is still there after a restart, while our own values for textures stay in force |
| Started without the launcher: the same settings as with it, not those for tests | built |
| Logs: the newest 20 stay | built |
| Says why it can't start: homebrew menu opened as an applet, the game's program missing | the message about the missing program is right on the console (2026-12-30); the one for the applet not tried |
| Version number in the launcher and the log; icon of our own | built |
| Package, notices, licences | built |
| The whole game downloaded by the launcher in one go | allowed by Zak, running since 2026-12-30, 13:24, into a folder for tests; then compared with the installed game and deleted |
| A long session: an hour and more in one go, with memory watched | **An hour at handheld clocks at the Last Light Inn in Act 2: 51 of 103,554 pictures late, no errors, the chip at 51 degrees (log 613).** 40 minutes docked in Act 3: 0.1 % late (log 555). **Memory is level now:** on that hour's walk, always the same courtyard, the game took 11 MB more every minute (786 MB from minute 4 to 60). Two leaks of the game itself, closed since (`runtime/src/game_leaks.c`): the same walk again left 2,418 MB free at minute 4 and 2,444 at minute 20 (log 614; 2,420 and 2,256 before). In Act 3 on the console, docked, 778 MB were free after 4 minutes and 682 after 16 (log 617, ended early; 840 and 500 before the change), 0 of 24,144 pictures late. The full 40 minutes docked, 480p to 600p (log 631): 0 of 71,971 pictures late, the chip at 57 degrees at most; the memory taken grows from 7,968 MB at minute 4 to 8,128 at minute 20, while new parts of the city come in, and is 8,139 at minute 42; at least 600 MB stay free |
| Fights: more spells, more kinds of enemies, a whole fight in each act | the helm on the console (594) and five minutes of the final battle on the Mac, everyone acting in turn, with fireballs, lightning, summons and reactions: no errors. A whole fight in Act 1 on the Mac (2026-12-30): four at level 3 against the guards of the goblin camp, lost after several rounds; "Game Over", and the save loaded from there **In Act 3 on the Mac (2026-12-30), started with `BG3_STORY`:** 25 minutes at Sorcerous Sundries, one round lost, the next joined by the city's guards; then three of Aradin's people in the graveyard, won, and their things looked through. The party was healed and the opponents weakened by hand, as the script plays badly. No errors |
| Way to Act 2 | On the Mac (2026-12-30): from the Blighted Village through the gate at (−160, 332) into the Mountain Pass (level `CRE_Main_A`, never run before), 67 s of loading; the dragon scene at the broken bridge plays without a fault; the ambush of the undead near Trielta Crags runs turn by turn; quicksaves in the fight. 48 min at 30 fps without an error |
| Act 2 | Runs (2026-12-30). **On the Switch** at handheld clocks and 480p, at the Last Light Inn: loaded in 48 s; walking between gate and courtyard 79 of 4,653 pictures late in the first run, 0 of 4,692 in the second (logs 600, 601). **On the Mac**, reached with the test tool `BG3_STORY`: the arrival at the inn with Jaheira's roots, the Moonrise Towers with the whole scene in the throne room, the mind flayer colony with eight minutes of fighting (binding, silence, raised zombies), then the passage to Act 3 (`INT_Main_A`) with Gortash and Orin up to the camp at Wyrm's Lookout. No errors. Nightsong's prison in the Shadowfell with Balthazar's scene and a conversation in Reithwin are right too. The fight in Reithwin's tollhouse was fought for several rounds and brought to its end with the test tool; the waypoint in the Gauntlet of Shar and the scene of the three Chosen with the elder brain are right. Not seen: the way through the Gauntlet. **The last fight against Ketheric** (Mac, 2026-12-30, started and ended with the game's own test procedures): the conversation before it, a round against the Avatar of Myrkul with its skeletons, his defeat, and Dame Aylin's scene after it; no errors **A tour on the Mac (2026-12-30)** with the game's own flags for testers (`SetFlag` of `Debug_Teleport_…`): the Gauntlet of Shar, its lift and the Orthon's place, the Shadowfell with Balthazar's conversation, the Nightsong's prison, Reithwin's mausoleum, the Waning Moon, the hospital, the masons' guild, Moonrise's prison, roof, docks, kitchen and Balthazar's room, the colony's tadpoling centre, morgue and barracks: each seen for about 20 s, mostly in turns of a fight, 30 fps, no errors |
| Start of Act 3 | On the Mac (2026-12-30), from the night attack at Wyrm's Lookout: the fight that jumps between the camp and the Astral Plane, then `BGO_Main_A` with Rivington and the South Span Checkpoint, 30 fps, no errors. Reached with `BG3_STORY`, so not the way a player gets there |
| Act 3, the Lower City | **A tour on the Mac (2026-12-30)** with the testers' flags, 20 places, 30 fps, no errors, pictures looked at. Indoors and below ground: Ramazith's Tower, the vaults of the Counting House, Cazador's dungeon (two rooms), the Steel Watch Foundry's control centre, Nine-Fingers' office in the Guildhall, the sewers, the Undercity (two places), Jaheira's basement, the House of Hope (two places), Flymm Cargo's basement. From outside only: Sorcerous Sundries, the Elfsong, the foundry, the Murder Tribunal, the House of Grief, the Blushing Mermaid, Stormshore Tabernacle. Not seen: the Iron Throne under water, the fights that belong to these places |
| Closing the game from the HOME menu | **Was a fault:** the game was ended wherever it stood, a save being written was lost, and once it was shown as a crash (log 600). Now a save goes on behind the HOME menu, and closing waits for it, 14 s at most, as the system allows 15. The game goes on for long after "saving" is off the screen: 15 to 20 s for a save of 24 MB, nearly all of it packing on one core (log 609). Closed 3 s after a quicksave: whole after 11.3 s, no crash message (log 608). The largest saves seen have 33 MB; by calculation those need about 21 s, so saving and closing in the same moment can still lose one |
| What a save that was cut off leaves in the game's `Temp` folder, up to 70 MB each | built (`platform/os/temp_saves.c`): the next start clears it away, unless a whole save lies there that the others lack. Tried on the Mac, not yet on the console |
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
- After saving, wait 20 seconds before closing the game: it goes on writing after the sign is gone.
- Nobody has played it from start to end; Act 2 only in a few places.
