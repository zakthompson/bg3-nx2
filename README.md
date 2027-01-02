# bg3-nx2

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/zakthompson)

https://github.com/user-attachments/assets/2a777835-02bf-431d-8d09-03cfc43dea1b

An experimental port of Baldur's Gate 3 to the Nintendo Switch 2, as homebrew.

**This is an early release: expect bugs.** All three acts run on a real console, at 30 fps most of the time. See [Status](#status).

It starts from the game's own Linux (Steam Deck) build. The game's x86-64 code is translated to ARM64 ahead of time, on
the console itself and from your own copy, which takes half a minute, once. A small runtime on the console then stands in for Linux: it loads the game and gives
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
| The game | Starts, loads and saves; places in all three acts have been tried, with large fights. Nobody has played it from start to end yet |
| Speed, handheld | Held at 30 fps, or not held, as you choose. Walking through the city of Act 3 at 480p, about 1% of the pictures come late; conversations and cutscenes are held at 24. Measured at handheld clocks |
| Picture | Drawn at 480p to 720p, by the load, and enlarged by FSR 2 to 720p in handheld mode and 1080p on a television. Fixed sizes and other upscalers are in the launcher |
| Launcher | A page with a few options, and saves synced with the Steam cloud both ways |
| Translating the game | On the console, at the first start: 27 seconds |
| Downloading the game with the launcher | Works: all 155 GB in just under two hours over Wi-Fi, every file the same as in an installed copy (one try) |

## What you need

- A Switch 2 that runs homebrew through [kaiHEN](https://github.com/ouncebrew/kaihen)
- Baldur's Gate 3 on Steam
- An SD card with about 165 GB free, **formatted as exFAT**. FAT32 should work since 0.1.1, but hasn't been tried on a real FAT32 card yet

## Installing

**Copy the port to the SD card:** download `bg3-nx2-<version>.zip` from the [newest release](https://github.com/zakthompson/bg3-nx2/releases/latest),
unpack it, and drag the `switch` folder in it onto the SD card. Everything is in its place then:

```
switch/bg3-nx2/bg3-nx2.nro          the launcher, which you start
switch/bg3-nx2/bg3-game.nro         the port itself, which the launcher starts
```

If the card already has a `switch` folder, Windows merges the two. **On a Mac, don't choose "Replace"**, which would delete your other
homebrew: open both `switch` folders and drag only `bg3-nx2` across.

**Open the homebrew menu with the console's whole memory:** hold R while you start any game, and the menu opens in its place.
If it has too little memory, the launcher says so when you choose Play.

Then there are two ways to get the game's files: the launcher downloads them on the Switch 2, or you do that on a computer and
copy them.

### Everything on the Switch 2

1. Start the launcher from the homebrew menu, choose "Steam cloud" and scan the code with the Steam app on your phone.
   This also syncs your saves; see below.
2. Go back, choose Play and then "Download from Steam". It is 128 GB; put the console on its charger. You can stop at any
   time, and it goes on from there later. Every piece is checked.
3. At the end the launcher prepares the game, once, which takes about a minute and a half: it translates the game's program
   for the console, and writes smaller copies of its largest textures (3.5 GB), so that they load faster. Then choose Play.

The launcher isn't made by Valve. It speaks to Steam's servers the way Steam's own program does, which Steam's
[terms](https://store.steampowered.com/subscriber_agreement/) don't expressly allow. If you'd rather not, don't sign in, and
copy the files.

### With a computer

**1. Get the game's Linux files on a computer.** Steam on Windows or a Mac doesn't install the Linux version by itself.
[DepotDownloader](https://github.com/SteamRE/DepotDownloader), a free program by the SteamRE project, fetches it with your
own Steam account. Make an empty folder on a disk with 156 GB free, open a terminal in it (PowerShell on Windows, Terminal
on a Mac) and get the program:

```sh
# Windows; afterwards open a new window in the same folder
winget install --exact --id SteamRE.DepotDownloader

# Mac with an Apple chip (with an Intel chip: x64 instead of arm64)
curl -L -o dd.zip https://github.com/SteamRE/DepotDownloader/releases/download/DepotDownloader_3.4.0/DepotDownloader-macos-arm64.zip
unzip dd.zip && export PATH="$PWD:$PATH"
```

For Linux it is on the [releases page](https://github.com/SteamRE/DepotDownloader/releases/latest); after unpacking, the
`export` line above is needed there, too. On a Mac, don't download it with a browser: macOS then refuses to open it.

Then run these two commands, one after the other, in the same window. Each shows a QR code to scan with the
Steam app on your phone:

```sh
DepotDownloader -app 1086940 -depot 2330359 -manifest 7214081855074270273 -os linux -osarch 64 -qr -remember-password -dir game
DepotDownloader -app 1086940 -depot 2378501 -manifest 2237837045496325922 -os linux -osarch 64 -qr -remember-password -dir game
```

The first gets the program (90 MB), the second the data (128 GB to download, 155 GB on the disk). The long numbers stand for
the version that this port is made for, 4.1.1.7854485. It doesn't work with any other. A download that was interrupted goes
on when you run the command again. Scan the code within a minute: after that the program may stop with "Unable to get
steam3 credentials". Then, too, just run the command again. DepotDownloader keeps the sign-in on the computer; to end it,
remove that device in your Steam account's list of authorized devices.

<details>
<summary><b>The game's texts in another language than English</b></summary>

If you sign in to Steam in the launcher, you can choose the language there later. Otherwise run one more command, after the two above, with
the numbers of your language in place of `<depot>` and `<manifest>`:

```sh
DepotDownloader -app 1086940 -depot <depot> -manifest <manifest> -os linux -osarch 64 -qr -remember-password -dir game
```

| Language | Depot | Manifest | Size |
|---|---|---|---|
| Brazilian Portuguese (Português, Brasil) | 2378518 | 7212152489944764740 | 14 MB |
| Chinese, Simplified (简体中文) | 2378509 | 5181006796769475075 | 24 MB |
| Chinese, Traditional (繁體中文) | 2378511 | 5414521376271634252 | 33 MB |
| French (Français) | 2378504 | 3132155349980417532 | 16 MB |
| German (Deutsch) | 2378505 | 3447218534656765741 | 15 MB |
| Italian (Italiano) | 2378506 | 7923601365835977537 | 16 MB |
| Japanese (日本語) | 2378514 | 8322345182061807751 | 21 MB |
| Korean (한국어) | 2378515 | 595166872000450002 | 20 MB |
| Polish (Polski) | 2378507 | 7628336154768400390 | 16 MB |
| Russian (Русский) | 2378508 | 4467612452786687498 | 17 MB |
| Spanish (Español) | 2378512 | 8954343453077147435 | 15 MB |
| Spanish, Latin America (Español, Latinoamérica) | 2378517 | 6648954009968723469 | 15 MB |
| Turkish (Türkçe) | 2378513 | 6484664793776716467 | 14 MB |
| Ukrainian (Українська) | 2378516 | 561864979097566442 | 16 MB |

It adds the language to the folder `game` and sets the game to it. Several can lie side by side; "Text language" in the launcher changes between them.

</details>

**2. Copy the game's files to the SD card.** Make a folder `bg3-nx2` beside `switch`, with a folder `game` in it. Copy the whole `Data`
folder there, and these three files from `bin`; the rest of `bin` isn't needed:

```
bg3-nx2/game/Data/                  the whole folder
bg3-nx2/game/bin/bg3
bg3-nx2/game/bin/libOsiris.so
bg3-nx2/game/bin/libBink2x64.so
```

**If your card is formatted as FAT32** (should work, but untested on a real card), it takes no files over 4 GB, and four of the game's are larger. Let these commands copy everything
instead, in the same window as before. They split the four files on the way, and the launcher joins the parts on the card. Change the first line
to your card.

```powershell
# Windows
$card = "E:\bg3-nx2\game"
$ErrorActionPreference = "Stop"
robocopy game $card /S /MAX:4294967295 /XD .DepotDownloader
foreach ($f in "Gustav.pak", "Models.pak", "SharedSounds.pak", "Localization/Voice.pak") {
  $to = (New-Item -ItemType Directory -Force "$card/Data/$f").FullName
  $in = [IO.File]::OpenRead((Resolve-Path "game/Data/$f").Path)
  $piece = New-Object byte[] 16711680
  for ($n = 0; $in.Position -lt $in.Length; $n++) {
    $out = [IO.File]::Create("$to/0$n")
    for ($i = 0; $i -lt 257 -and ($got = $in.Read($piece, 0, $piece.Length)); $i++) { $out.Write($piece, 0, $got) }
    $out.Close()
  }
  $in.Close()
}
```

```sh
# Mac or Linux
card="/Volumes/SWITCH/bg3-nx2/game"
mkdir -p "$card"
rsync -r --size-only --max-size=4294967295 game/bin game/Data "$card"
for f in Gustav.pak Models.pak SharedSounds.pak Localization/Voice.pak; do
  mkdir -p "$card/Data/$f" && split -b 4294901760 -d -a 2 "game/Data/$f" "$card/Data/$f/"
done
```

**3. Start the launcher** from the homebrew menu and choose Play. It checks the files and says what is missing. The first
time it prepares the game, which takes about a minute and a half: it translates the game's program for the console, and writes
smaller copies of its largest textures (3.5 GB), so that they load faster. Then the game starts, and once it generates its
shaders, which takes another minute and a half before the first page. Later starts reach the title in about 35 seconds.

### Saves and updates

**Your saves, if you like:** choose "Steam cloud" in the launcher and scan the code with the Steam app. From then on, saves
are synced by themselves whenever the console is online.

To end the sign-in, sign out in the launcher, and also remove the device in your Steam account's list of authorized devices.

**Updating:** copy the new release's `switch` folder to the card in the same way. The game, your saves and your settings are in the other
folder, `bg3-nx2`, and stay. If something has to be prepared again, the launcher does it.

### Good to know

- The game's texts come in 15 languages: "Text language" in the launcher. A language that isn't on the card yet is downloaded from Steam first (14 to 33 MB). The voices are English in all of them, as on a PC, and so is the launcher.
- One player only: the game has no network here. Its menus for multiplayer, the Larian account and the Mod Manager open, but nothing
  can be reached with them.
- "Quit Game" ends on the HOME menu, not in the homebrew menu.
- After saving, wait about 20 seconds before you close the game. It goes on writing after the sign is gone, also behind the
  HOME menu. If you close it sooner, it takes up to 14 seconds to finish the save; a very large one may still be lost.
- The textures are at the game's lowest, and go back to that at every start: Act 3 fills the memory even so. Your other choices in the
  game's graphics menu stay.
- Clothes, and people in the distance, move in larger steps than on a PC. "Distant characters" in the launcher changes that for people.
- Photo mode works (press both sticks). Hold the button to take a photo; it is a PNG file on the card, in
  `bg3-nx2/user/Larian Studios/Baldur's Gate 3/Screenshots`.
- Save often, and keep a copy of saves that matter to you. This is an early version.

### Known problems

- Some busy places drop below 30 fps, above all in the city of Act 3, for example the square in front of Sorcerous Sundries.
- Loading another save while playing takes long in Act 3, well over a minute.
- One player only, and no mods from the game's Mod Manager.
- FAT32 cards are untested. If you have one, please [tell us](https://github.com/zakthompson/bg3-nx2/issues/new/choose) how it goes, also if all is well; the file `bg3-nx2/launcher.txt` helps.
- FSR 3.1 and Arm ASR in the launcher are experimental.
- Much of the story hasn't been tried on a Switch 2 yet.

### Reporting a problem

[Open an issue](https://github.com/zakthompson/bg3-nx2/issues/new/choose); the form asks for what is needed. The most useful part is
the log. Every start of the game makes a new folder in `bg3-nx2/logs` on the SD card, and the highest number is the newest. The
newest 20 are kept.

| What happened | What to add |
|---|---|
| A crash | Start the game **once more**, up to the title, and quit it: only then does it write down what the console noted about the crash. Then the **two** newest folders, in one zip file |
| A freeze | Wait a minute before you close the game, so that it can note where it stands. Then the newest folder |
| Anything else in the game | The newest folder. For something you can see, also a screenshot or a video |
| The launcher, the download or the Steam cloud | The file `bg3-nx2/launcher.txt` |

If you can make a crash happen again, add the line `BG3_LOG_SOON=1` to `bg3-nx2/settings.txt` before you do: the log then reaches the
card at once and shows what came last. Take the line out afterwards.

A save from shortly before often helps most. They are in `bg3-nx2/user/Larian Studios/Baldur's Gate 3/PlayerProfiles/Public/Savegames/Story`,
a folder for each. Letters outside plain English are written differently there, for example `Zo%bv%` for "Zoë": the console's file system can't
handle them. So a save with such a name can't simply be copied between the card and a PC; the Steam cloud does it rightly.

A log names your saves, and so your characters, but nothing of your Steam account. **Never share `bg3-nx2/steam.txt`:** whoever has it
can use your Steam account.

## Documentation

- [Building and testing](docs/building.md)
- [How it works](docs/architecture.md)
- [Contributing](CONTRIBUTING.md)

## Licence

[MIT](LICENSE), like the project it came from. Other components are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
