// Lets code written for Linux compile unchanged: its calls go to linux_api.h. Include it after the host's own headers.
#ifndef BG3_LINUX_NAMES_H
#define BG3_LINUX_NAMES_H
#include "linux_api.h"
#include "os.h"
#include <stdio.h>
#include <string.h>

#define LX_ERRNO(e) lx_errno(e)
#define mmap(a, n, p, f, d, o) lx_mmap(a, n, p, f, d, o)
#define munmap(a, n) lx_munmap(a, n)
#define mprotect(a, n, p) lx_mprotect(a, n, p)
#define madvise(a, n, v) lx_madvise(a, n, v)
#define open(p, f, m) lx_open(p, f, m)
#define close(fd) lx_close(fd)
#define read(fd, b, n) lx_read(fd, b, n)
#define write(fd, b, n) lx_write(fd, b, n)
#define pread(fd, b, n, o) lx_pread(fd, b, n, o)
#define lseek(fd, o, w) lx_lseek(fd, o, w)
#define ftruncate(fd, n) lx_ftruncate(fd, n)
#define fdatasync(fd) lx_fdatasync(fd)
#define clock_gettime(c, t) lx_clock_gettime(c, t)

FILE *lx_fopen(const char *path, const char *mode);
FILE *lx_fdopen(int fd, const char *mode);
int lx_fileno(FILE *f);
#define fopen(p, m) lx_fopen(p, m)
#define fdopen(fd, m) lx_fdopen(fd, m)
#undef fileno
#define fileno(f) lx_fileno(f)

#define LX_GETTID() os_tid()
#define LX_FUTEX(w, op, v, t, w2, v3) lx_futex(w, op, v, t)
static inline ssize_t lx_getrandom(void *p, size_t n, unsigned flags) {
    (void)flags;
    os_random(p, n);
    return (ssize_t)n;
}
#define getrandom(p, n, f) lx_getrandom(p, n, f)

struct lx_utsname { char nodename[65], release[65], version[65]; };
static inline int lx_uname(struct lx_utsname *u) {
    snprintf(u->nodename, 65, "bg3-nx2");
    snprintf(u->release, 65, "6.1.0");
    snprintf(u->version, 65, "#1 SMP");
    return 0;
}
#define utsname lx_utsname
#define uname(u) lx_uname(u)
#endif
