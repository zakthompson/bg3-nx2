#pragma once
// Finished pictures wait for their turn on the screen, and how long each really stays there; see vk_buffer.c.
#include <stdint.h>
uint32_t bg3_buffer_images(uint32_t asked); // how many pictures the screen's chain needs
int bg3_buffer_holds(int cap); // with every picture: 1 if the screen holds the rate, so that nobody has to sleep for it
int bg3_buffer_rate(void); // pictures per second that the screen holds just now; 0: it doesn't
void bg3_shown_present(void); // with every picture: starts the measuring, if it is wanted
