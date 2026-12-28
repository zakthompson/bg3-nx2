// "Sync now": compares, and fetches what is newer in the cloud. Sending isn't written: what would have to be sent is only counted.
#pragma once
#include "steam_sync.h"
typedef struct { const char *root, *copies, *state; } SyncPlace; // the game's PlayerProfiles/Public; replaced saves; what both sides had last time
typedef struct { int fetched, same, send, ask, leave, failed, later; const char *why; } SyncDone; // later: not fetched because of `most` or `stop`
// most: how many to fetch at most (0: all). told: before each one. false: it didn't get as far as fetching, or a file failed; `why` says it for the player
bool sync_run(SteamLine *s, const SyncPlace *at, int most, const bool *stop, void (*told)(void *user, const char *name, int at, int of), void *user, SyncDone *done);
