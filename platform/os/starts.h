// The ways to start the game that the console program offers, one per line of a text file:
//   Last save, full 720p | BG3_ARGS=-continueGame | BG3_SETTINGS=ResolutionUpscaleType=0
// First what the screen shows, then settings that become environment variables. Lines that start with # are comments.
#ifndef BG3_STARTS_H
#define BG3_STARTS_H
enum { STARTS_MAX = 16 };
typedef struct { char title[80], settings[1000]; } Start;

int starts_read(const char *path, Start *out); // how many, at most STARTS_MAX; 0 also when there is no such file
void starts_use(const Start *s);
#endif
