// Files on the SD card. They go straight to the file service, which takes a position with each read: the game reads its
// archives from many threads at once, and the C library's files would make them wait for each other.
#include "../os/archive_cache.h"
#include "../os/card_names.h"
#include "../os/pieces.h"
#include "../os/linux_api.h"
#include "../os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>
#include <unistd.h>

enum { FIRST = 3, COUNT = 512 };
typedef struct { FsFile f; int64_t at; int flags, used, shared; struct lx_stat st; int cached; } File; // cached: archive_id + 1
static File g_file[COUNT];
static Mutex g_lock;

// The game opens its archives again for every piece it maps, thousands of times a minute, and each opening takes the
// file service several calls. So archives stay open, and every descriptor for one uses the same file.
typedef struct { char *path; FsFile f; struct lx_stat st; int id; } Archive;
static Archive g_archive[128];
static int g_archives;
static Mutex g_archive_lock;

// Where the file service finds it
static int on_card(const char *path, FsFileSystem **fs, char native[FS_MAX_PATH]) {
    char plain[1024];
    path = card_path(path, plain, sizeof plain);
    return path ? fsdevTranslatePath(path, fs, native) : -1;
}
static int is_archive(const char *path) {
    size_t n = strlen(path);
    return n > 4 && !strcmp(path + n - 4, ".pak");
}
static const Archive *archive(const char *path) {
    int n = __atomic_load_n(&g_archives, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++)
        if (!strcmp(g_archive[i].path, path)) return &g_archive[i];
    return NULL;
}
// Opens it if need be. NULL: no such file, or no more room.
static const Archive *open_archive(const char *path) {
    const Archive *found = archive(path);
    if (found) return found;
    mutexLock(&g_archive_lock);
    if (!(found = archive(path)) && g_archives < (int)(sizeof g_archive / sizeof *g_archive)) {
        Archive a;
        char native[FS_MAX_PATH];
        FsFileSystem *fs;
        if (lx_stat(path, &a.st) == 0 && on_card(path, &fs, native) == 0 &&
            R_SUCCEEDED(fsFsOpenFile(fs, native, FsOpenMode_Read, &a.f))) {
            a.id = archive_id(path);
            if ((a.path = strdup(path))) {
                g_archive[g_archives] = a;
                found = &g_archive[g_archives];
                __atomic_store_n(&g_archives, g_archives + 1, __ATOMIC_RELEASE);
            } else fsFileClose(&a.f);
        }
    }
    mutexUnlock(&g_archive_lock);
    return found;
}
int plat_known_file(const char *path, struct lx_stat *out) {
    const Archive *a = is_archive(path) ? archive(path) : NULL;
    if (a) *out = a->st;
    return a != NULL;
}

static int fail(int e) { errno = e; return -1; }
static File *get(int fd) {
    File *f = fd >= FIRST && fd < FIRST + COUNT ? &g_file[fd - FIRST] : NULL;
    if (f && f->used) return f;
    errno = EBADF;
    return NULL;
}

static int add(File f) {
    mutexLock(&g_lock);
    int i = 0;
    while (i < COUNT && g_file[i].used) i++;
    if (i < COUNT) g_file[i] = f;
    mutexUnlock(&g_lock);
    return i < COUNT ? i + FIRST : fail(EMFILE);
}

int lx_file_open(const char *path, int flags, int mode) {
    (void)mode;
    if (is_archive(path) && (flags & LX_O_ACCMODE) == 0) {
        const Archive *a = open_archive(path);
        if (a) return add((File){.f = a->f, .flags = flags, .used = 1, .shared = 1, .st = a->st, .cached = a->id + 1});
    }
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
    if (on_card(path, &fs, native)) return fail(ENOENT);
    if (!there) {
        if (R_FAILED(fsFsCreateFile(fs, native, 0, 0))) return fail(ENOENT);
        lx_stat(path, &st);
    }
    FsFile file;
    if (R_FAILED(fsFsOpenFile(fs, native, writes ? FsOpenMode_Read | FsOpenMode_Write | FsOpenMode_Append : FsOpenMode_Read, &file)))
        return fail(EACCES);
    if (writes && flags & LX_O_TRUNC && there) fsFileSetSize(&file, 0);

    int fd = add((File){.f = file, .flags = flags, .used = 1, .st = st});
    if (fd < 0) fsFileClose(&file);
    return fd;
}
int lx_file_close(int fd) {
    File *f = get(fd);
    if (!f) return -1;
    if ((f->flags & LX_O_ACCMODE) != 0) fsFileFlush(&f->f);
    if (!f->shared) fsFileClose(&f->f);
    __atomic_store_n(&f->used, 0, __ATOMIC_RELEASE);
    return 0;
}
// The file service may refuse memory that was mapped in pieces. Then it goes through other memory.
enum { STEP = 256 << 10 };
static uint8_t *other_memory(const char *what, Result rc) {
    static int told;
    if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) fprintf(stderr, "[file] can't %s a piece directly: 0x%x\n", what, rc);
    return malloc(STEP);
}
static ssize_t from_file(void *file, void *buf, size_t n, int64_t off) {
    u64 got = 0;
    Result rc = fsFileRead(file, off, buf, n, FsReadOption_None, &got);
    if (R_SUCCEEDED(rc)) return (ssize_t)got;
    uint8_t *by = pieces_owns(buf) ? other_memory("read into", rc) : NULL;
    if (!by) return fail(EIO);
    size_t done = 0;
    while (done < n) {
        const size_t want = n - done < STEP ? n - done : STEP;
        if (R_FAILED(rc = fsFileRead(file, off + (s64)done, by, want, FsReadOption_None, &got))) break;
        memcpy((uint8_t *)buf + done, by, got);
        done += got;
        if (got < want) break;
    }
    free(by);
    return R_FAILED(rc) ? fail(EIO) : (ssize_t)done;
}
static Result to_file(FsFile *file, int64_t off, const void *buf, size_t n) {
    Result rc = fsFileWrite(file, off, buf, n, FsWriteOption_None);
    uint8_t *by = R_FAILED(rc) && pieces_owns(buf) ? other_memory("write from", rc) : NULL;
    if (!by) return rc;
    rc = 0;
    for (size_t done = 0; done < n && R_SUCCEEDED(rc); done += STEP) {
        const size_t want = n - done < STEP ? n - done : STEP;
        memcpy(by, (const uint8_t *)buf + done, want);
        rc = fsFileWrite(file, off + (s64)done, by, want, FsWriteOption_None);
    }
    free(by);
    return rc;
}
ssize_t lx_file_pread(int fd, void *buf, size_t n, int64_t off) {
    File *f = get(fd);
    if (!f) return -1;
    return f->cached ? archive_read(f->cached - 1, f->st.size, from_file, &f->f, buf, n, off) : from_file(&f->f, buf, n, off);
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
    if (R_FAILED(to_file(&f->f, f->at, buf, n))) return fail(EIO);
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
