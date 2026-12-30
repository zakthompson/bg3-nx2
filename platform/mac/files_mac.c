// Files and memory for the Mac test harness, straight from macOS.
#include "touch.h"
#include "watch.h"
#include "../os/archive_cache.h"
#include "../os/linux_api.h"
#include "../os/os.h"
#include "../os/pieces.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#undef PROT_NONE
#undef PROT_READ
#undef PROT_WRITE
#undef PROT_EXEC
#undef MAP_SHARED
#undef MAP_PRIVATE
#undef MAP_FIXED
#undef MAP_NORESERVE
#undef MAP_FAILED
#undef MAP_ANONYMOUS
#undef MADV_DONTNEED
#undef MADV_FREE
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>

// Archives are read as on the console, though macOS has a cache of its own.
enum { OPEN = 1024 };
static struct { int id; int64_t size; } g_archive[OPEN];

int lx_file_open(const char *path, int f, int mode) {
    path = watch_way_in(path);
    if (plat_not_on_console(path)) return -1;
    int h = f & 3;
    if (f & LX_O_CREAT) h |= O_CREAT;
    if (f & LX_O_EXCL) h |= O_EXCL;
    if (f & LX_O_TRUNC) h |= O_TRUNC;
    if (f & LX_O_APPEND) h |= O_APPEND;
    if (f & LX_O_NONBLOCK) h |= O_NONBLOCK;
    if (f & LX_O_DIRECTORY) h |= O_DIRECTORY;
    if (f & LX_O_CLOEXEC) h |= O_CLOEXEC;
    int fd = open(path, h, mode), id = h & 3 ? -1 : archive_id(path);
    if (fd >= 0 && fd < OPEN && id >= 0) g_archive[fd].size = lseek(fd, 0, SEEK_END), lseek(fd, 0, SEEK_SET), g_archive[fd].id = id + 1;
    return fd;
}
int lx_file_close(int fd) {
    if (fd >= 0 && fd < OPEN) g_archive[fd].id = 0;
    return close(fd);
}
// With BG3_CARD_MBPS it imitates an SD card of that speed: one read at a time, each taking 0.4 ms and the transfer.
static ssize_t from_file(void *file, void *buf, size_t n, int64_t off) {
    static int speed = -1;
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
    static uint64_t card; // when it is done with everything so far
    if (speed < 0) speed = getenv("BG3_CARD_MBPS") ? atoi(getenv("BG3_CARD_MBPS")) : 0;
    touch_all(buf, n);
    ssize_t r = pread((int)(intptr_t)file, watch_way_in(buf), n, off);
    if (!speed || r <= 0) return r;
    pthread_mutex_lock(&one);
    uint64_t now = os_monotonic_ns();
    card = (card > now ? card : now) + 400000 + (uint64_t)r * 1000 / (uint64_t)speed;
    uint64_t done = card;
    pthread_mutex_unlock(&one);
    os_sleep_ns(done - now);
    return r;
}
ssize_t lx_file_pread(int fd, void *buf, size_t n, int64_t off) {
    if (fd < 0 || fd >= OPEN || !g_archive[fd].id) return touch_all(buf, n), pread(fd, watch_way_in(buf), n, off);
    return archive_read(g_archive[fd].id - 1, g_archive[fd].size, from_file, (void *)(intptr_t)fd, buf, n, off);
}
ssize_t lx_file_read(int fd, void *buf, size_t n) {
    if (fd < 0 || fd >= OPEN || !g_archive[fd].id) return touch_all(buf, n), read(fd, watch_way_in(buf), n);
    int64_t at = lseek(fd, 0, SEEK_CUR);
    ssize_t r = lx_file_pread(fd, buf, n, at);
    if (r > 0) lseek(fd, at + r, SEEK_SET);
    return r;
}
ssize_t lx_file_write(int fd, const void *buf, size_t n) { return touch_all(buf, n), write(fd, watch_way_in(buf), n); }
int64_t lx_file_lseek(int fd, int64_t off, int whence) { return lseek(fd, off, whence); }
int lx_file_ftruncate(int fd, int64_t size) { return ftruncate(fd, size); }
int lx_file_sync(int fd) { return fsync(fd); }
int lx_file_flags(int fd) {
    int h = fcntl(fd, F_GETFL);
    return h < 0 ? -1 : (h & 3) | (h & O_APPEND ? LX_O_APPEND : 0) | (h & O_NONBLOCK ? LX_O_NONBLOCK : 0);
}
int lx_file_stat(int fd, struct lx_stat *out) {
    struct stat st;
    if (fstat(fd, &st)) return -1;
    memset(out, 0, sizeof *out);
    out->dev = (uint64_t)st.st_dev;
    out->ino = st.st_ino;
    out->nlink = st.st_nlink;
    out->mode = st.st_mode;
    out->uid = out->gid = 1000;
    out->size = st.st_size;
    out->blksize = 4096;
    out->blocks = (st.st_size + 511) / 512;
    out->atime = st.st_atime;
    out->mtime = st.st_mtime;
    out->ctime = st.st_ctime;
    return 0;
}

// Pages are 16 KiB here and 4 KiB in the game, so a request that doesn't fit is only applied to whole pages inside it.
enum { PAGE = 0x4000 };
static int whole_pages(void **at, size_t *len) {
    uintptr_t a = ((uintptr_t)*at + PAGE - 1) & ~(uintptr_t)(PAGE - 1);
    uintptr_t b = ((uintptr_t)*at + *len) & ~(uintptr_t)(PAGE - 1);
    *at = (void *)a;
    *len = b > a ? b - a : 0;
    return *len != 0;
}
// BG3_PIECES=1: the same way of giving out memory as on the console, to test it. What isn't announced crashes here too.
static int piece_back(void *at, size_t size) { return touch_new(at, size), watch_new(at, size), mprotect(at, size, PROT_READ | PROT_WRITE); }
static void piece_unback(void *at, size_t size) {
    touch_gone(at, size), watch_gone(at, size);
    if (watch_wanted()) mprotect(at, size, PROT_NONE); // it has to stay the same memory
    else mmap(at, size, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
}
static void start_pieces(void) {
    const size_t size = 32ull << 30;
    uint8_t *p = pieces_wanted() ? mmap(NULL, size + PIECES_ALIGN, PROT_NONE, (watch_wanted() ? MAP_SHARED : MAP_PRIVATE) | MAP_ANON, -1, 0) : MAP_FAILED;
    if (p == MAP_FAILED) return;
    p = (uint8_t *)(((uintptr_t)p + PIECES_ALIGN - 1) & ~(uintptr_t)(PIECES_ALIGN - 1));
    fprintf(stderr, "[mem] in pieces from %p: %s\n", (void *)p, pieces_start(p, size, (PiecesHow){.back = piece_back, .unback = piece_unback}) ? "failed" : "on");
    touch_start();
    if (watch_wanted()) watch_start(p, size);
}
void *lx_mmap(void *at, size_t len, int prot, int flags, int fd, int64_t off) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, start_pieces);
    if (pieces_on() && flags & 0x20) {
        if (flags & 0x10 && pieces_owns(at)) return pieces_replace(at, len, prot & 3) ? errno = ENOMEM, MAP_FAILED : at;
        if (!(flags & (0x10 | 0x100000)) && pieces_too_large(len, prot & 3)) return errno = ENOMEM, MAP_FAILED;
        void *p = !(flags & (0x10 | 0x100000)) && len >= PIECES_LEAST ? pieces_map(len, prot & 3) : NULL;
        if (p) return touch_range(p, len), p;
    }
    int h = flags & 3; // shared, private
    if (flags & 0x20) h |= MAP_ANON;
    if (flags & (0x10 | 0x100000)) {
        if ((uintptr_t)at % PAGE || off % PAGE) {
            fprintf(stderr, "[mem] fixed mmap(%p, 0x%zx) isn't on a 16 KiB boundary\n", at, len);
            errno = EINVAL;
            return MAP_FAILED;
        }
        if (flags & 0x10) h |= MAP_FIXED;
    }
    void *p;
    if (fd >= 0 && off % PAGE && !(flags & 0x10)) { // a place in the file that can't be mapped here: read it, as on the console
        p = mmap(at, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        for (size_t done = 0; p != MAP_FAILED && done < len;) {
            ssize_t n = lx_file_pread(fd, (char *)p + done, len - done, off + (int64_t)done);
            if (n <= 0) break;
            done += (size_t)n;
        }
        if (p != MAP_FAILED && !(prot & PROT_WRITE)) mprotect(p, len, prot & 3);
    } else p = mmap(at, len, prot & 3, h, fd, off);
    static int log = -1;
    if (log < 0) log = getenv("BG3_LOG_MEM") != NULL;
    if (log) fprintf(stderr, "[mem] mmap(%p, 0x%zx, prot %d, flags 0x%x, fd %d, 0x%llx) = %p\n", at, len, prot, flags, fd, off, p);
    if (flags & 0x100000 && p != at && p != MAP_FAILED) {
        munmap(p, len);
        errno = EEXIST;
        return MAP_FAILED;
    }
    return p;
}
int lx_munmap(void *at, size_t len) {
    if (pieces_owns(at)) return pieces_unmap(at, len), 0;
    return whole_pages(&at, &len) ? munmap(at, len) : 0;
}
int lx_mprotect(void *at, size_t len, int prot) {
    if (pieces_owns(at)) return pieces_protect(at, len, prot & 3);
    return whole_pages(&at, &len) ? mprotect(at, len, prot & 3) : 0;
}
int lx_madvise(void *at, size_t len, int advice) {
    if (pieces_owns(at)) return pieces_advise(at, len, advice);
    if (!whole_pages(&at, &len)) return 0;
    if (advice == 4) { // MADV_DONTNEED must read as zero afterwards
        void *p = mmap(at, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
        return p == MAP_FAILED ? -1 : 0;
    }
    return advice == 8 ? madvise(at, len, MADV_FREE) : 0;
}
