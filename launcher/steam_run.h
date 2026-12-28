// Bringing the card and the Steam cloud together, by the rules of steam_sync.h.
#pragma once
#include "steam_sync.h"
typedef struct {
    const char *root, *copies, *state; // the game's PlayerProfiles/Public; replaced saves; what both sides had last time
    bool send;                         // false: only fetch, and count what would have to be sent
    uint64_t client;                   // of the SteamKey
    bool only_send;                    // while the game runs nothing may change under it
} SyncPlace;
typedef enum { SYNC_COMPARING, SYNC_FETCHING, SYNC_SENDING } SyncStage;
typedef void SyncTold(void *user, SyncStage stage, const char *name, int at, int of);
typedef struct { int fetched, sent, same, send, ask, leave, failed, later, full; const char *why; } SyncDone; // send: not sent, as not wanted. later: not reached because of `most` or `stop`. full: no room in the cloud, which isn't a failure: trying again wouldn't help
// First sends (little, and only this console has it), then fetches, the newest first. most: how many files at most (0: all).
// false: it couldn't begin, or a file failed; `why` says it for the player
bool sync_run(SteamLine *s, const SyncPlace *at, int most, const bool *stop, SyncTold *told, void *user, SyncDone *done);
