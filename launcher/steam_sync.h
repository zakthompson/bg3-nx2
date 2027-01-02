// Which saves go where when the card and the Steam cloud are brought together. Knows nothing of the connection.
// Three states are compared: here (the card), there (the cloud) and then (what both had after the last sync).
// Nothing is ever deleted on the card, and a file that is replaced there is kept as a copy. In the cloud one kind of save is deleted:
// a quick save or autosave that the game itself has deleted here (it keeps only so many), if the cloud still has the version both sides had.
#pragma once
#include "steam_cloud.h"
typedef struct { char name[600]; uint8_t sha[20]; uint64_t size, time; } SyncFile; // name: as Steam has it; time: of the file on the card
typedef struct { SyncFile *f; size_t n, room; } SyncList;
typedef enum {
    SYNC_SAME,  // both sides have the same
    SYNC_FETCH, // new or changed there only
    SYNC_SEND,  // new or changed here only
    SYNC_ASK,   // changed on both sides: the player has to choose
    SYNC_LEAVE, // deleted on one side and unchanged on the other: stays as it is
    SYNC_DELETE, // the same, but the game itself deleted it here, and it is one that comes and goes: goes in the cloud, too
} SyncWhat;
typedef struct { const char *name; const SyncFile *here; const CloudFile *there; SyncWhat what; bool chosen; } SyncStep; // points into the lists it was made from. chosen: by the player, instead of SYNC_ASK
typedef struct { SyncStep *s; size_t n; } SyncPlan;

bool sync_add(SyncList *l, const char *name, const uint8_t sha[20], uint64_t size, uint64_t time); // replaces one of the same name
const SyncFile *sync_find(const SyncList *l, const char *name);
void sync_list_free(SyncList *l);
// The newest of the cloud first, so that stopping halfway leaves the most useful ones. Only saves; settings stay with their machine
bool sync_plan(const SyncList *here, const CloudList *there, const SyncList *then, SyncPlan *out);
void sync_plan_free(SyncPlan *p);

// root: the game's PlayerProfiles/Public. A file whose size and time are those of `then` isn't read again
bool sync_scan(const char *root, const SyncList *then, SyncList *out);
// Writes a save beside its place first and only then puts it there. What was there goes to the folder `copies`.
// `had`: what the scan found there (NULL: nothing). If something else is there by now, nothing is changed. `now` gets the new file
bool sync_put(const char *root, const char *copies, const CloudFile *f, const Bytes *b, const SyncFile *had, SyncFile *now);
// Keeps a version of a save in the folder `copies`, as sync_put does with what it replaces. true: it is there, whole
bool sync_keep(const char *copies, const char *name, const uint8_t sha[20], const Bytes *b);
// The contents of a save on the card, if they still are those of the scan and look like a save
bool sync_load(const char *root, const SyncFile *f, Bytes *out);
// The saves the game has deleted, one name per line in the file `gone`. path: as the game names the file; what isn't a save of the
// player is left out. true: noted
bool sync_gone_add(const char *gone, const char *path);
bool sync_gone(const char *gone, const char *name);
bool sync_comes_and_goes(const char *name); // QuickSave_<n> or AutoSave_<n>, as the game names them; never one with a name of the player's, nor Honour Mode's
bool sync_is_here(const char *root, const char *name); // is there a file of this name on the card?
bool sync_read(const char *path, SyncList *out); // no file: true and an empty list. false: unreadable
bool sync_write(const char *path, const SyncList *l);
