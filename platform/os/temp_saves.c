// The game makes the parts of a save in Temp/<campaign>__<save>/, puts them into one file there, copies that to the other saves and
// then deletes the folder. If it is ended in between, the folder stays for good, 70 MB each in Act 3. The next start removes it here,
// before the game runs. One is kept: if the whole file is in it and the other saves don't have it.
#include "temp_saves.h"
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { PATH = 1024, DEEP = 4 };
#define GAME "Larian Studios/Baldur's Gate 3/"

static int remove_all(const char *folder, int deep, double *bytes) { // 1: it is gone
    DIR *d = opendir(folder);
    if (!d) return 0;
    char path[PATH];
    for (struct dirent *e; (e = readdir(d));) {
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (snprintf(path, sizeof path, "%s/%s", folder, e->d_name) >= PATH || lstat(path, &st)) continue;
        if (S_ISDIR(st.st_mode)) { if (deep) remove_all(path, deep - 1, bytes); }
        else if (!unlink(path)) *bytes += (double)st.st_size;
    }
    closedir(d);
    return !rmdir(folder);
}
static int only_copy(const char *user, const char *folder, const char *name) {
    DIR *d = opendir(folder);
    int only = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        const size_t n = strlen(e->d_name);
        char path[PATH];
        struct stat here, there;
        if (n < 5 || strcmp(e->d_name + n - 4, ".lsv") || snprintf(path, sizeof path, "%s/%s", folder, e->d_name) >= PATH || stat(path, &here) || !here.st_size) continue;
        if (snprintf(path, sizeof path, "%s/" GAME "PlayerProfiles/Public/Savegames/Story/%s/%s", user, name, e->d_name) >= PATH) { only = 1; continue; }
        if (stat(path, &there) || there.st_size < here.st_size) only = 1;
    }
    if (d) closedir(d);
    return only;
}
int bg3_temp_saves(const char *user) {
    char temp[PATH], path[PATH], next[256];
    int gone = 0;
    double bytes = 0;
    if (snprintf(temp, sizeof temp, "%s/" GAME "Temp", user) >= PATH) return 0;
    for (int skip = 0;;) { // a folder isn't read on after something in it was deleted
        DIR *d = opendir(temp);
        int at = 0, found = 0;
        if (!d) break;
        for (struct dirent *e; !found && (e = readdir(d));)
            if (strstr(e->d_name, "__") && strlen(e->d_name) < sizeof next && at++ == skip) strcpy(next, e->d_name), found = 1; // not Temp/Story
        closedir(d);
        if (!found) break;
        if (snprintf(path, sizeof path, "%s/%s", temp, next) >= PATH) { skip++; continue; }
        if (only_copy(user, path, next)) fprintf(stderr, "[save] an unfinished save stays, the others don't have it\n"), skip++;
        else if (remove_all(path, DEEP, &bytes)) gone++;
        else skip++;
    }
    if (gone) fprintf(stderr, "[save] what %d unfinished saves had left is gone: %.1f MB\n", gone, bytes / 1e6);
    return gone;
}
