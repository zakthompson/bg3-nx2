// Files on the SD card. They go straight to the file service, which takes a position with each read: the game reads its
// archives from many threads at once, and the C library's files would make them wait for each other.
#include "../os/linux_api.h"
#include "../os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>
#include <unistd.h>

enum { FIRST = 3, COUNT = 512 };
typedef struct { FsFile f; int64_t at; int flags, used; struct lx_stat st; } File;
static File g_file[COUNT];
static Mutex g_lock;

static int fail(int e) { errno = e; return -1; }
static File *get(int fd) {
    File *f = fd >= FIRST && fd < FIRST + COUNT ? &g_file[fd - FIRST] : NULL;
    if (f && f->used) return f;
    errno = EBADF;
    return NULL;
}

int lx_file_open(const char *path, int flags, int mode) {
    (void)mode;
    struct lx_stat st;
    int there = lx_stat(path, &st) == 0;
    int writes = (flags & LX_O_ACCMODE) != 0;
    if (there && (flags & LX_O_CREAT) && (flags & LX_O_EXCL)) return fail(EEXIST);
    if (there && S_ISDIR(st.mode)) return fail(EISDIR);
    if (!there && flags & LX_O_DIRECTORY) return fail(ENOENT);
    if (there && flags & LX_O_DIRECTORY) return fail(ENOTDIR);
    if (!there && !(flags & LX_O_CREAT)) return fail(ENOENT);

    char native[FS_MAX_PATH];
    FsFileSystem *fs;
    if (fsdevTranslatePath(path, &fs, native)) return fail(ENOENT);
    if (!there) {
        if (R_FAILED(fsFsCreateFile(fs, native, 0, 0))) return fail(ENOENT);
        lx_stat(path, &st);
    }
    FsFile file;
    if (R_FAILED(fsFsOpenFile(fs, native, writes ? FsOpenMode_Read | FsOpenMode_Write | FsOpenMode_Append : FsOpenMode_Read, &file)))
        return fail(EACCES);
    if (writes && flags & LX_O_TRUNC && there) fsFileSetSize(&file, 0);

    mutexLock(&g_lock);
    int i = 0;
    while (i < COUNT && g_file[i].used) i++;
    if (i < COUNT) g_file[i] = (File){.f = file, .flags = flags, .used = 1, .st = st};
    mutexUnlock(&g_lock);
    if (i < COUNT) return i + FIRST;
    fsFileClose(&file);
    return fail(EMFILE);
}
int lx_file_close(int fd) {
    File *f = get(fd);
    if (!f) return -1;
    if ((f->flags & LX_O_ACCMODE) != 0) fsFileFlush(&f->f);
    fsFileClose(&f->f);
    __atomic_store_n(&f->used, 0, __ATOMIC_RELEASE);
    return 0;
}
ssize_t lx_file_pread(int fd, void *buf, size_t n, int64_t off) {
    File *f = get(fd);
    if (!f) return -1;
    u64 got = 0;
    return R_FAILED(fsFileRead(&f->f, off, buf, n, FsReadOption_None, &got)) ? fail(EIO) : (ssize_t)got;
}
ssize_t lx_file_read(int fd, void *buf, size_t n) {
    File *f = get(fd);
    if (!f) return fd == 0 ? 0 : -1;
    ssize_t r = lx_file_pread(fd, buf, n, f->at);
    if (r > 0) f->at += r;
    return r;
}
ssize_t lx_file_write(int fd, const void *buf, size_t n) {
    if (fd == 1 || fd == 2) return (ssize_t)fwrite(buf, 1, n, stderr);
    File *f = get(fd);
    if (!f) return -1;
    if (f->flags & LX_O_APPEND) fsFileGetSize(&f->f, &f->at);
    if (R_FAILED(fsFileWrite(&f->f, f->at, buf, n, FsWriteOption_None))) return fail(EIO);
    f->at += (int64_t)n;
    return (ssize_t)n;
}
int64_t lx_file_lseek(int fd, int64_t off, int whence) {
    File *f = get(fd);
    if (!f) return -1;
    s64 size = 0;
    if (whence == 2 && R_FAILED(fsFileGetSize(&f->f, &size))) return fail(EIO);
    int64_t to = off + (whence == 1 ? f->at : whence == 2 ? size : 0);
    if (to < 0 || whence < 0 || whence > 2) return fail(EINVAL);
    return f->at = to;
}
int lx_file_ftruncate(int fd, int64_t size) {
    File *f = get(fd);
    return !f ? -1 : R_FAILED(fsFileSetSize(&f->f, size)) ? fail(EIO) : 0;
}
int lx_file_sync(int fd) {
    File *f = get(fd);
    return !f ? -1 : R_FAILED(fsFileFlush(&f->f)) ? fail(EIO) : 0;
}
int lx_file_flags(int fd) {
    File *f = get(fd);
    return f ? f->flags & (LX_O_ACCMODE | LX_O_APPEND | LX_O_NONBLOCK) : fd >= 0 && fd < FIRST ? 2 : -1;
}
int lx_file_stat(int fd, struct lx_stat *out) {
    File *f = get(fd);
    s64 size = 0;
    if (!f) return -1;
    if (R_FAILED(fsFileGetSize(&f->f, &size))) return fail(EIO);
    *out = f->st;
    out->size = size;
    out->blocks = (size + 511) / 512;
    return 0;
}
