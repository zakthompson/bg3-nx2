// The saves in the Steam cloud. So far only read: nothing in here can change anything there.
#pragma once
#include "steam_net.h"
#define BG3_APP 1086940
typedef struct { char name[400]; uint8_t sha[20]; uint64_t time; uint32_t size; bool deleted; } CloudFile; // name: as Steam has it, with "/"
typedef struct { CloudFile *files; size_t n; uint64_t change; } CloudList; // change: Steam's number of the last change
bool cloud_list(SteamLine *s, uint32_t app, CloudList *out);
bool cloud_list_read(const Bytes *answer, CloudList *out); // what an answer says; false: unreadable
void cloud_list_free(CloudList *l);
