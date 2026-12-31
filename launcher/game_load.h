// Downloads the game's files from Steam onto the card: many pieces at once, each checked, going on where it stopped last time.
// A file has ".part" after its name until all of it is there.
#pragma once
#include "game_files.h"
#include "steam_depot.h"
typedef struct { DepotList list; uint8_t key[32]; } LoadDepot;
typedef struct {
    const char *game;       // the folder that gets bin and Data
    const char *state;      // a small file that remembers which pieces are there
    const GameFile *wanted; // of all that the depots have
    int count;
    int threads;            // connections at the same time
    bool split;             // large files in parts, even if the card could do without (big_file.h); for tests
} LoadPlace;
// For who waits, from any thread, with __atomic. Bytes as they are on the card; `came` as they came over the line, in this run
// large: files over 4 GB are among the missing ones and are written as they are (1) or in parts, as the card refuses them (2)
typedef struct { uint64_t all, done, came; int large; } LoadProgress;
// Steam's part: the keys and lists of the game's two depots, and the servers. false: `why` says it for the player
bool game_load_ask_one(SteamLine *s, uint32_t depot, uint64_t manifest, LoadDepot *out, char hosts[][128], int servers, const char **why); // any other depot of the game
bool game_load_ask(SteamLine *s, LoadDepot depot[2], char hosts[][128], int most, int *servers, const char **why);
void game_load_forget(LoadDepot depot[2]);
// The rest needs no sign-in any more. false: stopped, or `why`. What has come so far stays
bool game_load_run(const LoadPlace *at, const LoadDepot *depot, int depots, char hosts[][128], int servers, const bool *stop, LoadProgress *p, const char **why);
