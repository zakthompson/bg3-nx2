// Names on the console's card. Its file service takes names as UTF-8, but not rightly: with letters outside ASCII some are refused (0x202), and the
// others can be made and opened but are missing when their folder is listed (measured on system 20.0.0). The game names saves after the character and the
// place, in its language. So such names lie on the card in plain letters, and everything above sees the real ones.
//
// "Zoë-1" is "Zo%bv%-1": between two % stand the letters, each in as many characters as it has bytes in UTF-8, as a whole path may only have 257. A % itself
// is %% in a name that has such letters. And as the game calls the file in a save's folder like the end of the folder's name, "Zoë-1__Höhle/Höhle.lsv", the
// file is just "%=%.lsv". Names in ASCII stay as they are, unless they look just like such a one.
#ifndef BG3_CARD_NAMES_H
#define BG3_CARD_NAMES_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// The path as it is on the card: `path` itself if there is nothing to change, otherwise `out`. NULL: too long (errno)
const char *card_path(const char *path, char *out, size_t size);
// One name from a folder's list as it is meant, in place, with room for 256 bytes. folder: the folder's own real name, or NULL
void card_name_read(char *name, const char *folder);
#ifdef __SWITCH__
void card_names_start(void); // from now on for all of the C library's files on sdmc:
#endif
#ifdef __cplusplus
}
#endif
#endif
