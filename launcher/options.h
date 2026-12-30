// The options of the launcher's page, and settings.txt, through which they reach the game (read_settings in platform/switch2/main.c).
// The first choice of each option is the default and writes nothing, so that what is best is decided in main.c alone.
#ifndef BG3_LAUNCHER_OPTIONS_H
#define BG3_LAUNCHER_OPTIONS_H
#include <stddef.h>
enum { CHOICES_MAX = 4, OPTIONS_MAX = 12 };
typedef struct {
    const char *label;
    const char *settings; // "NAME=value|NAME=value"; NULL: the default
    const char *cost;     // what the player should know before choosing it
} Choice;
typedef struct { const char *label; Choice choice[CHOICES_MAX]; } Option;
extern const Option bg3_options[];
extern const int bg3_option_count;

int options_choices(const Option *o);
// Which choice of each option the file has. An option whose lines are missing, or have values that no choice has, is at 0.
void options_read(const char *path, int picked[OPTIONS_MAX]);
// Writes them. Lines of the file that belong to no option stay as they are. Either all of it is written or the old file stays. 0: fine
int options_write(const char *path, const int picked[OPTIONS_MAX]);
// For the launcher's start: takes out what an earlier version wrote for choices that are gone; the other choices stay. Without any the file isn't touched. 0: fine
int options_tidy(const char *path);
#endif
