#pragma once
// How long the two largest passes take to record, for each draw; see pass_time.c.
void bg3_pass_begins(int kind); // 0: none of the two, 1: depth only, 2: the picture
void bg3_pass_draw(void);
void bg3_pass_ends(void);
void bg3_pass_frame(void);
