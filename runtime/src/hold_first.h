#pragma once
// The longest way among the jobs that GameThread waits for goes first (BG3_HOLD_FIRST), and the groups of jobs that a view has;
// see hold_first.c.
void bg3_hold_first_frame(void); // after each frame of the world, on the thread that draws
int bg3_hold_first_off(void);    // 1: just now they are as the game made them
// The groups of the views that GameThread waits for: `each` gets the group, the number of its view, where it is in the view's own
// list and whether it holds GameThread up.
void bg3_view_groups(void (*each)(unsigned char *group, unsigned view, unsigned place, int holds, void *with), void *with);
enum { BG3_VIEW_READERS = 12 };
int bg3_view_readers(unsigned char *to[BG3_VIEW_READERS]); // those with jobs that read the level as it is
