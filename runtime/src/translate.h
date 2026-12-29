#pragma once
// Translates the game's three program files in the folder `bin` into the image `to`, which nxi_load.c loads. For the first start
// on the console; on a computer tools/build_aot.sh makes the same file. An old one stays until the new one is complete.
// 0: done
int bg3_translate(const char *bin, const char *to, int threads);
int bg3_translate_percent(void);   // of the one that is running, from any thread
void bg3_translate_stop(int stop); // 1: a running one ends early and changes nothing, new ones too. 0: allowed again
int bg3_translation_fits(const char *nxi); // complete, and made by this very translator
