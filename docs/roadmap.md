# Before a public release

Asked for on 2026-12-28. Queued behind the work on speed and correctness; neither is begun.

## 1. A basic launcher

- Built with borealis, like the one of ff7-recomp-nx, but with **one page of options and few of them**.
- Everything defaults to the settings worked out here (`setenv` in `platform/switch2/main.c`). The options are for those who prefer a better picture to an even frame rate.
- Asked for by name: the **base render resolution, "dynamic" (default) or locked to one size**. `BG3_RENDER_SIZE` and the game's `FSR2Mode` do both already.
- It also holds the sign-in to Steam and the button "Sync now" (below).
- It takes the place of the start list (`starts.txt`), which stays for tests.

**Proposal (2026-12-28, nothing built):**

- **Two starts of one program.** Started from the homebrew menu it shows the launcher; "Play" has the system start the same program again with an argument, in a new process. So the launcher's memory and its graphics device are gone before the game asks for nearly all there is. (ff7-recomp-nx does it this way.)
- The launcher writes the choices to a small file of names and values, which the second start reads before the defaults in `main.c` are set, as the lines of `starts.txt` are now. A value it doesn't know is ignored.
- **The page**, from top to bottom:

| Entry | Choices | What it sets |
|---|---|---|
| Play | | |
| Render resolution | **Dynamic (360p to 480p)**, 360p, 480p, 600p | `BG3_RENDER_SIZE`, `FSR2Mode` |
| Sun shadows | **Near**, far | `BG3_SUN_CASCADES` 2 or 4 |
| Distant characters | **Move less often**, always move | `BG3_PEOPLE_RATE`, `BG3_PEOPLE_DISTANCE` |
| Hair and cloth | **Move less often in the distance**, always move | `BG3_CLOTH_RATE`, `BG3_CLOTH_STEPS` |
| Frame counter | **Off**, on | `BG3_SHOW_FPS` |
| Steam cloud | Sign in, sync now, sign out | below |

- Each choice away from the default says what it costs, with a measured figure. **Texture quality isn't offered:** Act 3 fills the memory even with the lowest.
- **Built so far:** the page, on a Mac and on the console as a program of its own beside the game (`launcher/README.md`; "Play" starts the game as the homebrew menu does, so two starts of one program may not be needed), the options and their file (`launcher/options.c`, `tests/launcher_options_test.c`). The file is `settings.txt`, which the console program reads already. Defaults write nothing, lines of the player's own stay.
  "Hair and cloth" isn't among them yet. A locked size is `BG3_RENDER_SIZE` with one size. The frame counter is on by default as long as we measure.
- **"Play" is the start for players:** it skips the list of starts and brings the settings that all tests had from their entries (held at 30, the picture buffer, the lowest textures; `player_defaults` in `platform/switch2/main.c`). A start without the launcher and without a list has none of these.
- Still to be measured: each choice at both ends, in Act 3 and in the end battle.

**Licence:** ff7-recomp-nx is under the GPL 3, this project under MIT. Its launcher can be a model, but its code can't simply be copied here. Borealis itself comes from its own source.

## 2. Saves in the Steam cloud

- Carry on with a campaign from the PC on the Switch 2, and back.
- **Sign-in with a QR code** in the launcher, confirmed in Steam's app on the phone. No password is typed or stored.
- **Syncing is automatic whenever the console is online:** what is new in the cloud comes before the game starts, new saves go up after playing. Offline, the game starts all the same.
- **"Sync now"** is only the backup, for example for saves made while offline.

What it has to do, whatever the protocol looks like:

- **Never lose a save.** Both sides are compared first; if both have changed, the player chooses. What gets replaced is kept as a copy on the card. An upload that breaks off must not leave half a save in the cloud.
- The token of the sign-in gives access to a Steam account: it is kept only on the card, never logged, and there is a "Sign out" that deletes it.
- Saves of other versions of the game and with mods: say so instead of loading them wrongly.

**Built so far (2026-12-28):** the connection to Steam, written in C after the MIT code (`launcher/steam_wire.c`, `launcher/steam_net.c`). The QR code shows on the Mac and on the console, and can be read. A real sign-in, the list of saves and fetching them with "Sync now" work on the Mac and the console; a save fetched on the console was loaded and played there (`launcher/README.md`). Sending works too, and the launcher syncs both ways by itself when it starts. The game itself sends every save soon after it is written, and what is left before it ends (`platform/os/save_sender.c`). **Missing:** the choice when both sides have changed.

First look (2026-12-28; web, source code and the files Steam keeps on a Mac):

- **It looks feasible, in both directions, with an ordinary player's sign-in.** [JavaSteam](https://github.com/Longi94/JavaSteam) (**MIT**, active) has both halves: a session begun by QR code (`steam/authentication/QrAuthSession`) and the cloud
  (`steam/handlers/steamcloud/SteamCloud`): the list of changes since a change number, download, an upload batch (begin, each file in blocks, commit, complete), and the messages "about to start the game" and "sync done". Those answer with *pending remote operations*, such as another machine that hasn't
  finished uploading: the case in which a save could be lost. Android launchers (GameNative, Pluvia; GPL 3, so not to be copied from) have cloud code in both directions for games they start.
- The way is Steam's own client protocol: protobuf messages over a WebSocket. It needs a small client of our own in C or C++ (TLS, WebSocket, a dozen messages), written after the MIT code. Valve's documented web interface ([ICloudService](https://partner.steamgames.com/doc/webapi/ICloudService)) wants the game maker's OAuth and is no way for us.
- What there is to build on: devkitPro's curl (7.69.1, with mbedTLS or the system's TLS) has no WebSocket of its own (that came with 7.86), but can keep an encrypted connection open (`CURLOPT_CONNECT_ONLY`, `curl_easy_send`, `curl_easy_recv`). The WebSocket frames on top are little code. These libraries are built for
  the first Switch; the folder for the second one is empty here, so whether they link as they are, as ff7-recomp-nx does it, is to be tried first.
- **The names fit.** Steam keeps this game's files as plain names, `_SAVE_Public/Savegames/Story/<campaign>/<save>.lsv` and its preview, marked for all platforms, each with size, time and SHA-1. `_PROFILE_Public/` lies in the same cloud and holds settings of the PC (graphics, keys): **it must be left out, both ways.**
- Size: one player's saves are 1.8 GB. So the list first, then only what differs, newest first; perhaps only chosen campaigns.
- Open: Valve's terms for such a client (undocumented, though tolerated in long-lived projects as far as can be seen; to be read before a release); whether Steam wants the game to be owned by the account (likely, and right); saves from a PC with mods; the game's own cross-save (Larian account), on whose present state reports differ.

First step when it is its turn: a small program on the Mac that signs in and only **lists and downloads**.

**Tests use copies: nothing is written to a real Steam cloud without the owner's explicit yes.**

## 3. Installing and updating (2026-12-28; translating on the console works)

**Goal: no builder on a computer, and two ways that the player can choose from:**

1. **All on the Switch 2:** copy our program, sign in to Steam, the launcher downloads the game and translates it.
2. **Files from a computer:** download the Linux files there, copy them over; the launcher finds them and only translates. The README has detailed steps for both.

**The first release needs a card with exFAT.** The launcher says so when only files over 4 GB are missing. FAT32 (files split at 4 GB) is for a later release.


- **What stands in the way is one file:** `bg3.nxi`, the game's code translated for the console (236 MB). It comes from the game's program, so it can't be handed out with ours. Today a computer makes it.
- **It can be made on the console, once, at the first start.** The translation needs nothing but the game's three program files and no hand work. The translator (Rust) builds for the console without an operating system, as part of `rt/`, from the same source files (`jit/console`). **On the Mac this version makes the same file as the usual one, byte for byte** (`tools/test_translate.sh`): 6 s with 3 threads, 20 s with one, 1.0 GB of memory. **On the console, too: the same SHA-256, in 27 s with 5 threads and 38 s with 3** (docked, 998 MHz, log 391; `BG3_TRANSLATE_TEST=5,3`). **The launcher does it by itself since 2026-12-28:** Play checks names and sizes of the 59 files, translates if there is no translation or one by another translator (each carries its fingerprint, `jit/fingerprint.rs`), shows the progress, and starts the game. Tried on the console: about 30 s, then the title screen (log 392).
- This doesn't go against `decisions/002`: nothing is translated while playing.
- **The game's version is fixed.** Our changes name about 180 addresses in the game, so the program must check the version and say so if it is another. Steam still hands out the older version by its number (`tools/fetch_linux_data.sh`).
- **Getting the Linux files is the harder part for a player:** Steam on Windows or a Mac doesn't install them by itself. Today it takes DepotDownloader (128 GB to download, 155 GB on the card). The same steps go into the README in any case.
- **The launcher could download the game itself** (wished for if it isn't too much; after the translation). It signs in already. The data depot (2378501) is 57 files in 147,146 pieces of about 1 MB, 127.8 GB to download, 155.0 GB on the card.
  The three program files are in a second depot, 2330359 (version 7214081855074270273; 13 files, 90 MB to download).
  Missing: asking Steam for the depot's key and the list of files, fetching pieces from Steam's content servers, decrypting and unpacking them (LZMA or zstd; neither library is there for the console yet), checking each piece, and going on after a break.
  Four files are over 4 GB, the largest 15.0 GB, so a card with FAT32 can't hold them (see above). The console mustn't go to sleep meanwhile. How fast the console can load isn't measured: at 10 MB/s it takes 3.6 hours, at 30 MB/s 1.2.
  It would always fetch exactly the version we support, for as long as Steam hands it out. Valve's terms: see below.
  First step: a small program on the Mac that fetches one small file of the depot and compares it.
- To be tried before the release: the README's two commands of DepotDownloader into the same folder, one after the other, on a computer that has neither depot yet. The data command is what `tools/fetch_linux_data.sh` ran; the program came through Steam's own `download_depot`.
- **What Valve's terms say** (Steam Subscriber Agreement, last updated 2026-09-10, read 2026-12-28; a reading of the text, not legal advice). Nothing in it names third-party sign-in, cloud sync or download tools, neither allowing nor forbidding them. What could be read against them:
  - 2.G (ii): no emulating or redirecting "the communication protocols used by Valve in any network feature of the Content and Services" without written consent, "for any purpose". This may cover the sign-in, the cloud sync and the download alike.
  - 4.B: no "unauthorized third-party software" to modify or otherwise interact with the processes or user interface of Steam. 4.C: no "Automation"; its examples are all about faking play and accounts.
  - 2.G also forbids translating, modifying and reverse engineering what comes through Steam, except where the law allows it. That concerns the port as a whole, not only the launcher.
  - What can follow: Valve may restrict or end the account, without a refund (4.D, 9.C). It would hit the player's account, not ours.
  - The way with files from a computer uses DepotDownloader, which speaks the same protocols; only copying the files by hand and leaving the Steam cloud signed out involves none of ours.
  - **To be decided before a public release:** whether the Steam functions are part of it, and that the launcher says plainly, before the sign-in, that it isn't Valve's and what the risk is.
- The download's first step is done: with our own sign-in on the Mac, both depots' keys and lists, and all 24 files under 36 MB, byte for byte like our copy (`launcher/steam_depot.c`). The pieces are packed with LZMA or Zstandard, so both decoders are in now. Next: many connections at once, going on after a break, and the speed on the console.
- **An update** replaces our program. Only if the translator has changed is the translation made again, by itself.
