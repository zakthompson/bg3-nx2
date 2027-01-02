// The C library's files on the card, with the names of card_names.h: takes the place of sdmc: in its table of devices.
#include "../os/card_names.h"
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <sys/iosupport.h>
enum { LONG = 1024, NAME = 256 };
static devoptab_t g_card; // everything that isn't below stays the library's own
static const devoptab_t *g_own;

#define PATH(p, otherwise) char p##_[LONG]; const char *p##_card = card_path(p, p##_, sizeof p##_); if (!p##_card) return r->_errno = ENAMETOOLONG, otherwise
static int c_open(struct _reent *r, void *f, const char *path, int flags, int mode) { PATH(path, -1); return g_own->open_r(r, f, path_card, flags, mode); }
static int c_stat(struct _reent *r, const char *path, struct stat *st) { PATH(path, -1); return g_own->stat_r(r, path_card, st); }
static int c_lstat(struct _reent *r, const char *path, struct stat *st) { PATH(path, -1); return g_own->lstat_r(r, path_card, st); }
static int c_unlink(struct _reent *r, const char *path) { PATH(path, -1); return g_own->unlink_r(r, path_card); }
static int c_chdir(struct _reent *r, const char *path) { PATH(path, -1); return g_own->chdir_r(r, path_card); }
static int c_rmdir(struct _reent *r, const char *path) { PATH(path, -1); return g_own->rmdir_r(r, path_card); }
static int c_mkdir(struct _reent *r, const char *path, int mode) { PATH(path, -1); return g_own->mkdir_r(r, path_card, mode); }
static int c_rename(struct _reent *r, const char *from, const char *to) { PATH(from, -1); PATH(to, -1); return g_own->rename_r(r, from_card, to_card); }
static int c_utimes(struct _reent *r, const char *path, const struct timeval t[2]) { PATH(path, -1); return g_own->utimes_r(r, path_card, t); }
static char *folder_of(DIR_ITER *d) { return (char *)d->dirStruct + g_own->dirStateSize; } // its real name, behind what the library keeps
static DIR_ITER *c_diropen(struct _reent *r, DIR_ITER *d, const char *path) {
    PATH(path, NULL);
    size_t end = strlen(path);
    while (end && path[end - 1] == '/') end--;
    size_t at = end;
    while (at && path[at - 1] != '/') at--;
    const size_t n = end - at < NAME ? end - at : 0;
    memcpy(folder_of(d), path + at, n), folder_of(d)[n] = 0;
    return g_own->diropen_r(r, d, path_card);
}
static int c_dirnext(struct _reent *r, DIR_ITER *d, char *name, struct stat *st) {
    for (;;) {
        const int e = g_own->dirnext_r(r, d, name, st);
        if (e) return e;
        bool raw = false;
        for (const char *p = name; *p && !raw; p++) raw = (unsigned char)*p >= 0x80;
        if (raw) continue; // from a computer, if a system lists it at all: it couldn't be opened by this name, and one such file would stop the sync
        return card_name_read(name, folder_of(d)), 0;
    }
}
void card_names_start(void) {
    const int at = FindDevice("sdmc:");
    if (g_own || at < 0) return;
    g_own = devoptab_list[at], g_card = *g_own, g_card.dirStateSize += NAME;
#define MINE(what) if (g_own->what##_r) g_card.what##_r = c_##what
    MINE(open); MINE(stat); MINE(lstat); MINE(unlink); MINE(chdir); MINE(rmdir); MINE(mkdir); MINE(rename); MINE(utimes); MINE(diropen); MINE(dirnext);
    devoptab_list[at] = &g_card;
}
