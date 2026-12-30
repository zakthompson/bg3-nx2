// See log_folder.h.
#include "log_folder.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
enum { AT_ONCE = 10, HIGHEST = 100000000 };
static int number(const char *name) { // 0: not one of ours
    const size_t n = strlen(name);
    return n && n < 9 && name[0] != '0' && strspn(name, "0123456789") == n ? atoi(name) : 0;
}
// Only files: a folder in it isn't ours, and then the whole one stays.
static void take_away(const char *folder) {
    DIR *d = opendir(folder);
    if (!d) return;
    char path[512];
    for (struct dirent *e; (e = readdir(d));)
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && snprintf(path, sizeof path, "%s/%s", folder, e->d_name) < (int)sizeof path) unlink(path);
    closedir(d), rmdir(folder);
}
int log_folder_new(const char *logs, int keep, char *out, size_t room) {
    int highest = 0, old[AT_ONCE], n = 0;
    for (int pass = 0; pass < (keep > 0 ? 2 : 1); pass++) {
        DIR *d = opendir(logs);
        if (!d) break;
        for (struct dirent *e; (e = readdir(d));) {
            const int is = number(e->d_name);
            if (!pass && is > highest) highest = is;
            if (pass && is && is <= highest + 1 - keep && n < AT_ONCE) old[n++] = is;
        }
        closedir(d);
    }
    char folder[400];
    while (n) if (snprintf(folder, sizeof folder, "%s/%d", logs, old[--n]) < (int)sizeof folder) take_away(folder);
    for (int i = 1; i < 100 && highest + i < HIGHEST; i++)
        if (snprintf(out, room, "%s/%d", logs, highest + i) >= (int)room) return 0;
        else if (!mkdir(out, 0777)) return highest + i;
    return 0;
}
