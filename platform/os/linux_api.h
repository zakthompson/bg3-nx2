// The Linux calls the runtime passes on from the game, for machines that don't have them. Numbers and structs are the
// ones x86-64 Linux uses, because they come straight from the game. Failures return -1 and set the host's own errno;
// `lx_errno` turns that into Linux's number.
#ifndef BG3_LINUX_API_H
#define BG3_LINUX_API_H
#ifdef __linux__
#error "Linux has these calls already"
#endif
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>

int lx_errno(int host);
const char *lx_strerror(int linux_errno);
#ifndef __SWITCH__
int plat_not_on_console(const char *path); // sets errno
#endif

// ---- Memory
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_NORESERVE 0x4000
#define MAP_FIXED_NOREPLACE 0x100000
#define MAP_FAILED ((void *)-1)
#define MADV_DONTNEED 4
#define MADV_FREE 8
void *lx_mmap(void *at, size_t len, int prot, int flags, int fd, int64_t off);
int lx_munmap(void *at, size_t len);
int lx_mprotect(void *at, size_t len, int prot);
int lx_madvise(void *at, size_t len, int advice);

// ---- Descriptors. Files come from the target (lx_file_*); pipes, events, timers and epoll sets live in fds.c.
#define LX_O_ACCMODE 3
#define LX_O_CREAT 0x40
#define LX_O_EXCL 0x80
#define LX_O_TRUNC 0x200
#define LX_O_APPEND 0x400
#define LX_O_NONBLOCK 0x800
#define LX_O_DIRECTORY 0x10000
#define LX_O_CLOEXEC 0x80000
int lx_open(const char *path, int flags, int mode);
int lx_close(int fd);
ssize_t lx_read(int fd, void *buf, size_t n);
ssize_t lx_write(int fd, const void *buf, size_t n);
ssize_t lx_pread(int fd, void *buf, size_t n, int64_t off);
int64_t lx_lseek(int fd, int64_t off, int whence);
int lx_ftruncate(int fd, int64_t size);
int lx_fdatasync(int fd);
int lx_fcntl(int fd, int cmd, uint64_t arg);
struct lx_iovec { void *base; size_t len; };
ssize_t lx_writev(int fd, const struct lx_iovec *v, int n);
ssize_t lx_sendfile(int out, int in, int64_t *off, size_t n);

struct lx_stat { // x86-64 `struct stat`
    uint64_t dev, ino, nlink;
    uint32_t mode, uid, gid, pad;
    uint64_t rdev;
    int64_t size, blksize, blocks, atime, atime_ns, mtime, mtime_ns, ctime, ctime_ns, unused[3];
};
int lx_stat(const char *path, struct lx_stat *st);
int lx_fstat(int fd, struct lx_stat *st);

int lx_file_open(const char *path, int flags, int mode);
int lx_file_close(int fd);
ssize_t lx_file_read(int fd, void *buf, size_t n);
ssize_t lx_file_write(int fd, const void *buf, size_t n);
ssize_t lx_file_pread(int fd, void *buf, size_t n, int64_t off);
int64_t lx_file_lseek(int fd, int64_t off, int whence);
int lx_file_ftruncate(int fd, int64_t size);
int lx_file_sync(int fd);
int lx_file_stat(int fd, struct lx_stat *st);
int lx_file_flags(int fd); // the LX_O_ flags it was opened with, or -1

struct lx_dirent { uint64_t ino; int64_t off; uint16_t reclen; uint8_t type; char name[256]; };
typedef struct lx_DIR lx_DIR;
lx_DIR *lx_opendir(const char *path);
struct lx_dirent *lx_readdir(lx_DIR *d);
int lx_closedir(lx_DIR *d);
ssize_t lx_getdents(int fd, void *buf, size_t n); // Linux's getdents64, for a folder opened with lx_open

struct lx_pollfd { int fd; short events, revents; };
struct lx_epoll_event { uint32_t events; uint64_t data; } __attribute__((packed));
struct lx_itimerspec { struct timespec interval, value; };
int lx_pipe(int fds[2]);
int lx_socketpair(int fds[2], int flags);
struct lx_sockaddr { uint16_t family, port; uint32_t ip; uint8_t zero[8]; }; // sockaddr_in; port and ip are big-endian
int lx_socket(int family, int type, int flags); // only UDP over IPv4, and only within this process
int lx_bind(int fd, const struct lx_sockaddr *a, size_t len);
int lx_connect(int fd, const struct lx_sockaddr *a, size_t len);
int lx_shutdown(int fd, int how);
int lx_sockname(int fd, struct lx_sockaddr *a, uint32_t *len, int peer);
int lx_socket_patience(int fd, uint64_t ns); // SO_RCVTIMEO
ssize_t lx_sendto(int fd, const struct lx_iovec *v, size_t count, const struct lx_sockaddr *a, size_t len);
// `size`, unless NULL, receives the size of the whole packet.
ssize_t lx_recvfrom(int fd, void *buf, size_t n, int flags, struct lx_sockaddr *a, uint32_t *len, size_t *size);
int lx_eventfd(unsigned initial, int flags);
int lx_timerfd_create(int clock, int flags);
int lx_timerfd_settime(int fd, int flags, const struct lx_itimerspec *new_value, struct lx_itimerspec *old_value);
int lx_epoll_create(int flags);
int lx_epoll_ctl(int ep, int op, int fd, const struct lx_epoll_event *ev);
int lx_epoll_wait(int ep, struct lx_epoll_event *out, int max, int timeout_ms);
int lx_poll(struct lx_pollfd *p, size_t n, int timeout_ms);
int lx_select(int n, uint64_t *rd, uint64_t *wr, uint64_t *ex, int64_t timeout_ns);

// ---- Machine and clocks
struct lx_sysinfo {
    int64_t uptime;
    uint64_t loads[3], totalram, freeram, sharedram, bufferram, totalswap, freeswap;
    uint16_t procs, pad[3];
    uint64_t totalhigh, freehigh;
    uint32_t mem_unit, pad2;
};
void lx_sysinfo(struct lx_sysinfo *si);
int lx_clock_nanosleep(int clock, int flags, const struct timespec *t, struct timespec *rem);
int lx_clock_gettime(int clock, struct timespec *ts);
int64_t lx_futex(uint32_t *word, int op, uint32_t val, const struct timespec *timeout);
struct lx_tm { int32_t sec, min, hour, mday, mon, year, wday, yday, isdst; int64_t gmtoff; const char *zone; };
void lx_tm_from(struct lx_tm *out, const struct tm *in);
void lx_tm_to(struct tm *out, const struct lx_tm *in);
int64_t lx_timegm(struct lx_tm *tm);

// ---- Text. UTF-8, with glibc's 8-byte conversion state.
typedef struct { int32_t count; uint32_t value; } lx_mbstate;
size_t lx_mbrtowc(int32_t *out, const char *s, size_t n, lx_mbstate *st);
size_t lx_wcrtomb(char *out, uint32_t c);
size_t lx_mbsnrtowcs(int32_t *out, const char **src, size_t bytes, size_t len, lx_mbstate *st);
size_t lx_wcsnrtombs(char *out, const int32_t **src, size_t chars, size_t len);
#endif
