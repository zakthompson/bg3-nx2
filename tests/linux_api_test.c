// Checks platform/os/fds.c and linux_misc.c against what Linux does.
#include "../platform/os/linux_api.h"
#include "../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { printf("failed: %s, line %d\n", #x, __LINE__); exit(1); } } while (0)

FILE *lx_fopen(const char *path, const char *mode);
int lx_fileno(FILE *f);
int lx_saving(void);
extern uint64_t lx_save_patience;

// The game puts a save together in Temp/<its name>, copies it to the other saves with sendfile and then deletes the first. Until the copy is whole it must count as
// unfinished, between its files too.
static void saving(void) {
    char folder[] = "/tmp/bg3-nx2-test.XXXXXX", p[5][90];
    CHECK(mkdtemp(folder));
    static const char *const part[] = {"/Temp", "/Temp/Story", "/Temp/Zar'ath-1__QuickSave_1", "/Story"};
    for (int i = 0; i < 4; i++) {
        snprintf(p[0], sizeof p[0], "%s%s", folder, part[i]);
        CHECK(!mkdir(p[0], 0700));
    }
    static const char *const file[] = {"/Temp/Story/merge.dat", "/Temp/Zar'ath-1__QuickSave_1/meta.lsf", "/Temp/Zar'ath-1__QuickSave_1/QuickSave_1.lsv", "/Temp/Zar'ath-1__QuickSave_1/QuickSave_1.WebP", "/Story/QuickSave_1.lsv"};
    for (int i = 0; i < 5; i++) snprintf(p[i], sizeof p[i], "%s%s", folder, file[i]);
    const int make = 1 | LX_O_CREAT;
    int fd = lx_open(p[0], make, 0600);
    CHECK(fd >= 0 && !lx_saving() && !lx_close(fd));
    CHECK((fd = lx_open(p[1], make, 0600)) >= 0 && lx_saving() && !lx_close(fd) && lx_saving());
    CHECK((fd = lx_open(p[2], make, 0600)) >= 0 && lx_saving() && !lx_close(fd) && lx_saving());
    enum { SIZE = (5 << 20) / 2 + 7 }; // more than two steps
    char *all = malloc(SIZE), *back = malloc(SIZE);
    for (int i = 0; i < SIZE; i++) all[i] = (char)(i * 7 + i / 251);
    CHECK((fd = lx_open(p[2], 1, 0)) >= 0 && lx_write(fd, all, SIZE) == SIZE && !lx_close(fd) && lx_saving());
    int in = lx_open(p[2], 0, 0), out = lx_open(p[4], make | LX_O_TRUNC, 0600);
    CHECK(in >= 0 && out >= 0 && lx_saving() && lx_sendfile(out, in, NULL, SIZE + 100) == SIZE && lx_saving());
    CHECK(!lx_close(in) && lx_saving() && !lx_close(out) && !lx_saving());
    CHECK((fd = lx_open(p[4], 0, 0)) >= 0 && !lx_saving() && lx_read(fd, back, SIZE) == SIZE && !memcmp(all, back, SIZE) && !lx_close(fd));
    CHECK(lx_sendfile(-1, -1, NULL, 10) == -1);
    free(all), free(back);
    CHECK((fd = lx_open(p[1], 0, 0)) >= 0 && !lx_saving() && !lx_close(fd)); // only read
    CHECK((fd = lx_open(p[4], 1, 0)) >= 0 && lx_saving() && !lx_close(fd) && !lx_saving()); // written in its place
    CHECK((fd = lx_open(p[1], 1, 0)) >= 0 && !lx_close(fd) && lx_saving()); // one that fails must not count for ever
    lx_save_patience = 0;
    CHECK(!lx_saving());
    lx_save_patience = 20000000000;
    CHECK(!lx_saving());
    for (int i = 0; i < 5; i++) remove(p[i]);
    for (int i = 3; i >= 0; i--) snprintf(p[0], sizeof p[0], "%s%s", folder, part[i]), remove(p[0]);
    CHECK(!remove(folder));
}
static int ev;
static void later(void *p) {
    (void)p;
    os_sleep_ns(20000000);
    uint64_t one = 1;
    CHECK(lx_write(ev, &one, 8) == 8);
}
static struct lx_sockaddr at_port(int port) { return (struct lx_sockaddr){2, (uint16_t)(port << 8 | port >> 8), 0x0100007f, {0}}; }
static int sender;
static void send_later(void *p) {
    os_sleep_ns(20000000);
    struct lx_sockaddr to = at_port(23253);
    struct lx_iovec v[2] = {{"late", 4}, {p, 1}};
    CHECK(lx_sendto(sender, v, 2, &to, sizeof to) == 5);
}
static void shut_later(void *p) {
    (void)p;
    os_sleep_ns(20000000);
    CHECK(lx_shutdown(sender, 2) == -1 && lx_errno(errno) == 107);
}
static void sockets(void) {
    char buf[64];
    struct lx_sockaddr a = at_port(23253), from, far = {2, a.port, 0x08080808, {0}};
    uint32_t len = sizeof from;
    size_t size;
    struct lx_iovec v = {"packet", 6};
    CHECK(lx_socket(2, 1, 0) == -1 && lx_errno(errno) == 97);
    int s = lx_socket(2, 2, 0), other = lx_socket(2, 2, LX_O_NONBLOCK);
    sender = lx_socket(2, 2, 0);
    CHECK(s >= 800 && !lx_bind(s, &a, sizeof a));
    CHECK(lx_bind(other, &a, sizeof a) == -1 && lx_errno(errno) == 98 && lx_bind(other, &far, sizeof far) == -1 && lx_errno(errno) == 99);
    // Packets keep their borders, their order and their sender.
    struct lx_pollfd p = {s, 1, 0};
    CHECK(lx_poll(&p, 1, 0) == 0);
    CHECK(lx_sendto(sender, &v, 1, &a, sizeof a) == 6 && lx_sendto(sender, &v, 1, &a, sizeof a) == 6 && lx_sendto(sender, &v, 0, &a, sizeof a) == 0);
    CHECK(lx_poll(&p, 1, 0) == 1);
    CHECK(lx_recvfrom(s, buf, 64, 2, NULL, NULL, NULL) == 6 && lx_recvfrom(s, buf, 3, 0, &from, &len, &size) == 3 && size == 6 && !memcmp(buf, "pac", 3));
    CHECK(len == 16 && from.family == 2 && from.ip == 0x0100007f && from.port);
    CHECK(lx_recvfrom(s, buf, 64, 0, NULL, NULL, NULL) == 6 && lx_recvfrom(s, buf, 64, 0, NULL, NULL, NULL) == 0);
    CHECK(lx_recvfrom(s, buf, 64, 0x40, NULL, NULL, NULL) == -1 && errno == EAGAIN);
    CHECK(lx_sockname(sender, &a, &len, 0) == 0 && a.port == from.port && a.ip == 0);
    // Answering, being connected, and what can't be reached.
    v.base = "answer";
    CHECK(lx_sendto(s, &v, 1, &from, sizeof from) == 6 && lx_read(sender, buf, 64) == 6 && !memcmp(buf, "answer", 6));
    a = at_port(23253);
    CHECK(lx_write(other, "x", 1) == -1 && lx_errno(errno) == 89 && !lx_connect(other, &a, sizeof a) && lx_write(other, "x", 1) == 1 && lx_read(s, buf, 64) == 1);
    CHECK(lx_sendto(sender, &v, 1, &far, sizeof far) == -1 && lx_errno(errno) == 101 && lx_connect(sender, &far, sizeof far) == -1);
    a = at_port(1);
    CHECK(lx_sendto(sender, &v, 1, &a, sizeof a) == 6);
    // Waiting: for a packet, for a while, and until it is shut down.
    CHECK(!os_thread_start(send_later, "!", 1 << 18) && lx_recvfrom(s, buf, 64, 0, NULL, NULL, NULL) == 5 && !memcmp(buf, "late!", 5));
    uint64_t t = os_monotonic_ns();
    CHECK(!lx_socket_patience(s, 30000000) && lx_recvfrom(s, buf, 64, 0, NULL, NULL, NULL) == -1 && errno == EAGAIN && os_monotonic_ns() - t >= 30000000);
    CHECK(!os_thread_start(shut_later, NULL, 1 << 18) && lx_recvfrom(sender, buf, 64, 0, NULL, NULL, NULL) == 0);
    CHECK(!lx_sendto(s, &v, 0, &from, sizeof from) && !lx_close(s) && !lx_close(other) && !lx_close(sender));
    s = lx_socket(2, 2, 0), a = at_port(23253);
    CHECK(!lx_bind(s, &a, sizeof a) && !lx_close(s) && lx_sockname(s, &a, &len, 0) == -1 && errno == EBADF);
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
    saving();
    // C++'s random_device reads this. The console has no such file, nor anything else outside the SD card.
    unsigned char r1[64] = {0}, r2[64] = {0}, none[64] = {0};
    int rnd = lx_open("/dev/urandom", 0, 0);
    struct lx_pollfd rp = {rnd, 1, 0};
    CHECK(rnd >= 0 && lx_read(rnd, r1, 64) == 64 && lx_read(rnd, r2, 64) == 64 && memcmp(r1, r2, 64) && memcmp(r1, none, 64));
    CHECK(lx_poll(&rp, 1, 0) == 1 && !lx_close(rnd) && lx_read(rnd, r1, 4) == -1);
    struct lx_stat no;
    CHECK(lx_open("/proc/self/status", 0, 0) == -1 && lx_errno(errno) == 2 && lx_stat("/etc", &no) == -1 && !lx_opendir("/usr/share"));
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

    sockets();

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
