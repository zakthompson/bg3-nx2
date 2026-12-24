// C files on top of the descriptors in linux_api.h, so that the game can use one with the other's calls.
#include "linux_api.h"
#include <stdio.h>
#include <string.h>

#ifdef __APPLE__
typedef int FunopenSize;
#else
typedef size_t FunopenSize; // newlib's
#endif
static int on_read(void *c, char *buf, FunopenSize n) { return (int)lx_read((int)(intptr_t)c, buf, (size_t)n); }
static int on_write(void *c, const char *buf, FunopenSize n) { return (int)lx_write((int)(intptr_t)c, buf, (size_t)n); }
static fpos_t on_seek(void *c, fpos_t to, int whence) { return (fpos_t)lx_lseek((int)(intptr_t)c, (int64_t)to, whence); }
static int on_close(void *c) { return lx_close((int)(intptr_t)c); }

static int flags_of(const char *mode) {
    int plus = strchr(mode, '+') != NULL;
    switch (mode[0]) {
    case 'r': return plus ? 2 : 0;
    case 'w': return (plus ? 2 : 1) | LX_O_CREAT | LX_O_TRUNC;
    case 'a': return (plus ? 2 : 1) | LX_O_CREAT | LX_O_APPEND;
    default: return -1;
    }
}
FILE *lx_fdopen(int fd, const char *mode) {
    int flags = mode ? flags_of(mode) : -1;
    if (flags < 0) {
        errno = EINVAL;
        return NULL;
    }
    int how = flags & LX_O_ACCMODE;
    FILE *f = funopen((void *)(intptr_t)fd, how == 1 ? NULL : on_read, how == 0 ? NULL : on_write, on_seek, on_close);
    if (f) setvbuf(f, NULL, _IOFBF, 0x8000);
    return f;
}
FILE *lx_fopen(const char *path, const char *mode) {
    int flags = mode ? flags_of(mode) : -1;
    int fd = flags < 0 ? (errno = EINVAL, -1) : lx_open(path, flags, 0666);
    if (fd < 0) return NULL;
    FILE *f = lx_fdopen(fd, mode);
    if (!f) lx_close(fd);
    return f;
}
int lx_fileno(FILE *f) {
    if (f == stdin) return 0;
    if (f == stdout) return 1;
    if (f == stderr) return 2;
    return (int)(intptr_t)f->_cookie;
}
