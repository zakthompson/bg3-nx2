// Controller, sound and system events. Each platform has its own plat_poll and bg3_android_audio_*.
#ifndef BG3_PLATFORM_DEVICES_H
#define BG3_PLATFORM_DEVICES_H
#include <stdint.h>

// SDL's numbers for the buttons, which are the bits of Pad.buttons too, and for the axes.
enum { PAD_A, PAD_B, PAD_X, PAD_Y, PAD_BACK, PAD_GUIDE, PAD_START, PAD_L3, PAD_R3, PAD_L, PAD_R, PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_BUTTONS };
enum { PAD_LX, PAD_LY, PAD_RX, PAD_RY, PAD_LT, PAD_RT, PAD_AXES };
typedef struct { uint32_t buttons; int16_t axis[PAD_AXES]; } Pad; // down is positive, as in SDL

void plat_poll(void);            // called by the game's thread that asks SDL for events, before it gets them
void plat_ask_text(void);        // a field of the game waits for text: whatever is typed goes to events_text. Doesn't wait for it
void pad_update(const Pad *now); // sends the game what changed since the last call
#endif
