#pragma once
// Compares two ways of doing something within one run; see vk_ab.c.
int bg3_ab_off(const char *name);                       // 1: `name` is to be done the old way just now
void bg3_ab_frame(double ms, unsigned long long world); // after each frame; `world`: how many frames had the world in them
int bg3_ab_side(void); // 1: an off turn, whatever is switched
