#ifndef BG3_FIRST_SETTINGS_H
#define BG3_FIRST_SETTINGS_H
// Writes graphics settings that suit the console, unless the player has some. `user` is the game's folder for saves.
// Settings that a later version of this program adds go into the player's file once; what they choose afterwards stays.
// BG3_SETTINGS="Name=1 Other=2" is for one start: the next one has the player's own settings again.
// BG3_UPSCALER=1 or 2: FSR 1 or 2, the same way (the launcher's option; BG3_SETTINGS has other things in it there).
void bg3_first_settings(const char *user);
#endif
