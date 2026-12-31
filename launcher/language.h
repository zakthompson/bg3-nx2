// The languages of the game's texts; its voices are English in all of them. Which one it takes stands in Data/Localization/language.lsx.
// English belongs to the game's files (game_files.c); each other one is a small depot of its own on Steam. They can lie side by side: the
// game opens only the folder of its language.
#pragma once
#include "game_files.h"
#include <stdbool.h>
typedef struct {
    const char *name;    // for the page
    const char *own;     // as its speakers call it
    const char *in_game; // in language.lsx
    uint32_t depot;      // 0: with the game
    uint64_t manifest;
    GameFile files[2];   // without language.lsx; the second is for a script of its own: the font
} Language;
extern const Language bg3_languages[];
extern const int bg3_language_count;
#define LANGUAGE_FILE "Data/Localization/language.lsx"
int language_files(const Language *l);                // how many
int language_now(const char *game);                   // the game's language; -1: the file isn't there, or names none of these
bool language_there(const char *game, int language);  // its files, by their sizes
bool language_set(const char *game, int language);    // only that name in the file changes. false: it is as before
