// The saves in the Steam cloud. So far only read: nothing in here can change anything there.
#pragma once
#include "steam_net.h"
#define BG3_APP 1086940
typedef struct { char name[400]; uint8_t sha[20]; uint64_t time; uint32_t size; bool deleted; } CloudFile; // name: as Steam has it, with "/"
typedef struct { CloudFile *files; size_t n; uint64_t change; } CloudList; // change: Steam's number of the last change
bool cloud_list(SteamLine *s, uint32_t app, CloudList *out);
bool cloud_list_read(const Bytes *answer, CloudList *out); // what an answer says; false: unreadable
void cloud_list_free(CloudList *l);
bool cloud_name_ok(const char *name); // relative, and stays inside its folder
void sha1(const void *p, size_t n, uint8_t out[20]);
// Fetches one file whole. true only if its size and checksum are those of the list
bool cloud_get(SteamLine *s, uint32_t app, const CloudFile *f, Bytes *out);
// What came for a file, as it is or packed as a zip: opens it if need be, and checks it. false: `out` is empty
bool cloud_open(const Bytes *came, const CloudFile *f, Bytes *out);
