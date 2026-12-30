#pragma once
// Folders of the game that aren't there; see missing.c.
void missing_root(const char *folder);       // the game's folder; without it nothing is remembered
int missing_has(const char *path);           // whether a path lies in a folder that is known not to be there
void missing_note(const char *path);         // a file wasn't there: is its folder?
void missing_made(const char *path);         // a folder was made or renamed
