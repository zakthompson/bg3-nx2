// See big_file.h.
#include "big_file.h"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __SWITCH__
#include <switch.h>
static bool make(const char *path) { return R_SUCCEEDED(fsdevCreateFile(path, 0, FsCreateOption_BigFile)); }
static bool mark(const char *path) { return R_SUCCEEDED(fsdevSetConcatenationFileAttribute(path)); }
#elif !defined BIG_FILE_TEST // the Mac has nothing like it, and needs nothing
static bool make(const char *path) { FILE *f = fopen(path, "wbx"); return f && !fclose(f); }
static bool mark(const char *path) { (void)path; return false; }
#endif
enum { MOST = 100 };
static bool named(const char *path, const char *before, int n, char out[700]) { return snprintf(out, 700, "%s/%s%02d", path, before, n) < 700; }
static bool part(const char *path, int n, char out[700]) { return named(path, "", n, out); }

bool big_file_make(const char *path) { return make(path); }
bool big_file_join(const char *path, uint64_t size) {
    char p[700];
    struct stat st;
    if (stat(path, &st) || !S_ISDIR(st.st_mode)) return false;
    int n = 0;
    for (uint64_t left = size; left; n++) {
        const uint64_t want = left < BIG_PART ? left : BIG_PART;
        if (n == MOST || !part(path, n, p) || stat(p, &st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size != want) return false;
        left -= want;
    }
    if (part(path, n, p) && !stat(p, &st)) return false; // one too many: of another file
    return mark(path);
}
bool big_file_clear(const char *path) {
    char p[700];
    struct stat st;
    if (stat(path, &st) || !S_ISDIR(st.st_mode)) return false;
    for (int n = 0; n < MOST; n++) {
        if (part(path, n, p) && !stat(p, &st) && S_ISREG(st.st_mode)) unlink(p);
        if (named(path, "._", n, p)) unlink(p); // a Mac adds these, and the next
    }
    if (snprintf(p, sizeof p, "%s/.DS_Store", path) < (int)sizeof p) unlink(p);
    return !rmdir(path);
}
