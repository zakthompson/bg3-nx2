#pragma once
#include <stdint.h>
uint64_t bg3_story_import(const char *name); // the address the game gets for this import instead of the story engine's own, or 0
int bg3_story_pressed(void); // the left stick was pressed: 1 if the lines waited for that, and it isn't for the game
