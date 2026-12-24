// Files and memory for the Mac test harness, straight from macOS.
#include "../os/linux_api.h"
#include "../os/os.h"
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
#include <sys/mman.h>
#include <sys/stat.h>

int lx_file_open(const char *path, int f, int mode) {
    int h = f & 3;
    if (f & LX_O_CREAT) h |= O_CREAT;
    if (f & LX_O_EXCL) h |= O_EXCL;
    if (f & LX_O_TRUNC) h |= O_TRUNC;
    if (f & LX_O_APPEND) h |= O_APPEND;
    if (f & LX_O_NONBLOCK) h |= O_NONBLOCK;
    if (f & LX_O_DIRECTORY) h |= O_DIRECTORY;
    if (f & LX_O_CLOEXEC) h |= O_CLOEXEC;
    return open(path, h, mode);
}
int lx_file_close(int fd) { return close(fd); }
ssize_t lx_file_read(int fd, void *buf, size_t n) { return read(fd, buf, n); }
ssize_t lx_file_write(int fd, const void *buf, size_t n) { return write(fd, buf, n); }
ssize_t lx_file_pread(int fd, void *buf, size_t n, int64_t off) { return pread(fd, buf, n, off); }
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
void *lx_mmap(void *at, size_t len, int prot, int flags, int fd, int64_t off) {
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
            ssize_t n = pread(fd, (char *)p + done, len - done, off + (int64_t)done);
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
int lx_munmap(void *at, size_t len) { return whole_pages(&at, &len) ? munmap(at, len) : 0; }
int lx_mprotect(void *at, size_t len, int prot) { return whole_pages(&at, &len) ? mprotect(at, len, prot & 3) : 0; }
int lx_madvise(void *at, size_t len, int advice) {
    if (!whole_pages(&at, &len)) return 0;
    if (advice == 4) { // MADV_DONTNEED must read as zero afterwards
        void *p = mmap(at, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
        return p == MAP_FAILED ? -1 : 0;
    }
    return advice == 8 ? madvise(at, len, MADV_FREE) : 0;
}
