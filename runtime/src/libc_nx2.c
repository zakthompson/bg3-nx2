// The C library calls that depend on the machine, for targets that use platform/os: files, time, text conversion,
// system information and descriptors. Everything else is in libc_shim.c.
#include "bg3_cpu.h"
#include "../../platform/os/linux_api.h"
#include "../../platform/os/os.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define LOG(...) do { fprintf(stderr, "[libc] " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define ARG(T, n) ((T)(uintptr_t)SYSV_ARG##n(c))
#define PTR(p) ((uint64_t)(uintptr_t)(p))

// Returns `r` to the game, with errno in Linux's numbering if it is negative.
static int32_t ret(SeCpu *c, int64_t r) {
    if (r < 0) {
        Bg3ThreadState *ts = bg3_current_thread();
        if (ts) ts->guest_errno = lx_errno(errno);
    }
    return sysv_ret(c, (uint64_t)r);
}
static int32_t fail(SeCpu *c, int e) {
    errno = e;
    return ret(c, -1);
}
static int32_t s_zero(SeCpu *c) { return sysv_ret(c, 0); }

static int logging(void) {
    static int on = -1;
    if (on < 0) on = getenv("BG3_LOG_FILES") != NULL;
    return on;
}

// ---- Files
static int32_t opened(SeCpu *c, const char *path, int flags, int mode) {
    int fd = lx_open(path, flags, mode);
    if (logging()) LOG("open(%s, 0x%x) = %d", path ? path : "NULL", flags, fd);
    return ret(c, fd);
}
static int32_t s_open(SeCpu *c) { return opened(c, ARG(const char *, 0), (int)SYSV_ARG1(c), (int)SYSV_ARG2(c)); }
static int32_t s_creat(SeCpu *c) { return opened(c, ARG(const char *, 0), LX_O_CREAT | LX_O_TRUNC | 1, (int)SYSV_ARG1(c)); }
static int32_t s_close(SeCpu *c) { return ret(c, lx_close((int)SYSV_ARG0(c))); }
static int32_t s_read(SeCpu *c) { return ret(c, lx_read((int)SYSV_ARG0(c), ARG(void *, 1), SYSV_ARG2(c))); }
static int32_t s_write(SeCpu *c) { return ret(c, lx_write((int)SYSV_ARG0(c), ARG(const void *, 1), SYSV_ARG2(c))); }
static int32_t s_writev(SeCpu *c) { return ret(c, lx_writev((int)SYSV_ARG0(c), ARG(const struct lx_iovec *, 1), (int)SYSV_ARG2(c))); }
static int32_t s_pread(SeCpu *c) { return ret(c, lx_pread((int)SYSV_ARG0(c), ARG(void *, 1), SYSV_ARG2(c), (int64_t)SYSV_ARG3(c))); }
static int32_t s_lseek(SeCpu *c) { return ret(c, lx_lseek((int)SYSV_ARG0(c), (int64_t)SYSV_ARG1(c), (int)SYSV_ARG2(c))); }
static int32_t s_ftruncate(SeCpu *c) { return ret(c, lx_ftruncate((int)SYSV_ARG0(c), (int64_t)SYSV_ARG1(c))); }
static int32_t s_fdatasync(SeCpu *c) { return ret(c, lx_fdatasync((int)SYSV_ARG0(c))); }
static int32_t s_fcntl(SeCpu *c) { return ret(c, lx_fcntl((int)SYSV_ARG0(c), (int)SYSV_ARG1(c), SYSV_ARG2(c))); }
static int32_t s_ioctl(SeCpu *c) { return SYSV_ARG1(c) == 0x5421 /* FIONBIO */ ? sysv_ret(c, 0) : fail(c, ENOTTY); }
static int32_t s_sendfile(SeCpu *c) { return ret(c, lx_sendfile((int)SYSV_ARG0(c), (int)SYSV_ARG1(c), ARG(int64_t *, 2), SYSV_ARG3(c))); }
static int32_t s_access(SeCpu *c) { return ret(c, access(ARG(const char *, 0), (int)SYSV_ARG1(c) & ~1)); }
static int32_t stat_path(SeCpu *c, const char *path, struct lx_stat *st) {
    int r = path ? lx_stat(path, st) : (errno = EFAULT, -1);
    if (logging()) LOG("stat(%s) = %d", path ? path : "NULL", r);
    return ret(c, r);
}
static int32_t s_xstat(SeCpu *c) { return stat_path(c, ARG(const char *, 1), ARG(struct lx_stat *, 2)); }
static int32_t s_fxstat(SeCpu *c) { return ret(c, lx_fstat((int)SYSV_ARG1(c), ARG(struct lx_stat *, 2))); }
static int32_t s_mkdir(SeCpu *c) { return ret(c, mkdir(ARG(const char *, 0), (mode_t)SYSV_ARG1(c))); }
static int32_t s_rmdir(SeCpu *c) { return ret(c, rmdir(ARG(const char *, 0))); }
static int32_t s_unlink(SeCpu *c) { return ret(c, unlink(ARG(const char *, 0))); }
static int32_t s_remove(SeCpu *c) { return ret(c, remove(ARG(const char *, 0))); }
static int32_t s_rename(SeCpu *c) { return ret(c, rename(ARG(const char *, 0), ARG(const char *, 1))); }
static int32_t s_readlink(SeCpu *c) {
    const char *path = ARG(const char *, 0);
    if (!path || strcmp(path, "/proc/self/exe")) return fail(c, EINVAL); // not a link
    char exe[600];
    size_t n = (size_t)snprintf(exe, sizeof exe, "%s/bg3", g_bg3_bin_dir); // the game finds ../Data from this
    if (n > SYSV_ARG2(c)) n = SYSV_ARG2(c);
    memcpy(ARG(char *, 1), exe, n);
    return sysv_ret(c, n);
}
static int32_t s_getcwd(SeCpu *c) {
    char *r = getcwd(ARG(char *, 0), SYSV_ARG1(c));
#ifdef __SWITCH__
    // Here it starts with the name of the device, "sdmc:". The game shouldn't see that.
    if (r && strchr(r, ':')) memmove(r, strchr(r, ':') + 1, strlen(strchr(r, ':') + 1) + 1);
#endif
    if (!r) ret(c, -1);
    else return sysv_ret(c, PTR(r));
    c->r[R_RAX] = 0;
    return SE_OK;
}
static int32_t s_opendir(SeCpu *c) {
    lx_DIR *d = lx_opendir(ARG(const char *, 0));
    if (logging()) LOG("opendir(%s) = %p", ARG(const char *, 0), (void *)d);
    if (d) return sysv_ret(c, PTR(d));
    ret(c, -1);
    c->r[R_RAX] = 0;
    return SE_OK;
}
static int32_t s_readdir(SeCpu *c) { return sysv_ret(c, PTR(lx_readdir(ARG(lx_DIR *, 0)))); }
static int32_t s_closedir(SeCpu *c) { return ret(c, lx_closedir(ARG(lx_DIR *, 0))); }
static int32_t s_dirfd(SeCpu *c) { return fail(c, EINVAL); }
static int32_t s_utimes(SeCpu *c) {
    const int64_t *g = ARG(const int64_t *, 1);
    struct timeval t[2];
    for (int i = 0; g && i < 2; i++) t[i].tv_sec = (time_t)g[2 * i], t[i].tv_usec = (suseconds_t)g[2 * i + 1];
    return ret(c, utimes(ARG(const char *, 0), g ? t : NULL));
}

// ---- Time
static uint64_t f_clock_gettime(uint64_t clock, uint64_t ts) {
    struct timespec *t = (struct timespec *)(uintptr_t)ts;
    if (lx_clock_gettime((int)clock, t) == 0) return 0;
    Bg3ThreadState *s = bg3_current_thread();
    if (s) s->guest_errno = 22;
    return UINT64_MAX;
}
static uint64_t f_gettimeofday(uint64_t tv, uint64_t tz) {
    (void)tz;
    uint64_t us = os_realtime_ns() / 1000;
    if (tv) ((int64_t *)(uintptr_t)tv)[0] = (int64_t)(us / 1000000), ((int64_t *)(uintptr_t)tv)[1] = (int64_t)(us % 1000000);
    return 0;
}
static uint64_t f_time(uint64_t out) {
    uint64_t s = os_realtime_ns() / 1000000000;
    if (out) *(uint64_t *)(uintptr_t)out = s;
    return s;
}
static uint64_t f_clock(void) { return os_monotonic_ns() / 1000; }
static int32_t s_clock_gettime(SeCpu *c) { return sysv_ret(c, f_clock_gettime(SYSV_ARG0(c), SYSV_ARG1(c))); }
static int32_t s_gettimeofday(SeCpu *c) { return sysv_ret(c, f_gettimeofday(SYSV_ARG0(c), 0)); }
static int32_t s_time(SeCpu *c) { return sysv_ret(c, f_time(SYSV_ARG0(c))); }
static int32_t s_clock(SeCpu *c) { return sysv_ret(c, f_clock()); }
static int32_t s_nanosleep(SeCpu *c) {
    const struct timespec *t = ARG(const struct timespec *, 0);
    os_sleep_ns((uint64_t)t->tv_sec * 1000000000 + (uint64_t)t->tv_nsec);
    if (SYSV_ARG1(c)) memset(ARG(void *, 1), 0, sizeof *t);
    return sysv_ret(c, 0);
}
static int32_t s_usleep(SeCpu *c) { os_sleep_ns(SYSV_ARG0(c) * 1000); return sysv_ret(c, 0); }
static int32_t s_sleep(SeCpu *c) { os_sleep_ns((uint32_t)SYSV_ARG0(c) * 1000000000ull); return sysv_ret(c, 0); }
static struct lx_tm g_tm;
static struct lx_tm *split(struct tm *(*how)(const time_t *, struct tm *), const int64_t *at, struct lx_tm *out) {
    time_t t = (time_t)*at;
    struct tm h;
    if (!how(&t, &h)) return NULL;
    lx_tm_from(out, &h);
    return out;
}
static int32_t s_localtime(SeCpu *c) { return sysv_ret(c, PTR(split(localtime_r, ARG(const int64_t *, 0), &g_tm))); }
static int32_t s_localtime_r(SeCpu *c) { return sysv_ret(c, PTR(split(localtime_r, ARG(const int64_t *, 0), ARG(struct lx_tm *, 1)))); }
static int32_t s_gmtime(SeCpu *c) { return sysv_ret(c, PTR(split(gmtime_r, ARG(const int64_t *, 0), &g_tm))); }
static int32_t s_gmtime_r(SeCpu *c) { return sysv_ret(c, PTR(split(gmtime_r, ARG(const int64_t *, 0), ARG(struct lx_tm *, 1)))); }
static int32_t s_mktime(SeCpu *c) {
    struct tm h;
    lx_tm_to(&h, ARG(struct lx_tm *, 0));
    time_t t = mktime(&h);
    lx_tm_from(ARG(struct lx_tm *, 0), &h);
    return sysv_ret(c, (uint64_t)t);
}
static int32_t s_timegm(SeCpu *c) { return sysv_ret(c, (uint64_t)lx_timegm(ARG(struct lx_tm *, 0))); }
static int32_t s_strftime(SeCpu *c) {
    struct tm h;
    lx_tm_to(&h, ARG(const struct lx_tm *, 3));
    return sysv_ret(c, strftime(ARG(char *, 0), SYSV_ARG1(c), ARG(const char *, 2), &h));
}
static int32_t s_difftime(SeCpu *c) {
    sysv_fret_d(c, (double)((int64_t)SYSV_ARG0(c) - (int64_t)SYSV_ARG1(c)));
    return sysv_ret_void(c);
}

// ---- System information
uint64_t bg3_phys_ram_mb(void) { return os_total_memory() >> 20; }
int bg3_is_low_ram(void) { return 1; }
void bg3_reclaim_memory(int aggressive) { (void)aggressive; }

static int32_t s_getenv(SeCpu *c) { return sysv_ret(c, PTR(getenv(ARG(const char *, 0)))); }
static int32_t s_sysconf(SeCpu *c) {
    switch ((int)SYSV_ARG0(c)) {
    case 2: return sysv_ret(c, 100);                       // clock ticks
    case 4: return sysv_ret(c, 768);                       // open files
    case 30: return sysv_ret(c, 4096);                     // page size
    case 75: return sysv_ret(c, 16384);                    // smallest stack
    case 83: case 84: return sysv_ret(c, (uint64_t)bg3_cpus_for_game());
    case 85: return sysv_ret(c, os_total_memory() / 4096);
    case 86: return sysv_ret(c, os_free_memory() / 4096);
    case 190: return sysv_ret(c, 64);                      // cache line
    }
    LOG("sysconf(%d) isn't known", (int)SYSV_ARG0(c));
    return fail(c, EINVAL);
}
static int32_t s_getpagesize(SeCpu *c) { return sysv_ret(c, 4096); }
static int32_t s_getdtablesize(SeCpu *c) { return sysv_ret(c, 768); }
static int32_t s_sysinfo(SeCpu *c) { lx_sysinfo(ARG(struct lx_sysinfo *, 0)); return sysv_ret(c, 0); }
static int32_t s_uname(SeCpu *c) {
    static const char *const part[] = {"Linux", "bg3-nx2", "6.1.0", "#1 SMP", "x86_64", ""};
    for (int i = 0; i < 6; i++) snprintf(ARG(char *, 0) + 65 * i, 65, "%s", part[i]);
    return sysv_ret(c, 0);
}
static int32_t s_id(SeCpu *c) { return sysv_ret(c, 1000); }
static int32_t s_gethostname(SeCpu *c) { snprintf(ARG(char *, 0), SYSV_ARG1(c), "bg3-nx2"); return sysv_ret(c, 0); }
static int32_t s_getrandom(SeCpu *c) { os_random(ARG(void *, 0), SYSV_ARG1(c)); return sysv_ret(c, SYSV_ARG1(c)); }
static int32_t s_getrlimit(SeCpu *c) {
    uint64_t *r = ARG(uint64_t *, 1);
    r[0] = r[1] = SYSV_ARG0(c) == 3 ? 8u << 20 : SYSV_ARG0(c) == 7 ? 768 : UINT64_MAX; // stack, open files
    return sysv_ret(c, 0);
}
static int32_t s_getrusage(SeCpu *c) {
    uint64_t *r = ARG(uint64_t *, 1), us = os_monotonic_ns() / 1000;
    memset(r, 0, 144);
    r[0] = us / 1000000, r[1] = us % 1000000;
    return sysv_ret(c, 0);
}
static int32_t s_sched_max(SeCpu *c) { return sysv_ret(c, SYSV_ARG0(c) == 1 || SYSV_ARG0(c) == 2 ? 99 : 0); }
static int32_t s_sched_min(SeCpu *c) { return sysv_ret(c, SYSV_ARG0(c) == 1 || SYSV_ARG0(c) == 2 ? 1 : 0); }
static int32_t s_cpualloc(SeCpu *c) { return sysv_ret(c, PTR(calloc(1, 128))); }
static int32_t s_cpufree(SeCpu *c) { free(ARG(void *, 0)); return sysv_ret_void(c); }

static int32_t s_syscall(SeCpu *c) {
    uint64_t nr = SYSV_ARG0(c), a = SYSV_ARG1(c), b = SYSV_ARG2(c), d = SYSV_ARG3(c), e = SYSV_ARG4(c);
    void *p = (void *)(uintptr_t)b;
    switch (nr) {
    case 0: return ret(c, lx_read((int)a, p, d));
    case 1: return ret(c, lx_write((int)a, p, d));
    case 2: return opened(c, (const char *)(uintptr_t)a, (int)b, (int)d);
    case 3: return ret(c, lx_close((int)a));
    case 4: return stat_path(c, (const char *)(uintptr_t)a, p);
    case 5: return ret(c, lx_fstat((int)a, p));
    case 21: return ret(c, access((const char *)(uintptr_t)a, (int)b & ~1));
    case 186: return sysv_ret(c, (uint64_t)os_tid());
    case 202: return ret(c, lx_futex((uint32_t *)(uintptr_t)a, (int)b, (uint32_t)d, (const struct timespec *)(uintptr_t)e));
    case 217: return ret(c, lx_getdents((int)a, p, d));
    case 257: return opened(c, p, (int)d, (int)e); // openat: only ever with the working folder or a full path
    case 318: os_random((void *)(uintptr_t)a, b); return sysv_ret(c, b);
    }
    static uint64_t told[8];
    if (nr < 512 && !(__atomic_fetch_or(&told[nr / 64], 1ull << (nr % 64), __ATOMIC_RELAXED) >> (nr % 64) & 1))
        LOG("syscall %llu isn't there", (unsigned long long)nr);
    return fail(c, ENOSYS);
}
static struct { const char *name, *password; uint32_t uid, gid; const char *full, *home, *shell; } g_user = {
    "player", "x", 1000, 1000, "Player", g_bg3_user_dir, "/bin/sh"};
static int32_t s_getpwuid(SeCpu *c) { return sysv_ret(c, PTR(&g_user)); }
static int32_t s_getpwuid_r(SeCpu *c) {
    memcpy(ARG(void *, 1), &g_user, sizeof g_user);
    *ARG(uint64_t *, 4) = SYSV_ARG1(c);
    return sysv_ret(c, 0);
}

// ---- Text
static int32_t s_setlocale(SeCpu *c) { return sysv_ret(c, PTR("C")); }
static int32_t s_localeconv(SeCpu *c) {
    static struct { const char *text[10]; char chars[14]; } g = {{".", "", "", "", "", "", "", "", "", ""}, {0}};
    memset(g.chars, CHAR_MAX, sizeof g.chars);
    return sysv_ret(c, PTR(&g));
}
static int32_t s_mbrtowc(SeCpu *c) { return ret(c, (int64_t)lx_mbrtowc(ARG(int32_t *, 0), ARG(const char *, 1), SYSV_ARG2(c), ARG(lx_mbstate *, 3))); }
static int32_t s_mbtowc(SeCpu *c) {
    lx_mbstate st = {0, 0};
    if (!SYSV_ARG1(c)) return sysv_ret(c, 0);
    size_t r = lx_mbrtowc(ARG(int32_t *, 0), ARG(const char *, 1), SYSV_ARG2(c), &st);
    return ret(c, r == (size_t)-2 ? -1 : (int64_t)r);
}
static int32_t s_wcrtomb(SeCpu *c) { return SYSV_ARG0(c) ? ret(c, (int64_t)lx_wcrtomb(ARG(char *, 0), (uint32_t)SYSV_ARG1(c))) : sysv_ret(c, 1); }
static int32_t s_mbsrtowcs(SeCpu *c) { return ret(c, (int64_t)lx_mbsnrtowcs(ARG(int32_t *, 0), ARG(const char **, 1), SIZE_MAX, SYSV_ARG2(c), ARG(lx_mbstate *, 3))); }
static int32_t s_mbsnrtowcs(SeCpu *c) { return ret(c, (int64_t)lx_mbsnrtowcs(ARG(int32_t *, 0), ARG(const char **, 1), SYSV_ARG2(c), SYSV_ARG3(c), ARG(lx_mbstate *, 4))); }
static int32_t s_wcsnrtombs(SeCpu *c) { return ret(c, (int64_t)lx_wcsnrtombs(ARG(char *, 0), ARG(const int32_t **, 1), SYSV_ARG2(c), SYSV_ARG3(c))); }
static int32_t s_wcstombs(SeCpu *c) {
    const int32_t *s = ARG(const int32_t *, 1);
    return ret(c, (int64_t)lx_wcsnrtombs(ARG(char *, 0), &s, SIZE_MAX, SYSV_ARG2(c)));
}

// ---- Descriptors that aren't files
static int32_t s_pipe(SeCpu *c) { return ret(c, lx_pipe(ARG(int *, 0))); }
static int32_t s_socketpair(SeCpu *c) { return ret(c, lx_socketpair(ARG(int *, 3), (int)SYSV_ARG1(c))); }
static int32_t s_eventfd(SeCpu *c) { return ret(c, lx_eventfd((unsigned)SYSV_ARG0(c), (int)SYSV_ARG1(c))); }
static int32_t s_eventfd_read(SeCpu *c) { return ret(c, lx_read((int)SYSV_ARG0(c), ARG(void *, 1), 8) == 8 ? 0 : -1); }
static int32_t s_eventfd_write(SeCpu *c) { uint64_t v = SYSV_ARG1(c); return ret(c, lx_write((int)SYSV_ARG0(c), &v, 8) == 8 ? 0 : -1); }
static int32_t s_timerfd_create(SeCpu *c) { return ret(c, lx_timerfd_create((int)SYSV_ARG0(c), (int)SYSV_ARG1(c))); }
static int32_t s_timerfd_settime(SeCpu *c) { return ret(c, lx_timerfd_settime((int)SYSV_ARG0(c), (int)SYSV_ARG1(c), ARG(const struct lx_itimerspec *, 2), ARG(struct lx_itimerspec *, 3))); }
static int32_t s_epoll_create(SeCpu *c) { return ret(c, lx_epoll_create(0)); }
static int32_t s_epoll_ctl(SeCpu *c) { return ret(c, lx_epoll_ctl((int)SYSV_ARG0(c), (int)SYSV_ARG1(c), (int)SYSV_ARG2(c), ARG(const struct lx_epoll_event *, 3))); }
static int32_t s_epoll_wait(SeCpu *c) { return ret(c, lx_epoll_wait((int)SYSV_ARG0(c), ARG(struct lx_epoll_event *, 1), (int)SYSV_ARG2(c), (int)SYSV_ARG3(c))); }
static int32_t s_poll(SeCpu *c) { return ret(c, lx_poll(ARG(struct lx_pollfd *, 0), SYSV_ARG1(c), (int)SYSV_ARG2(c))); }
static int32_t s_select(SeCpu *c) { // timeval
    const int64_t *t = ARG(const int64_t *, 4);
    return ret(c, lx_select((int)SYSV_ARG0(c), ARG(uint64_t *, 1), ARG(uint64_t *, 2), ARG(uint64_t *, 3), t ? t[0] * 1000000000 + t[1] * 1000 : -1));
}
static int32_t s_pselect(SeCpu *c) { // timespec
    const int64_t *t = ARG(const int64_t *, 4);
    return ret(c, lx_select((int)SYSV_ARG0(c), ARG(uint64_t *, 1), ARG(uint64_t *, 2), ARG(uint64_t *, 3), t ? t[0] * 1000000000 + t[1] : -1));
}

// ---- Network: there is none
static int32_t s_socket(SeCpu *c) {
    LOG("socket(%d, %d, %d): refused, the game runs offline", (int)SYSV_ARG0(c), (int)SYSV_ARG1(c), (int)SYSV_ARG2(c));
    return fail(c, EAFNOSUPPORT);
}
static int32_t s_nosocket(SeCpu *c) { return fail(c, ENOTSOCK); }
static uint32_t parse_ip4(const char *s) {
    unsigned a[4];
    char end;
    if (!s || sscanf(s, "%u.%u.%u.%u%c", &a[0], &a[1], &a[2], &a[3], &end) != 4) return UINT32_MAX;
    return a[0] > 255 || a[1] > 255 || a[2] > 255 || a[3] > 255 ? UINT32_MAX : a[0] | a[1] << 8 | a[2] << 16 | a[3] << 24;
}
static int32_t s_inet_pton(SeCpu *c) {
    if (SYSV_ARG0(c) != 2) return sysv_ret(c, 0);
    const char *s = ARG(const char *, 1);
    uint32_t ip = parse_ip4(s);
    if (ip == UINT32_MAX && strcmp(s, "255.255.255.255")) return sysv_ret(c, 0);
    memcpy(ARG(void *, 2), &ip, 4);
    return sysv_ret(c, 1);
}
static int32_t s_inet_addr(SeCpu *c) { return sysv_ret(c, parse_ip4(ARG(const char *, 0))); }
static char *print_ip4(char *out, size_t n, const uint8_t *ip) {
    snprintf(out, n, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    return out;
}
static int32_t s_inet_ntop(SeCpu *c) { return sysv_ret(c, SYSV_ARG0(c) == 2 ? PTR(print_ip4(ARG(char *, 2), SYSV_ARG3(c), ARG(const uint8_t *, 1))) : 0); }
static int32_t s_inet_ntoa(SeCpu *c) {
    static __thread char text[16];
    uint32_t ip = (uint32_t)SYSV_ARG0(c);
    return sysv_ret(c, PTR(print_ip4(text, sizeof text, (const uint8_t *)&ip)));
}
static int32_t s_getifaddrs(SeCpu *c) { *ARG(uint64_t *, 0) = 0; return sysv_ret(c, 0); }
static int32_t s_getnameinfo(SeCpu *c) { return sysv_ret(c, (uint64_t)-2); }

void bg3_register_libc_nx2_shims(void);
void bg3_register_libc_nx2_shims(void) {
    static const struct { const char *name; Bg3HostHandler fn; } all[] = {
        {"open", s_open}, {"open64", s_open}, {"creat64", s_creat}, {"close", s_close}, {"read", s_read},
        {"pread64", s_pread}, {"write", s_write}, {"writev", s_writev}, {"lseek64", s_lseek}, {"ftruncate64", s_ftruncate},
        {"fdatasync", s_fdatasync}, {"flock", s_zero}, {"fcntl64", s_fcntl}, {"ioctl", s_ioctl}, {"isatty", s_zero},
        {"access", s_access}, {"__xstat64", s_xstat}, {"__lxstat64", s_xstat}, {"__fxstat64", s_fxstat},
        {"mkdir", s_mkdir}, {"rmdir", s_rmdir}, {"unlink", s_unlink}, {"remove", s_remove}, {"rename", s_rename},
        {"chmod", s_zero}, {"fchmod", s_zero}, {"chown", s_zero}, {"readlink", s_readlink}, {"getcwd", s_getcwd},
        {"opendir", s_opendir}, {"closedir", s_closedir}, {"dirfd", s_dirfd}, {"readdir64", s_readdir},
        {"sendfile64", s_sendfile}, {"utimes", s_utimes},
        {"nanosleep", s_nanosleep}, {"usleep", s_usleep}, {"sleep", s_sleep}, {"localtime", s_localtime},
        {"localtime_r", s_localtime_r}, {"gmtime", s_gmtime}, {"gmtime_r", s_gmtime_r}, {"mktime", s_mktime},
        {"timegm", s_timegm}, {"strftime", s_strftime}, {"strftime_l", s_strftime}, {"tzset", s_zero}, {"difftime", s_difftime},
        {"getenv", s_getenv}, {"sysconf", s_sysconf}, {"getpagesize", s_getpagesize}, {"getdtablesize", s_getdtablesize},
        {"sysinfo", s_sysinfo}, {"uname", s_uname}, {"getpid", s_id}, {"getppid", s_id}, {"getuid", s_id}, {"geteuid", s_id},
        {"gethostname", s_gethostname}, {"getrandom", s_getrandom}, {"getrlimit64", s_getrlimit}, {"setrlimit64", s_zero},
        {"getrusage", s_getrusage}, {"getpriority", s_zero}, {"setpriority", s_zero},
        {"sched_get_priority_max", s_sched_max}, {"sched_get_priority_min", s_sched_min}, {"sched_getscheduler", s_zero},
        {"sched_setaffinity", s_zero}, {"__sched_cpualloc", s_cpualloc}, {"__sched_cpufree", s_cpufree}, {"prctl", s_zero},
        {"syscall", s_syscall}, {"getpwuid", s_getpwuid}, {"getpwnam", s_getpwuid}, {"getpwuid_r", s_getpwuid_r},
        {"setlocale", s_setlocale}, {"localeconv", s_localeconv}, {"mbrtowc", s_mbrtowc}, {"mbtowc", s_mbtowc},
        {"wcrtomb", s_wcrtomb}, {"mbsrtowcs", s_mbsrtowcs}, {"mbsnrtowcs", s_mbsnrtowcs}, {"wcsnrtombs", s_wcsnrtombs},
        {"wcstombs", s_wcstombs},
        {"pipe", s_pipe}, {"socketpair", s_socketpair}, {"eventfd", s_eventfd}, {"eventfd_read", s_eventfd_read},
        {"eventfd_write", s_eventfd_write}, {"timerfd_create", s_timerfd_create}, {"timerfd_settime", s_timerfd_settime},
        {"epoll_create", s_epoll_create}, {"epoll_create1", s_epoll_create}, {"epoll_ctl", s_epoll_ctl},
        {"epoll_wait", s_epoll_wait}, {"poll", s_poll}, {"select", s_select}, {"pselect", s_pselect},
        {"socket", s_socket}, {"bind", s_nosocket}, {"connect", s_nosocket}, {"shutdown", s_nosocket}, {"send", s_nosocket},
        {"recv", s_nosocket}, {"sendto", s_nosocket}, {"recvfrom", s_nosocket}, {"setsockopt", s_nosocket},
        {"getsockopt", s_nosocket}, {"getsockname", s_nosocket}, {"getpeername", s_nosocket}, {"recvmsg", s_nosocket},
        {"sendmsg", s_nosocket}, {"inet_pton", s_inet_pton}, {"inet_ntop", s_inet_ntop}, {"inet_addr", s_inet_addr},
        {"inet_ntoa", s_inet_ntoa}, {"getifaddrs", s_getifaddrs}, {"freeifaddrs", s_zero}, {"getnameinfo", s_getnameinfo}};
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) bg3_register_trampoline(all[i].name, all[i].fn);
    bg3_register_fast_trampoline("clock_gettime", s_clock_gettime, (const void *)f_clock_gettime);
    bg3_register_fast_trampoline("gettimeofday", s_gettimeofday, (const void *)f_gettimeofday);
    bg3_register_fast_trampoline("time", s_time, (const void *)f_time);
    bg3_register_fast_trampoline("clock", s_clock, (const void *)f_clock);
}
