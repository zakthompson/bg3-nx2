#pragma once
// BG3_SET=<where>=<what>[,…]: reads or changes the game's own numbers while its world is shown; see game_set.c.
// To be called with every frame of the world.
void bg3_game_set_frame(void);
