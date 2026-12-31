// Is the game on the card, complete and in the version that the port is made for? By names and sizes only, so it takes no time;
// the three program files are checked properly when they are translated (rt/src/translate.rs).
#pragma once
#include <stdint.h>
typedef struct { const char *path; uint64_t size; } GameFile;
extern const GameFile bg3_game_files[];
extern const int bg3_game_file_count;
typedef struct {
    int there;            // files with the right size
    int missing, wrong;   // wrong: there, but of another size. Cut short, or of another version
    int too_large;        // how many of the missing and wrong ones are over 4 GB, which a FAT32 card only holds in parts (big_file.h)
    int other_version;    // the program itself is complete in another version, as far as its size tells
    uint64_t bytes;       // of the missing and wrong ones
    const char *first;    // the first missing or wrong one
    int language;         // of the game's texts, language.h; -1: not known
    int no_language;      // that language's own files aren't there, or not complete. Not among the ones above
    int joined;           // large files that were in parts from a computer and are one now
} GameLook;
int game_look(const char *game, GameLook *l); // `game` has the folders bin and Data. 1: everything is there. Large files that were copied in parts become one
