// The saves in the Steam cloud. Only two change anything there: cloud_put adds or replaces one file, cloud_delete deletes one.
#pragma once
#include "steam_net.h"
#define BG3_APP 1086940
typedef struct { char name[600]; uint8_t sha[20]; uint64_t time; uint32_t size; bool deleted; } CloudFile; // name: as Steam has it, with "/"
typedef struct { CloudFile *files; size_t n; uint64_t change; } CloudList; // change: Steam's number of the last change
bool cloud_list(SteamLine *s, uint32_t app, CloudList *out);
// What still fits into the game's share of the cloud (2 GB and 1000 files for this game). false: Steam didn't say
bool cloud_room(SteamLine *s, uint32_t app, uint64_t *files, uint64_t *bytes);
bool cloud_list_read(const Bytes *answer, CloudList *out); // what an answer says; false: unreadable
void cloud_list_free(CloudList *l);
bool cloud_name_ok(const char *name); // relative, and stays inside its folder
void sha1(const void *p, size_t n, uint8_t out[20]);
// Fetches one file whole. true only if its size and checksum are those of the list
bool cloud_get(SteamLine *s, uint32_t app, const CloudFile *f, Bytes *out);
// What came for a file, as it is or packed as a zip: opens it if need be, and checks it. false: `out` is empty
bool cloud_open(const Bytes *came, const CloudFile *f, Bytes *out);
// Sends one file, as a batch of its own, so that another computer never sees half of it. `client`: of the SteamKey. true: Steam has
// taken it; whether it is there is for a new list to say
bool cloud_put(SteamLine *s, uint32_t app, uint64_t client, const char *name, uint64_t time, const Bytes *b);
// Deletes one file. When that is allowed is for the caller to know (steam_sync.h). true: Steam has said yes
bool cloud_delete(SteamLine *s, uint32_t app, uint64_t client, const char *name);
