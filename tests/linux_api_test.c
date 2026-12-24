// Checks platform/os/fds.c and linux_misc.c against what Linux does.
#include "../platform/os/linux_api.h"
#include "../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { printf("failed: %s, line %d\n", #x, __LINE__); exit(1); } } while (0)

FILE *lx_fopen(const char *path, const char *mode);
int lx_fileno(FILE *f);

static int ev;
static void later(void *p) {
    (void)p;
    os_sleep_ns(20000000);
    uint64_t one = 1;
    CHECK(lx_write(ev, &one, 8) == 8);
}
static void text(uint32_t c, const char *utf8) {
    char s[8] = "";
    size_t n = lx_wcrtomb(s, c);
    CHECK(n == strlen(utf8) && !strcmp(s, utf8));
    int32_t back = 0;
    lx_mbstate st = {0, 0};
    CHECK(lx_mbrtowc(&back, s, n, &st) == n && (uint32_t)back == c);
    for (size_t i = 0; i + 1 < n; i++) CHECK(lx_mbrtowc(&back, s + i, 1, &st) == (size_t)-2);
    CHECK(lx_mbrtowc(&back, s + n - 1, 1, &st) == 1 && (uint32_t)back == c);
}

int main(void) {
    // An event wakes epoll, once per write when edge-triggered.
    ev = lx_eventfd(0, LX_O_NONBLOCK);
    int ep = lx_epoll_create(0);
    struct lx_epoll_event e = {1 | 1u << 31, 42}, got[4];
    uint64_t v = 0;
    CHECK(lx_read(ev, &v, 8) == -1 && errno == EAGAIN);
    CHECK(lx_epoll_ctl(ep, 1, ev, &e) == 0 && lx_epoll_ctl(ep, 1, ev, &e) == -1 && errno == EEXIST);
    CHECK(lx_epoll_wait(ep, got, 4, 0) == 0);
    CHECK(os_thread_start(later, NULL, 1 << 18) == 0);
    CHECK(lx_epoll_wait(ep, got, 4, 2000) == 1 && got[0].data == 42 && got[0].events == 1);
    CHECK(lx_epoll_wait(ep, got, 4, 10) == 0);
    v = 2;
    lx_write(ev, &v, 8);
    CHECK(lx_epoll_wait(ep, got, 4, 0) == 1);
    CHECK(lx_read(ev, &v, 8) == 8 && v == 3);
    // Pipes: data, wrap-around, end of file, closed reader.
    int p[2];
    char buf[70000];
    CHECK(lx_pipe(p) == 0 && lx_write(p[1], "hello", 5) == 5 && lx_read(p[0], buf, 99) == 5 && !memcmp(buf, "hello", 5));
    lx_fcntl(p[1], 4, LX_O_NONBLOCK);
    CHECK(lx_write(p[1], buf, 70000) == 65536 && lx_write(p[1], buf, 1) == -1 && errno == EAGAIN);
    CHECK(lx_read(p[0], buf, 70000) == 65536);
    struct lx_pollfd pf = {p[0], 1, 0};
    CHECK(lx_poll(&pf, 1, 0) == 0);
    CHECK(lx_close(p[1]) == 0 && lx_read(p[0], buf, 9) == 0 && lx_poll(&pf, 1, -1) == 1 && pf.revents == 16);
    CHECK(lx_close(p[0]) == 0 && lx_close(p[0]) == -1);
    CHECK(lx_socketpair(p, 0) == 0 && lx_write(p[0], "a", 1) == 1 && lx_write(p[1], "b", 1) == 1);
    CHECK(lx_read(p[0], buf, 9) == 1 && buf[0] == 'b' && lx_read(p[1], buf, 9) == 1 && buf[0] == 'a');
    uint64_t rd[16] = {0}, wr[16] = {0};
    rd[p[0] / 64] = wr[p[1] / 64] = 0;
    rd[p[0] / 64] |= 1ull << (p[0] & 63);
    wr[p[1] / 64] |= 1ull << (p[1] & 63);
    CHECK(lx_select(p[1] + 1, rd, wr, NULL, 0) == 1 && !rd[p[0] / 64] && wr[p[1] / 64]);
    lx_close(p[0]);
    CHECK(lx_write(p[1], "x", 1) == -1 && errno == EPIPE);
    // A repeating timer.
    int t = lx_timerfd_create(1, 0);
    struct lx_itimerspec every = {{0, 10000000}, {0, 10000000}};
    uint64_t t0 = os_monotonic_ns();
    CHECK(lx_timerfd_settime(t, 0, &every, NULL) == 0 && lx_read(t, &v, 8) == 8 && v == 1);
    os_sleep_ns(35000000);
    CHECK(lx_read(t, &v, 8) == 8 && v >= 3 && os_monotonic_ns() - t0 >= 40000000);

    text('A', "A"), text(0xe9, "\xc3\xa9"), text(0x20ac, "\xe2\x82\xac"), text(0x1f600, "\xf0\x9f\x98\x80");
    CHECK(lx_mbrtowc(NULL, "\xff", 1, NULL) == (size_t)-1);
    const char *s = "h\xc3\xa9!";
    int32_t w[8];
    CHECK(lx_mbsnrtowcs(w, &s, (size_t)-1, 8, NULL) == 3 && !s && w[1] == 0xe9 && !w[3]);
    const int32_t *ws = w;
    CHECK(lx_wcsnrtombs(buf, &ws, (size_t)-1, 99) == 4 && !ws && !strcmp(buf, "h\xc3\xa9!"));

    for (int64_t d = -200000; d < 200000; d += 7) {
        time_t at = (time_t)(d * 86400 + 12345);
        struct tm h;
        struct lx_tm x;
        gmtime_r(&at, &h);
        lx_tm_from(&x, &h);
        CHECK(lx_timegm(&x) == at && x.wday == h.tm_wday);
    }
    CHECK(sizeof(struct lx_stat) == 144 && sizeof(struct lx_epoll_event) == 12 && sizeof(struct lx_tm) == 56);
    CHECK(offsetof(struct lx_dirent, name) == 19 && sizeof(struct lx_sysinfo) == 112);
    uint32_t word = 5;
    struct timespec ms = {0, 1000000};
    CHECK(lx_futex(&word, 128, 4, NULL) == -1 && errno == EAGAIN);
    CHECK(lx_futex(&word, 128, 5, &ms) == -1 && lx_errno(errno) == 110);

    char path[] = "/tmp/bg3-nx2-test.XXXXXX";
    close(mkstemp(path));
    FILE *f = lx_fopen(path, "w+");
    struct lx_stat st;
    CHECK(f && fprintf(f, "one\ntwo\n") == 8 && !fflush(f) && !lx_fstat(lx_fileno(f), &st) && st.size == 8);
    CHECK(!fseeko(f, 4, SEEK_SET) && fgets(buf, 99, f) && !strcmp(buf, "two\n") && ftello(f) == 8 && !fgets(buf, 99, f) && feof(f));
    CHECK(!fclose(f) && (f = lx_fopen(path, "a")) && fputs("three", f) >= 0 && !fclose(f));
    CHECK(!lx_stat(path, &st) && st.size == 13);
    remove(path);
    CHECK(!lx_fopen(path, "r") && errno == ENOENT);

    // A folder, with a buffer that only holds an entry or two at a time.
    char folder[] = "/tmp/bg3-nx2-test.XXXXXX", name[64];
    CHECK(mkdtemp(folder));
    for (int i = 0; i < 20; i++) snprintf(name, sizeof name, "%s/file-%d", folder, i), fclose(fopen(name, "w"));
    int d = lx_open(folder, LX_O_DIRECTORY, 0), seen = 0;
    CHECK(d >= 800 && !lx_fstat(d, &st) && (st.mode & 0170000) == 0040000);
    CHECK(lx_getdents(d, buf, 8) == -1 && lx_errno(errno) == 22);
    char some[70];
    for (ssize_t n; (n = lx_getdents(d, some, sizeof some)) != 0;) {
        CHECK(n > 0);
        for (ssize_t at = 0; at < n;) {
            struct lx_dirent *e = (void *)(some + at);
            CHECK(e->reclen % 8 == 0 && e->reclen > 19);
            if (!strncmp(e->name, "file-", 5)) seen |= 1 << atoi(e->name + 5);
            at += e->reclen;
        }
    }
    CHECK(seen == (1 << 20) - 1 && !lx_close(d) && lx_getdents(d, some, sizeof some) == -1);
    for (int i = 0; i < 20; i++) snprintf(name, sizeof name, "%s/file-%d", folder, i), remove(name);
    remove(folder);
    puts("ok");
}
