# Before a public release

Asked for on 2026-12-28. Queued behind the work on speed and correctness; neither is begun.

## 1. A basic launcher

- Built with borealis, like the one of ff7-recomp-nx, but with **one page of options and few of them**.
- Everything defaults to the settings worked out here (`setenv` in `platform/switch2/main.c`). The options are for those who prefer a better picture to an even frame rate.
- Asked for by name: the **base render resolution, "dynamic" (default) or locked to one size**. `BG3_RENDER_SIZE` and the game's `FSR2Mode` do both already.
- It also holds the sign-in to Steam and the button "Sync now" (below).
- It takes the place of the start list (`starts.txt`), which stays for tests.

To settle when it is designed: which other options are worth it (each one has to do something visible, and be tested at both ends); how the launcher gives back its memory and the graphics device before the game starts, as the game needs nearly all of the memory.

**Licence:** ff7-recomp-nx is under the GPL 3, this project under MIT. Its launcher can be a model, but its code can't simply be copied here. Borealis itself comes from its own source.

## 2. Saves in the Steam cloud

- Carry on with a campaign from the PC on the Switch 2, and back.
- **Sign-in with a QR code** in the launcher, confirmed in Steam's app on the phone. No password is typed or stored.
- **"Sync now"** for those who have played offline and are back home.

What it has to do, whatever the protocol looks like:

- **Never lose a save.** Both sides are compared first; if both have changed, the player chooses. What gets replaced is kept as a copy on the card. An upload that breaks off must not leave half a save in the cloud.
- The token of the sign-in gives access to a Steam account: it is kept only on the card, never logged, and there is a "Sign out" that deletes it.
- Saves of other versions of the game and with mods: say so instead of loading them wrongly.

First look (2026-12-28, web search only, nothing tried):

- **Sign-in by QR code looks possible.** Steam's `IAuthenticationService/BeginAuthSessionViaQR` gives an address for the QR code and, once confirmed, a token that lasts. Valve doesn't document it, but several open libraries use it: [node-steam-session](https://github.com/DoctorMcKay/node-steam-session) (JavaScript),
  [steam-vent](https://docs.rs/steam-vent/0.4.0/src/steam_vent/auth/mod.rs.html) (Rust), SteamKit (C#). [List of the calls](https://steamapi.xpaw.me/IAuthenticationService).
- **The cloud has calls for both directions**, `ICloudService`: [Valve's documentation](https://partner.steamgames.com/doc/webapi/ICloudService) means them for a game's own maker (OAuth), and [others are undocumented](https://steamapi.xpaw.me/ICloudService). Whether a player's own token is enough for them, also for uploads, is **open and decides everything**.
- Open too: what Valve's terms say, the licences of those libraries, and the game's own cross-save (Larian account), which may do for some; reports on whether it works at present differ.

First step when it is its turn: a small program on the Mac that signs in and only **lists and downloads**.

**Tests use copies: nothing is written to a real Steam cloud without the owner's explicit yes.**
