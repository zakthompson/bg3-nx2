// Bringing the card and the Steam cloud together, by the rules of steam_sync.h.
#pragma once
#include "steam_sync.h"
// A save that has changed on both sides. The player's choice is for these two versions only: if one of them changes again, it is void
typedef struct { char name[600]; uint8_t here[20], there[20]; uint64_t here_size, here_time, there_size, there_time; } SyncClash;
typedef struct { SyncClash of; bool send; } SyncChoice; // send: the one here is to go up; otherwise the cloud's comes down. The other one is kept in `copies`
typedef struct {
    const char *root, *copies, *state; // the game's PlayerProfiles/Public; replaced saves; what both sides had last time
    bool send;                         // false: only fetch, and count what would have to be sent
    uint64_t client;                   // of the SteamKey
    bool only_send;                    // while the game runs nothing may change under it
    const SyncChoice *choice;
    int choices;
    const char *gone; // see sync_gone; NULL: nothing is deleted in the cloud
} SyncPlace;
typedef enum { SYNC_COMPARING, SYNC_FETCHING, SYNC_SENDING } SyncStage;
typedef void SyncTold(void *user, SyncStage stage, const char *name, int at, int of);
enum { SYNC_CLASHES = 8 };
typedef struct { SyncClash clash[SYNC_CLASHES]; int clashes; /* the first of those in `ask` */ int fetched, sent, deleted, same, send, ask, leave, failed, later, full; const char *why; } SyncDone; // send: not sent, as not wanted. later: not reached because of `most` or `stop`. full: no room in the cloud, which isn't a failure: trying again wouldn't help
// First sends (little, and only this console has it), then fetches, the newest first. most: how many files at most (0: all).
// false: it couldn't begin, or a file failed; `why` says it for the player
bool sync_run(SteamLine *s, const SyncPlace *at, int most, const bool *stop, SyncTold *told, void *user, SyncDone *done);
