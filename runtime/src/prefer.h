#pragma once
// Threads that hold up the frame go first; see prefer.c.
void bg3_prefer_frame(void); // to be called with every frame of the world
