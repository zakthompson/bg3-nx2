#ifndef BG3_LOG_FOLDER_H
#define BG3_LOG_FOLDER_H
#include <stddef.h>
// Makes the folder for this start's log, <logs>/<number>, one above the highest there is, and gives its path. 0: couldn't.
// `keep`: how many of the newest stay, this one included; 0: all. Older ones are deleted with what is in them, a few at each start.
int log_folder_new(const char *logs, int keep, char *out, size_t room);
#endif
