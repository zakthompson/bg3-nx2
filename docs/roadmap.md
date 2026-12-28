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

To find out first (nothing of this is checked yet): how Steam's sign-in by QR code and the cloud's files can be reached from a program of our own, what Valve's terms say about it, which libraries under a licence that fits exist, and whether the game's own cross-save (Larian account) works in the Linux build, which might do
for some.

**Tests use copies: nothing is written to a real Steam cloud without the owner's explicit yes.**
