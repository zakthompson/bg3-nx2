// Sends the game's saves to the Steam cloud while it runs, soon after each one is written, and before the program ends. Never fetches:
// that is for the launcher, before the game starts. See launcher/steam_run.h.
#ifndef BG3_SAVE_SENDER_H
#define BG3_SAVE_SENDER_H
#include <stdbool.h>
// key: the launcher's file with the sign-in; without one nothing happens. user: the folder with "Larian Studios". state: the launcher's sync.txt
void save_sender_start(const char *key, const char *user, const char *state);
void save_sender_written(void);       // a save has been closed
void save_sender_deleted(const char *path); // the game has deleted a file
void save_sender_finish(int seconds); // sends what is still to be sent, for so long at most
bool os_network(int on);              // of the platform: before a connection and after it
#endif
