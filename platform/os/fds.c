// Descriptors that aren't files: open folders, /dev/urandom, and pipes, socket pairs, UDP sockets, eventfd, timerfd and epoll inside this
// process.
// They are for waking threads up, not for moving much data, so one lock covers them all.
#include "linux_api.h"
#include "os.h"
#include "sync.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FIRST = 800, COUNT = 224 }; // fits in select()'s 1024
enum { IN = 1, OUT = 4, ERR = 8, HUP = 16, NVAL = 32, ONESHOT = 1 << 30, EDGE = 1u << 31 };
enum { FREE, PIPE_READ, PIPE_WRITE, PAIR, SOCKET, EVENT, TIMER, EPOLL, FOLDER, RANDOM };
#define EFD_SEMAPHORE 1

typedef struct { uint8_t *data; size_t head, used, cap; int readers, writers; } Buf;
typedef struct Packet { struct Packet *next; size_t size; uint16_t from; uint8_t data[]; } Packet;
typedef struct { int fd; uint32_t events, seen; uint64_t data; int used; } Watch;
typedef struct {
    int kind, flags;
    uint32_t changes;       // counts whatever may have made it ready, for edge-triggered watches
    Buf *in, *out;
    uint64_t value;         // eventfd
    uint64_t at, interval;  // timerfd: next expiry on the monotonic clock, 0 when off
    int clock;
    uint16_t port, peer;    // socket: its own port and the one it is connected to, 0 when it has none
    uint8_t shut;           // socket: 1 for receiving, 2 for sending
    Packet *first, *last;
    size_t queued;          // bytes in its packets
    uint64_t patience;      // how long receiving waits, 0: forever
    Watch *watch;
    int watches;
    lx_DIR *dir;
    struct lx_dirent *held; // read, but didn't fit in the caller's buffer
    struct lx_stat st;
} Fd;

static Fd g_fd[COUNT];
static GuestMutex g_lock;
static GuestCond g_changed = {.clock = LX_CLOCK_MONOTONIC};

static Fd *get(int fd) {
    return fd >= FIRST && fd < FIRST + COUNT && g_fd[fd - FIRST].kind ? &g_fd[fd - FIRST] : NULL;
}
static int fail(int e) {
    errno = e;
    return -1;
}
static int add(int kind, int flags) {
    for (int i = 0; i < COUNT; i++)
        if (!g_fd[i].kind) {
            uint32_t changes = g_fd[i].changes;
            g_fd[i] = (Fd){.kind = kind, .flags = flags, .changes = changes + 1};
            return FIRST + i;
        }
    return fail(EMFILE);
}
static void changed(Fd *f) {
    f->changes++;
    gc_broadcast(&g_changed);
}
static void buf_changed(Buf *b) {
    for (int i = 0; i < COUNT; i++)
        if (g_fd[i].kind && (g_fd[i].in == b || g_fd[i].out == b)) g_fd[i].changes++;
    gc_broadcast(&g_changed);
}
static Buf *buf_new(void) {
    Buf *b = calloc(1, sizeof *b);
    b->cap = 65536;
    b->data = malloc(b->cap);
    b->readers = b->writers = 1;
    return b;
}
static void buf_drop(Buf *b, int writer) {
    if (!b) return;
    if (writer) b->writers--; else b->readers--;
    buf_changed(b);
    if (!b->readers && !b->writers) {
        free(b->data);
        free(b);
    }
}

// Expiries since the last read.
static uint64_t expired(const Fd *f, uint64_t now) {
    if (!f->at || now < f->at) return 0;
    return f->interval ? 1 + (now - f->at) / f->interval : 1;
}
static uint32_t ready(int fd, uint64_t now) {
    if (fd < 0) return 0;
    Fd *f = get(fd);
    if (!f) return fd < FIRST ? IN | OUT : NVAL; // files are always ready
    uint32_t r = 0;
    switch (f->kind) {
    case PIPE_READ: case PIPE_WRITE: case PAIR:
        if (f->in) r |= (f->in->used ? IN : 0) | (f->in->writers ? 0 : HUP | (f->kind == PAIR ? IN : 0));
        if (f->out) r |= f->out->readers ? (f->out->used < f->out->cap ? OUT : 0) : ERR;
        break;
    case RANDOM: r = IN; break;
    case SOCKET: r = OUT | (f->first || f->shut & 1 ? IN : 0); break;
    case EVENT: r = (f->value ? IN : 0) | (f->value < UINT64_MAX - 1 ? OUT : 0); break;
    case TIMER: r = expired(f, now) ? IN : 0; break;
    case EPOLL:
        for (int i = 0; i < f->watches; i++)
            if (f->watch[i].used && ready(f->watch[i].fd, now) & (f->watch[i].events | ERR | HUP)) r = IN;
        break;
    }
    return r;
}

// Sleeps until something changes, a timer expires, or `until` (0: forever) passes. Called and returns with the lock.
static void wait_change(uint64_t until) {
    for (int i = 0; i < COUNT; i++) {
        const Fd *f = &g_fd[i];
        if (f->kind == TIMER && f->at && (!until || f->at < until)) until = f->at;
    }
    struct timespec t = {(time_t)(until / 1000000000), (long)(until % 1000000000)};
    gc_wait(&g_changed, &g_lock, until ? &t : NULL);
}
static uint64_t deadline(int64_t timeout_ns) {
    return timeout_ns < 0 ? 0 : os_monotonic_ns() + (uint64_t)timeout_ns;
}

static ssize_t receive(Fd *f, uint8_t *buf, size_t n, int peek, size_t *size, uint16_t *from) {
    Packet *p = f->first;
    if (!p && !(f->shut & 1)) return fail(EAGAIN);
    if (size) *size = p ? p->size : 0;
    if (from) *from = p ? p->from : 0;
    if (!p) return 0;
    if (n > p->size) n = p->size; // the rest of the packet is lost, as in Linux
    if (n) memcpy(buf, p->data, n);
    if (!peek) {
        f->first = p->next;
        f->queued -= p->size;
        free(p);
    }
    return (ssize_t)n;
}
static ssize_t vread(Fd *f, uint8_t *buf, size_t n) {
    if (f->kind == RANDOM) return os_random(buf, n), (ssize_t)n;
    if (f->kind == SOCKET) return receive(f, buf, n, 0, NULL, NULL);
    if (f->kind == EVENT || f->kind == TIMER) {
        if (n < 8) return fail(EINVAL);
        uint64_t now = os_monotonic_ns(), v;
        if (f->kind == EVENT) {
            v = f->flags & EFD_SEMAPHORE ? f->value > 0 : f->value;
            f->value -= v;
            if (v) changed(f);
        } else {
            v = expired(f, now);
            if (v) f->at = f->interval ? f->at + v * f->interval : 0;
        }
        if (!v) return fail(EAGAIN);
        memcpy(buf, &v, 8);
        return 8;
    }
    Buf *b = f->in;
    if (!b) return fail(EBADF);
    if (!b->used) return b->writers ? fail(EAGAIN) : 0;
    if (n > b->used) n = b->used;
    size_t first = b->cap - b->head < n ? b->cap - b->head : n;
    memcpy(buf, b->data + b->head, first);
    memcpy(buf + first, b->data, n - first);
    b->head = (b->head + n) % b->cap;
    b->used -= n;
    buf_changed(b);
    return (ssize_t)n;
}
static ssize_t deliver(Fd *f, const struct lx_iovec *v, size_t count, uint16_t port);
static ssize_t vwrite(Fd *f, const uint8_t *buf, size_t n) {
    if (f->kind == SOCKET) return deliver(f, &(struct lx_iovec){(void *)(uintptr_t)buf, n}, 1, f->peer);
    if (f->kind == EVENT) {
        uint64_t v;
        if (n < 8) return fail(EINVAL);
        memcpy(&v, buf, 8);
        if (v == UINT64_MAX) return fail(EINVAL);
        if (f->value > UINT64_MAX - 1 - v) return fail(EAGAIN);
        f->value += v;
        changed(f);
        return 8;
    }
    Buf *b = f->out;
    if (!b) return fail(EBADF);
    if (!b->readers) return fail(EPIPE);
    size_t room = b->cap - b->used, at = (b->head + b->used) % b->cap;
    if (!room) return fail(EAGAIN);
    if (n > room) n = room;
    size_t first = b->cap - at < n ? b->cap - at : n;
    memcpy(b->data + at, buf, first);
    memcpy(b->data, buf + first, n - first);
    b->used += n;
    buf_changed(b);
    return (ssize_t)n;
}

ssize_t lx_read(int fd, void *buf, size_t n) {
    if (fd < FIRST) return lx_file_read(fd, buf, n);
    gm_lock(&g_lock);
    ssize_t r;
    Fd *f;
    while ((r = (f = get(fd)) ? vread(f, buf, n) : fail(EBADF)) < 0 && errno == EAGAIN && !(f->flags & LX_O_NONBLOCK))
        wait_change(0);
    gm_unlock(&g_lock);
    return r;
}
ssize_t lx_write(int fd, const void *buf, size_t n) {
    if (fd < FIRST) return lx_file_write(fd, buf, n);
    gm_lock(&g_lock);
    size_t total = 0;
    ssize_t r = 0;
    while (total < n || n == 0) {
        Fd *f = get(fd);
        r = f ? vwrite(f, (const uint8_t *)buf + total, n - total) : fail(EBADF);
        if (r > 0) total += (size_t)r;
        if (r < 0 && (errno != EAGAIN || f->flags & LX_O_NONBLOCK)) break;
        if (r < 0) wait_change(0);
        if (n == 0) break;
    }
    gm_unlock(&g_lock);
    return total ? (ssize_t)total : r;
}
// Saves being written, for save_sender.c and for closing the program. The game makes the parts of a save in Temp/<its name>, there puts them into one file, and at last
// copies that to the other saves (it never renames one); its state "Save" (load_state.c) ends before the file is even begun.
void (*lx_save_written)(void);
static uint64_t g_save_begun, g_save_seen; // when the first part was opened, or 0; when something last happened to a part or to the file
static struct { int fd; int temp; uint64_t since; } g_saves[8]; // fd + 1
uint64_t lx_save_patience = 20000000000; // after that long without anything it has failed
static double since(uint64_t t) { return (double)(os_monotonic_ns() - t) / 1e9; }
static void save_opened(const char *path, int flags, int fd) {
    if (fd < 0 || !(flags & LX_O_ACCMODE)) return;
    const size_t n = strlen(path);
    const char *temp = strstr(path, "/Temp/");
    const int part = temp && strstr(temp, "__"), whole = n > 4 && !strcmp(path + n - 4, ".lsv"); // not Temp/Story
    if (!part && !whole) return;
    const uint64_t now = os_monotonic_ns();
    __atomic_store_n(&g_save_seen, now, __ATOMIC_RELEASE);
    uint64_t never = 0;
    if (part) __atomic_compare_exchange_n(&g_save_begun, &never, now, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
    for (int i = 0; whole && i < 8; i++) {
        int none = 0;
        if (!__atomic_compare_exchange_n(&g_saves[i].fd, &none, fd + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) continue;
        g_saves[i].temp = part, g_saves[i].since = now;
        return;
    }
}
static int file_closed(int fd) {
    int save = -1, temp = 0;
    uint64_t opened = 0;
    for (int i = 0; i < 8; i++) if (__atomic_load_n(&g_saves[i].fd, __ATOMIC_ACQUIRE) == fd + 1) save = i;
    struct lx_stat st = {0};
    if (save >= 0) {
        temp = g_saves[save].temp, opened = g_saves[save].since;
        lx_file_stat(fd, &st);
    }
    const uint64_t begun = __atomic_load_n(&g_save_begun, __ATOMIC_ACQUIRE);
    if (save >= 0) __atomic_store_n(&g_saves[save].fd, 0, __ATOMIC_RELEASE); // before the number can be given to another file
    const int r = lx_file_close(fd);
    if (save < 0) return r;
    __atomic_store_n(&g_save_seen, os_monotonic_ns(), __ATOMIC_RELEASE);
    fprintf(stderr, "[save] %s: %.1f MB in %.1f s", temp ? "put together" : "copied to the others", (double)st.size / 1e6, since(opened));
    if (!temp) __atomic_store_n(&g_save_begun, 0, __ATOMIC_RELEASE);
    if (begun) fprintf(stderr, ", %.1f s after its first part", since(begun));
    fprintf(stderr, "\n");
    if (lx_save_written) lx_save_written();
    return r;
}
int lx_saving(void) {
    for (int i = 0; i < 8; i++) if (__atomic_load_n(&g_saves[i].fd, __ATOMIC_ACQUIRE)) return 1;
    if (!__atomic_load_n(&g_save_begun, __ATOMIC_ACQUIRE)) return 0;
    if (os_monotonic_ns() - __atomic_load_n(&g_save_seen, __ATOMIC_ACQUIRE) < lx_save_patience) return 1;
    __atomic_store_n(&g_save_begun, 0, __ATOMIC_RELEASE);
    return 0;
}
int lx_close(int fd) {
    if (fd < FIRST) return file_closed(fd);
    gm_lock(&g_lock);
    Fd *f = get(fd);
    if (f) {
        Buf *in = f->in, *out = f->out;
        if (f->dir) lx_closedir(f->dir);
        f->dir = NULL;
        free(f->watch);
        for (Packet *p = f->first, *next; p; p = next) {
            next = p->next;
            free(p);
        }
        f->kind = FREE;
        f->in = f->out = NULL;
        buf_drop(in, 0);
        buf_drop(out, 1);
        // Closing removes it from every epoll set.
        for (int i = 0; i < COUNT; i++)
            for (int j = 0; g_fd[i].kind == EPOLL && j < g_fd[i].watches; j++)
                if (g_fd[i].watch[j].fd == fd) g_fd[i].watch[j].used = 0;
        changed(f);
    }
    gm_unlock(&g_lock);
    return f ? 0 : fail(EBADF);
}
int lx_fcntl(int fd, int cmd, uint64_t arg) {
    enum { DUPFD, GETFD, SETFD, GETFL, SETFL, GETLK, SETLK, SETLKW };
    int r = 0;
    gm_lock(&g_lock);
    Fd *f = get(fd);
    if (cmd == GETFL) r = f ? (f->flags & LX_O_NONBLOCK) | (f->kind == PIPE_READ ? 0 : f->kind == PIPE_WRITE ? 1 : 2) : lx_file_flags(fd);
    else if (cmd == SETFL && f) f->flags = (f->flags & ~LX_O_NONBLOCK) | ((int)arg & LX_O_NONBLOCK);
    else if (cmd == DUPFD || cmd > SETLKW) r = fail(EINVAL);
    gm_unlock(&g_lock);
    return r;
}

ssize_t lx_pread(int fd, void *buf, size_t n, int64_t off) {
    return fd < FIRST ? lx_file_pread(fd, buf, n, off) : fail(ESPIPE);
}
int64_t lx_lseek(int fd, int64_t off, int whence) { return fd < FIRST ? lx_file_lseek(fd, off, whence) : fail(ESPIPE); }
int lx_ftruncate(int fd, int64_t size) { return fd < FIRST ? lx_file_ftruncate(fd, size) : fail(EINVAL); }
int lx_fdatasync(int fd) { return fd < FIRST ? lx_file_sync(fd) : fail(EINVAL); }
int lx_fstat(int fd, struct lx_stat *st) {
    if (fd < FIRST) return lx_file_stat(fd, st);
    gm_lock(&g_lock);
    Fd *f = get(fd);
    int folder = f && f->kind == FOLDER;
    if (folder) *st = f->st;
    gm_unlock(&g_lock);
    if (!f) return fail(EBADF);
    if (folder) return 0;
    memset(st, 0, sizeof *st);
    st->mode = 0010600; // a FIFO
    st->nlink = 1;
    st->blksize = 4096;
    return 0;
}
int lx_open(const char *path, int flags, int mode) {
    if (!path) return fail(EFAULT);
    if (!strcmp(path, "/dev/urandom") || !strcmp(path, "/dev/random")) { // C++'s random_device throws without it
        gm_lock(&g_lock);
        int fd = add(RANDOM, 0);
        gm_unlock(&g_lock);
        return fd;
    }
    struct lx_stat st;
    if ((flags & LX_O_DIRECTORY || !(flags & (LX_O_ACCMODE | LX_O_CREAT))) && lx_stat(path, &st) == 0 && (st.mode & 0170000) == 0040000) {
        lx_DIR *d = lx_opendir(path);
        if (!d) return -1;
        gm_lock(&g_lock);
        int fd = add(FOLDER, 0);
        if (fd >= 0) get(fd)->dir = d, get(fd)->st = st;
        else lx_closedir(d);
        gm_unlock(&g_lock);
        return fd;
    }
    int fd = lx_file_open(path, flags, mode);
    if (fd >= FIRST) {
        lx_file_close(fd);
        return fail(EMFILE);
    }
    save_opened(path, flags, fd);
    return fd;
}
ssize_t lx_getdents(int fd, void *buf, size_t n) {
    ssize_t done = 0;
    gm_lock(&g_lock);
    Fd *f = get(fd);
    if (!f || f->kind != FOLDER) done = fail(f ? ENOTDIR : EBADF);
    else for (;;) {
        struct lx_dirent *e = f->held ? f->held : lx_readdir(f->dir);
        f->held = e;
        if (!e) break;
        if ((size_t)done + e->reclen > n) {
            if (!done) done = fail(EINVAL);
            break;
        }
        memcpy((char *)buf + done, e, e->reclen);
        done += e->reclen;
        f->held = NULL;
    }
    gm_unlock(&g_lock);
    return done;
}
ssize_t lx_writev(int fd, const struct lx_iovec *v, int n) {
    ssize_t total = 0;
    for (int i = 0; i < n; i++) {
        if (!v[i].len) continue;
        ssize_t r = lx_write(fd, v[i].base, v[i].len);
        if (r < 0) return total ? total : -1;
        total += r;
        if ((size_t)r < v[i].len) break;
    }
    return total;
}
ssize_t lx_sendfile(int out, int in, int64_t *off, size_t n) {
    // Large steps: the console asks another program for each, and the game copies its saves with this.
    const size_t step = n < (1 << 20) ? n : 1 << 20;
    char *buf = malloc(step ? step : 1);
    if (!buf) return fail(ENOMEM);
    size_t total = 0;
    ssize_t bad = 0;
    while (total < n) {
        size_t want = n - total < step ? n - total : step;
        ssize_t got = off ? lx_pread(in, buf, want, *off) : lx_read(in, buf, want);
        if (got <= 0) { bad = got; break; }
        ssize_t put = lx_write(out, buf, (size_t)got);
        if (put < 0) { bad = put; break; }
        if (off) *off += put;
        total += (size_t)put;
        if (put < got) break;
    }
    const int e = errno;
    free(buf);
    errno = e;
    return bad && !total ? -1 : (ssize_t)total;
}

// ---- Making them
static int pair(int fds[2], int kind0, int kind1, int flags) {
    gm_lock(&g_lock);
    int a = add(kind0, flags), b = a < 0 ? -1 : add(kind1, flags);
    if (b < 0) {
        if (a >= 0) get(a)->kind = FREE;
        gm_unlock(&g_lock);
        return -1;
    }
    Buf *ab = buf_new();
    get(a)->in = get(b)->out = ab;
    if (kind0 == PAIR) get(b)->in = get(a)->out = buf_new();
    gm_unlock(&g_lock);
    fds[0] = a;
    fds[1] = b;
    return 0;
}
int lx_pipe(int fds[2]) { return pair(fds, PIPE_READ, PIPE_WRITE, 0); }
int lx_socketpair(int fds[2], int flags) { return pair(fds, PAIR, PAIR, flags); }
static int make(int kind, int flags) {
    gm_lock(&g_lock);
    int fd = add(kind, flags);
    gm_unlock(&g_lock);
    return fd;
}
int lx_eventfd(unsigned initial, int flags) {
    int fd = make(EVENT, flags);
    if (fd >= 0) get(fd)->value = initial;
    return fd;
}
int lx_timerfd_create(int clock, int flags) {
    int fd = make(TIMER, flags);
    if (fd >= 0) get(fd)->clock = clock;
    return fd;
}

// UDP sockets that only reach each other. The game's server and its client are both in this process, and talk through these
// even when one person plays alone. Addresses that aren't this machine can't be reached, so nothing leaves it.
enum { SOCKET_ROOM = 4 << 20 }; // bytes waiting in one socket; more are dropped, as in Linux
static uint16_t swap16(uint16_t v) { return (uint16_t)(v << 8 | v >> 8); }
static Fd *on_port(uint16_t port) {
    for (int i = 0; i < COUNT; i++)
        if (port && g_fd[i].kind == SOCKET && g_fd[i].port == port) return &g_fd[i];
    return NULL;
}
static void take_port(Fd *f) {
    static uint16_t next = 49152;
    while (!f->port) {
        if (!on_port(next)) f->port = next;
        next = next == 65535 ? 49152 : (uint16_t)(next + 1);
    }
}
static int local(uint32_t ip) { return !ip || (ip & 0xff) == 127; }
static ssize_t deliver(Fd *f, const struct lx_iovec *v, size_t count, uint16_t port) {
    size_t n = 0;
    for (size_t i = 0; i < count; i++) n += v[i].len;
    if (f->shut & 2) return fail(EPIPE);
    if (!port) return fail(EDESTADDRREQ);
    if (n > 65507) return fail(EMSGSIZE);
    take_port(f);
    Fd *to = on_port(port);
    if (!to || to->shut & 1 || to->queued + n > SOCKET_ROOM || (to->peer && to->peer != f->port)) return (ssize_t)n; // lost on the way
    Packet *p = malloc(sizeof *p + n);
    if (!p) return fail(ENOMEM);
    p->next = NULL, p->size = n, p->from = f->port;
    for (size_t i = 0, at = 0; i < count; at += v[i++].len)
        if (v[i].len) memcpy(p->data + at, v[i].base, v[i].len);
    if (to->first) to->last->next = p;
    else to->first = p;
    to->last = p;
    to->queued += n;
    changed(to);
    return (ssize_t)n;
}
// Finds the socket and takes the lock, which the caller gives back even when there is none.
static Fd *lock_socket(int fd) {
    gm_lock(&g_lock);
    Fd *f = get(fd);
    if (f && f->kind == SOCKET) return f;
    errno = f || (fd >= 0 && fd < FIRST) ? ENOTSOCK : EBADF;
    return NULL;
}
int lx_socket(int family, int type, int flags) {
    return family == 2 && type == 2 ? make(SOCKET, flags) : fail(EAFNOSUPPORT);
}
int lx_bind(int fd, const struct lx_sockaddr *a, size_t len) {
    Fd *f = lock_socket(fd);
    int r = f ? 0 : -1;
    if (!f);
    else if (len < sizeof *a || f->port) r = fail(EINVAL);
    else if (a->family != 2) r = fail(EAFNOSUPPORT);
    else if (!local(a->ip)) r = fail(EADDRNOTAVAIL);
    else if (on_port(swap16(a->port))) r = fail(EADDRINUSE);
    else {
        f->port = swap16(a->port);
        take_port(f);
    }
    gm_unlock(&g_lock);
    return r;
}
int lx_connect(int fd, const struct lx_sockaddr *a, size_t len) {
    Fd *f = lock_socket(fd);
    int r = f ? 0 : -1;
    if (!f);
    else if (len >= 2 && a->family == 0) f->peer = 0;
    else if (len < sizeof *a) r = fail(EINVAL);
    else if (a->family != 2) r = fail(EAFNOSUPPORT);
    else if (!local(a->ip)) r = fail(ENETUNREACH);
    else {
        take_port(f);
        f->peer = swap16(a->port);
    }
    gm_unlock(&g_lock);
    return r;
}
int lx_shutdown(int fd, int how) {
    Fd *f = lock_socket(fd);
    int r = f ? f->peer ? 0 : fail(ENOTCONN) : -1;
    if (f) { // Linux also wakes the receivers of a socket that isn't connected
        f->shut |= how == 2 ? 3 : (uint8_t)(how + 1);
        changed(f);
    }
    gm_unlock(&g_lock);
    return r;
}
static void address(struct lx_sockaddr *a, uint32_t *len, uint16_t port, int any) {
    struct lx_sockaddr full = {2, swap16(port), any ? 0 : 0x0100007f, {0}};
    if (!len) return;
    if (a) memcpy(a, &full, *len < sizeof full ? *len : sizeof full);
    *len = sizeof full;
}
int lx_sockname(int fd, struct lx_sockaddr *a, uint32_t *len, int peer) {
    Fd *f = lock_socket(fd);
    int r = !f ? -1 : peer && !f->peer ? fail(ENOTCONN) : 0;
    if (!r) address(a, len, peer ? f->peer : f->port, !peer && !f->peer);
    gm_unlock(&g_lock);
    return r;
}
int lx_socket_patience(int fd, uint64_t ns) {
    Fd *f = lock_socket(fd);
    if (f) f->patience = ns;
    gm_unlock(&g_lock);
    return f ? 0 : -1;
}
ssize_t lx_sendto(int fd, const struct lx_iovec *v, size_t count, const struct lx_sockaddr *a, size_t len) {
    Fd *f = lock_socket(fd);
    ssize_t r;
    if (!f) r = -1;
    else if (!a) r = deliver(f, v, count, f->peer);
    else if (len < sizeof *a) r = fail(EINVAL);
    else if (a->family != 2) r = fail(EAFNOSUPPORT);
    else if (!local(a->ip)) r = fail(ENETUNREACH);
    else r = a->port ? deliver(f, v, count, swap16(a->port)) : fail(EINVAL);
    gm_unlock(&g_lock);
    return r;
}
ssize_t lx_recvfrom(int fd, void *buf, size_t n, int flags, struct lx_sockaddr *a, uint32_t *len, size_t *size) {
    enum { PEEK = 2, DONTWAIT = 0x40 };
    Fd *f = lock_socket(fd);
    ssize_t r = -1;
    uint16_t from = 0;
    uint64_t until = f && f->patience ? os_monotonic_ns() + f->patience : 0;
    while (f && (r = receive(f, buf, n, flags & PEEK, size, &from)) < 0 && errno == EAGAIN && !(flags & DONTWAIT) &&
           !(f->flags & LX_O_NONBLOCK) && (!until || os_monotonic_ns() < until)) {
        wait_change(until);
        if ((f = get(fd)) && f->kind == SOCKET) continue;
        r = fail(EBADF); // closed meanwhile
        break;
    }
    if (r >= 0) address(a, len, from, 0);
    gm_unlock(&g_lock);
    return r;
}
static uint64_t to_ns(const struct timespec *t) { return (uint64_t)t->tv_sec * 1000000000 + (uint64_t)t->tv_nsec; }
static struct timespec from_ns(uint64_t ns) { return (struct timespec){(time_t)(ns / 1000000000), (long)(ns % 1000000000)}; }
int lx_timerfd_settime(int fd, int flags, const struct lx_itimerspec *new_value, struct lx_itimerspec *old_value) {
    gm_lock(&g_lock);
    Fd *f = get(fd);
    int ok = f && f->kind == TIMER && new_value;
    if (ok) {
        uint64_t now = os_monotonic_ns(), v = to_ns(&new_value->value);
        if (old_value) {
            old_value->interval = from_ns(f->interval);
            old_value->value = from_ns(f->at > now ? f->at - now : 0);
        }
        if (v && flags & 1) { // absolute, on its own clock
            uint64_t clock_now = f->clock == LX_CLOCK_REALTIME ? os_realtime_ns() : now;
            v = v > clock_now ? v - clock_now : 1;
        }
        f->at = v ? now + v : 0;
        f->interval = to_ns(&new_value->interval);
        changed(f);
    }
    gm_unlock(&g_lock);
    return ok ? 0 : fail(EINVAL);
}

// ---- Waiting for them
int lx_epoll_create(int flags) { return make(EPOLL, flags); }
int lx_epoll_ctl(int ep, int op, int fd, const struct lx_epoll_event *ev) {
    enum { ADD = 1, DEL, MOD };
    gm_lock(&g_lock);
    Fd *e = get(ep);
    int r = 0;
    if (!e || e->kind != EPOLL || !get(fd)) {
        r = fail(e && fd >= 0 && fd < FIRST ? EPERM : EBADF); // files can't be watched
        goto out;
    }
    Watch *w = NULL, *spare = NULL;
    for (int i = 0; i < e->watches; i++) {
        if (e->watch[i].used && e->watch[i].fd == fd) w = &e->watch[i];
        if (!e->watch[i].used) spare = &e->watch[i];
    }
    if (op == ADD && w) r = fail(EEXIST);
    else if (op != ADD && !w) r = fail(ENOENT);
    else if (op == DEL) w->used = 0;
    else {
        if (!w && !(w = spare)) {
            e->watch = realloc(e->watch, (size_t)(e->watches + 1) * sizeof *w);
            w = &e->watch[e->watches++];
        }
        *w = (Watch){fd, ev->events, get(fd)->changes - 1, ev->data, 1};
        changed(e);
    }
out:
    gm_unlock(&g_lock);
    return r;
}
int lx_epoll_wait(int ep, struct lx_epoll_event *out, int max, int timeout_ms) {
    uint64_t until = deadline(timeout_ms < 0 ? -1 : timeout_ms * 1000000LL);
    gm_lock(&g_lock);
    int n = 0;
    for (;;) {
        Fd *e = get(ep);
        if (!e || e->kind != EPOLL) {
            n = fail(EBADF);
            break;
        }
        uint64_t now = os_monotonic_ns();
        for (int i = 0; i < e->watches && n < max; i++) {
            Watch *w = &e->watch[i];
            uint32_t r = w->used ? ready(w->fd, now) & (w->events | ERR | HUP) : 0;
            if (!r) continue;
            if (w->events & EDGE) {
                Fd *f = get(w->fd);
                uint32_t changes = f->changes + (f->kind == TIMER ? (uint32_t)(f->at + expired(f, now)) : 0);
                if (changes == w->seen) continue;
                w->seen = changes;
            }
            if (w->events & ONESHOT) w->events &= EDGE | ONESHOT;
            out[n++] = (struct lx_epoll_event){r, w->data};
        }
        if (n || timeout_ms == 0 || (until && now >= until)) break;
        wait_change(until);
    }
    gm_unlock(&g_lock);
    return n;
}
static int poll_ns(struct lx_pollfd *p, size_t n, int64_t timeout_ns) {
    uint64_t until = deadline(timeout_ns);
    int found;
    gm_lock(&g_lock);
    for (;;) {
        uint64_t now = os_monotonic_ns();
        found = 0;
        for (size_t i = 0; i < n; i++) {
            p[i].revents = (short)(ready(p[i].fd, now) & ((uint32_t)(uint16_t)p[i].events | ERR | HUP | NVAL));
            if (p[i].revents) found++;
        }
        if (found || timeout_ns == 0 || (until && now >= until)) break;
        wait_change(until);
    }
    gm_unlock(&g_lock);
    return found;
}
int lx_poll(struct lx_pollfd *p, size_t n, int timeout_ms) { return poll_ns(p, n, timeout_ms < 0 ? -1 : timeout_ms * 1000000LL); }
int lx_select(int n, uint64_t *rd, uint64_t *wr, uint64_t *ex, int64_t timeout_ns) {
    if (n < 0 || n > 1024) return fail(EINVAL);
    struct lx_pollfd p[1024];
    size_t k = 0;
    for (int fd = 0; fd < n; fd++) {
        uint64_t bit = 1ull << (fd & 63);
        short want = (rd && rd[fd / 64] & bit ? IN : 0) | (wr && wr[fd / 64] & bit ? OUT : 0);
        if (want) p[k++] = (struct lx_pollfd){fd, want, 0};
    }
    int r = poll_ns(p, k, timeout_ns);
    size_t words = ((size_t)n + 63) / 64 * 8;
    if (rd) memset(rd, 0, words);
    if (wr) memset(wr, 0, words);
    if (ex) memset(ex, 0, words);
    if (r > 0) r = 0;
    for (size_t i = 0; i < k && r >= 0; i++) {
        uint64_t bit = 1ull << (p[i].fd & 63);
        if (p[i].revents & NVAL) return fail(EBADF);
        if (p[i].events & IN && p[i].revents & (IN | HUP | ERR)) rd[p[i].fd / 64] |= bit, r++;
        if (p[i].events & OUT && p[i].revents & (OUT | ERR)) wr[p[i].fd / 64] |= bit, r++;
    }
    return r;
}
