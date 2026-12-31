// Files over 4 GB on a card formatted as FAT32, which has none. The console's file service knows a way of its own: a folder with a mark on it, in
// which the parts lie as 00, 01, and so on. Every program sees one ordinary file with its whole size, the game and other homebrew alike.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define BIG_PART 4294901760u // all parts but the last have exactly this size: 4 GB less 64 KB
bool big_file_make(const char *path);                // a new, empty file of this kind; it gets its parts as it grows
bool big_file_join(const char *path, uint64_t size); // a folder with all of the parts, copied from a computer, becomes one file. false: some are missing, or it isn't such a folder
bool big_file_clear(const char *path);               // deletes such a folder that isn't one file yet; nothing else that may be in it, and then it stays
#ifdef __cplusplus
}
#endif
