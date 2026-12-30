// The parts of linux_api.h that need nothing special from the machine.
#include "missing.h"
#include "linux_api.h"
#include "os.h"
#include "waits.h"
#include "sync.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// ---- Error numbers. 1 to 34 are the same everywhere, except EAGAIN and EDEADLK.
int lx_errno(int e) {
    switch (e) {
    case EAGAIN: return 11;
    case EDEADLK: return 35;
    case ENAMETOOLONG: return 36;
    case ENOSYS: return 38;
    case ENOTEMPTY: return 39;
    case ELOOP: return 40;
    case EOVERFLOW: return 75;
    case EILSEQ: return 84;
    case ENOTSOCK: return 88;
    case EDESTADDRREQ: return 89;
    case EMSGSIZE: return 90;
    case ENOPROTOOPT: return 92;
    case EOPNOTSUPP: return 95;
    case EAFNOSUPPORT: return 97;
    case EADDRINUSE: return 98;
    case EADDRNOTAVAIL: return 99;
    case ENETDOWN: return 100;
    case ENETUNREACH: return 101;
    case ENOTCONN: return 107;
    case ETIMEDOUT: return 110;
    case ECONNREFUSED: return 111;
    default: return e >= 0 && e <= 34 ? e : 5;
    }
}
const char *lx_strerror(int e) {
    static const char *const low[] = {
        "Success", "Operation not permitted", "No such file or directory", "No such process", "Interrupted system call",
        "Input/output error", "No such device or address", "Argument list too long", "Exec format error",
        "Bad file descriptor", "No child processes", "Resource temporarily unavailable", "Cannot allocate memory",
        "Permission denied", "Bad address", "Block device required", "Device or resource busy", "File exists",
        "Invalid cross-device link", "No such device", "Not a directory", "Is a directory", "Invalid argument",
        "Too many open files in system", "Too many open files", "Inappropriate ioctl for device", "Text file busy",
        "File too large", "No space left on device", "Illegal seek", "Read-only file system", "Too many links",
        "Broken pipe", "Numerical argument out of domain", "Numerical result out of range"};
    if (e >= 0 && e <= 34) return low[e];
    switch (e) {
    case 36: return "File name too long";
    case 38: return "Function not implemented";
    case 39: return "Directory not empty";
    case 95: return "Operation not supported";
    case 97: return "Address family not supported by protocol";
    case 98: return "Address already in use";
    case 99: return "Cannot assign requested address";
    case 101: return "Network is unreachable";
    case 110: return "Connection timed out";
    case 111: return "Connection refused";
    default: return "Unknown error";
    }
}

// ---- Files by name
#ifdef __SWITCH__
int plat_known_file(const char *path, struct lx_stat *out);
#else
// So that the Mac doesn't hide what the console lacks: the game's first start there ended over /dev/urandom.
int plat_not_on_console(const char *path) {
    static const char *const no[] = {"/dev", "/proc", "/sys", "/etc", "/usr"};
    for (size_t i = 0; i < sizeof no / sizeof *no; i++) {
        size_t n = strlen(no[i]);
        if (strncmp(path, no[i], n) || (path[n] && path[n] != '/')) continue;
        errno = ENOENT;
        return 1;
    }
    return 0;
}
#endif
int lx_stat(const char *path, struct lx_stat *out) {
    struct stat st;
#ifdef __SWITCH__
    if (plat_known_file(path, out)) return 0;
#else
    if (plat_not_on_console(path)) return -1;
#endif
    if (missing_has(path)) return errno = ENOENT, -1;
    if (stat(path, &st)) {
        if (errno == ENOENT) missing_note(path);
        return -1;
    }
    memset(out, 0, sizeof *out);
    out->dev = (uint64_t)st.st_dev;
    out->ino = (uint64_t)st.st_ino;
    out->nlink = (uint64_t)st.st_nlink;
    out->mode = (uint32_t)st.st_mode;
    out->uid = out->gid = 1000;
    out->size = (int64_t)st.st_size;
    out->blksize = 4096;
    out->blocks = ((int64_t)st.st_size + 511) / 512;
    out->atime = (int64_t)st.st_atime;
    out->mtime = (int64_t)st.st_mtime;
    out->ctime = (int64_t)st.st_ctime;
    return 0;
}
struct lx_DIR { DIR *host; int64_t n; struct lx_dirent entry; };
lx_DIR *lx_opendir(const char *path) {
#ifndef __SWITCH__
    if (plat_not_on_console(path)) return NULL;
#endif
    DIR *h = opendir(path);
    if (!h) return NULL;
    lx_DIR *d = calloc(1, sizeof *d);
    d->host = h;
    return d;
}
struct lx_dirent *lx_readdir(lx_DIR *d) {
    struct dirent *e = readdir(d->host);
    if (!e) return NULL;
    d->entry.ino = (uint64_t)e->d_ino + 1; // 0 would mean a deleted entry
    d->entry.off = ++d->n;
    d->entry.type = e->d_type; // DT_DIR and DT_REG are the same everywhere
    snprintf(d->entry.name, sizeof d->entry.name, "%s", e->d_name);
    d->entry.reclen = (uint16_t)((offsetof(struct lx_dirent, name) + strlen(d->entry.name) + 8) & ~7u);
    return &d->entry;
}
int lx_closedir(lx_DIR *d) {
    int r = closedir(d->host);
    free(d);
    return r;
}

// ---- Machine and clocks
void lx_sysinfo(struct lx_sysinfo *si) {
    memset(si, 0, sizeof *si);
    si->uptime = (int64_t)(os_monotonic_ns() / 1000000000);
    si->totalram = os_total_memory();
    si->freeram = os_free_memory();
    si->procs = 1;
    si->mem_unit = 1;
}
int lx_clock_gettime(int clock, struct timespec *ts) {
    uint64_t ns;
    switch (clock) {
    case 0: case 5: ns = os_realtime_ns(); break;
    case 1: case 2: case 3: case 4: case 6: case 7: ns = os_monotonic_ns(); break; // also CPU time, near enough
    default: errno = EINVAL; return -1;
    }
    *ts = (struct timespec){(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
    return 0;
}
int64_t lx_futex(uint32_t *word, int op, uint32_t val, const struct timespec *timeout) {
    enum { WAIT = 0, WAKE = 1, WAIT_BITSET = 9, WAKE_BITSET = 10, REALTIME = 256 };
    int64_t ns = -1;
    switch (op & 127) {
    case WAIT:
        if (timeout) ns = timeout->tv_sec * 1000000000LL + timeout->tv_nsec;
        break;
    case WAIT_BITSET:
        ns = lx_until_ns(timeout, op & REALTIME ? LX_CLOCK_REALTIME : LX_CLOCK_MONOTONIC);
        break;
    case WAKE: case WAKE_BITSET:
        waits_futex_wake(word, (int)val);
        return 0;
    default: errno = ENOSYS; return -1;
    }
    if (__atomic_load_n(word, __ATOMIC_SEQ_CST) != val) {
        errno = EAGAIN;
        return -1;
    }
    if (ns == 0 || waits_futex_wait(word, val, ns) == OS_TIMED_OUT) {
        errno = ETIMEDOUT;
        return -1;
    }
    return 0;
}
void lx_tm_from(struct lx_tm *o, const struct tm *t) {
    *o = (struct lx_tm){t->tm_sec, t->tm_min, t->tm_hour, t->tm_mday, t->tm_mon, t->tm_year, t->tm_wday, t->tm_yday,
                        t->tm_isdst, 0, "UTC"};
}
void lx_tm_to(struct tm *o, const struct lx_tm *t) {
    memset(o, 0, sizeof *o);
    o->tm_sec = t->sec, o->tm_min = t->min, o->tm_hour = t->hour, o->tm_mday = t->mday, o->tm_mon = t->mon;
    o->tm_year = t->year, o->tm_wday = t->wday, o->tm_yday = t->yday, o->tm_isdst = t->isdst;
}
int64_t lx_timegm(struct lx_tm *tm) {
    // Days since 1970 from a date, counting years from March so that the leap day comes last.
    int64_t m = tm->mon, y = tm->year + 1900LL + m / 12;
    m %= 12;
    if (m < 0) m += 12, y--;
    if (m < 2) y--;
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 1 ? -2 : 10)) + 2) / 5 + tm->mday - 1;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    time_t t = (time_t)(days * 86400 + tm->hour * 3600LL + tm->min * 60LL + tm->sec);
    struct tm h;
    gmtime_r(&t, &h);
    lx_tm_from(tm, &h);
    return (int64_t)t;
}

// ---- Text. In the state, `count` is how many more bytes the character needs and `value` what came so far.
size_t lx_mbrtowc(int32_t *out, const char *s, size_t n, lx_mbstate *st) {
    static __thread lx_mbstate own;
    if (!st) st = &own;
    if (!s) {
        *st = (lx_mbstate){0, 0};
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)s[i];
        if (st->count == 0) {
            if (c < 0x80) {
                if (out) *out = c;
                return c ? i + 1 : 0;
            }
            int more = c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : 0;
            if (!more) goto bad;
            *st = (lx_mbstate){more, c & (0x3fu >> more)};
        } else {
            if ((c & 0xc0) != 0x80) goto bad;
            st->value = st->value << 6 | (c & 0x3f);
            if (--st->count == 0) {
                if (out) *out = (int32_t)st->value;
                st->value = 0;
                return i + 1;
            }
        }
    }
    return (size_t)-2;
bad:
    *st = (lx_mbstate){0, 0};
    errno = EILSEQ;
    return (size_t)-1;
}
size_t lx_wcrtomb(char *out, uint32_t c) {
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    if (c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) {
        errno = EILSEQ;
        return (size_t)-1;
    }
    size_t n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (size_t i = n - 1; i; i--, c >>= 6) out[i] = (char)(0x80 | (c & 0x3f));
    out[0] = (char)(0xf00u >> n | c);
    return n;
}
size_t lx_mbsnrtowcs(int32_t *out, const char **src, size_t bytes, size_t len, lx_mbstate *st) {
    lx_mbstate own = {0, 0};
    if (!st) st = &own;
    const char *s = *src;
    size_t n = 0;
    while (bytes && (!out || n < len)) {
        int32_t c = 0;
        size_t r = lx_mbrtowc(&c, s, bytes, st);
        if (r == (size_t)-1) {
            if (out) *src = s;
            return r;
        }
        if (r == (size_t)-2) {
            s += bytes;
            break;
        }
        if (out) out[n] = c;
        if (r == 0) {
            if (out) *src = NULL;
            return n;
        }
        s += r;
        bytes -= r;
        n++;
    }
    if (out) *src = s;
    return n;
}
size_t lx_wcsnrtombs(char *out, const int32_t **src, size_t chars, size_t len) {
    const int32_t *s = *src;
    size_t n = 0;
    for (; chars; chars--, s++) {
        char tmp[4];
        size_t k = lx_wcrtomb(tmp, (uint32_t)*s);
        if (k == (size_t)-1) {
            if (out) *src = s;
            return k;
        }
        if (out && n + k > len) break;
        if (out) memcpy(out + n, tmp, k);
        if (*s == 0) {
            if (out) *src = NULL;
            return n;
        }
        n += k;
    }
    if (out) *src = s;
    return n;
}

int lx_clock_nanosleep(int clock, int flags, const struct timespec *t, struct timespec *rem) {
    int64_t ns = t->tv_sec * 1000000000ll + t->tv_nsec;
    if (flags & 1) { // TIMER_ABSTIME
        struct timespec now;
        lx_clock_gettime(clock, &now);
        ns -= now.tv_sec * 1000000000ll + now.tv_nsec;
    }
    if (ns > 0) waits_sleep((uint64_t)ns);
    if (rem) *rem = (struct timespec){0};
    return 0;
}
