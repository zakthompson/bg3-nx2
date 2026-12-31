// Only in a build with BG3_SPLIT_TRY=ON: large files in parts (big_file.h) on a real card, instead of showing the page. Makes a second Models.pak
// (8.9 GB) from the game's own, once growing like a download and once from loose parts as they come from a computer; compares both with
// the game's own, byte for byte, measures reading, and leaves nothing. Results go into launcher.txt.
#include "big_file.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <switch.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#define OWN "sdmc:/bg3-nx2/game/Data/Models.pak"
#define DIR "sdmc:/bg3-nx2/split-try"
static const size_t STEP = 8 << 20;
static std::vector<char> a(STEP), b(STEP);
using Clock = std::chrono::steady_clock;
static double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
template <class... T> static void say(const char *how, T... what) {
    if (FILE *f = fopen("sdmc:/bg3-nx2/launcher.txt", "a")) fprintf(f, "[split] "), fprintf(f, how, what...), fputc('\n', f), fclose(f);
}
static bool all(int fd, char *to, size_t n, bool out) {
    for (size_t done = 0; done < n;) {
        const ssize_t r = out ? write(fd, to + done, n - done) : read(fd, to + done, n - done);
        if (r <= 0) return false;
        done += (size_t)r;
    }
    return true;
}
static uint64_t size_of(const char *path, bool *file) {
    struct stat st;
    if (stat(path, &st)) return *file = false, 0;
    return *file = S_ISREG(st.st_mode), (uint64_t)st.st_size;
}
static void compare(const char *path, uint64_t size) {
    const int f = open(OWN, O_RDONLY), g = open(path, O_RDONLY);
    const auto t = Clock::now();
    uint64_t at = 0;
    bool same = f >= 0 && g >= 0;
    for (; same && at < size; at += STEP) {
        const size_t n = size - at < STEP ? (size_t)(size - at) : STEP;
        same = all(f, a.data(), n, false) && all(g, b.data(), n, false) && !memcmp(a.data(), b.data(), n);
    }
    char more;
    same = same && read(g, &more, 1) == 0;
    say("%s: %s, %.0f s", path, same ? "the same, byte for byte" : "NOT THE SAME", since(t));
    if (f >= 0) close(f);
    if (g >= 0) close(g);
}
static void speed(const char *path, uint64_t size, unsigned seed) {
    const int f = open(path, O_RDONLY);
    if (f < 0) return say("%s doesn't open", path);
    auto t = Clock::now();
    lseek(f, (off_t)(size / 3), SEEK_SET);
    bool ok = true;
    for (int i = 0; i < 64; i++) ok = ok && all(f, a.data(), STEP, false);
    const double row = 64.0 * STEP / 1e6 / since(t);
    double most = 0;
    uint64_t r = seed;
    t = Clock::now();
    for (int i = 0; i < 3000; i++) { // anywhere, as the game does it
        r = r * 6364136223846793005ull + 1442695040888963407ull;
        const auto one = Clock::now();
        lseek(f, (off_t)((r >> 20) % ((size - 65536) >> 16) << 16), SEEK_SET), ok = all(f, a.data(), 65536, false) && ok;
        const double s = since(one);
        if (s > most) most = s;
    }
    say("%s: %.0f MB/s in a row; 64 KB anywhere %.3f ms each, at the most %.1f%s", path, row, since(t) / 3, most * 1000, ok ? "" : ", FAILED");
    close(f);
}
// FAT32 keeps no word on files that lie in one piece: each jump follows a chain through the file. A file scattered over an exFAT card needs its
// chain, too. If the console followed it from the start each time, the end of the file would be slower than its beginning
static void zone(int f, const char *what, uint64_t from, uint64_t to, bool turns) {
    uint64_t r = 7;
    double most = 0;
    const auto t = Clock::now();
    bool ok = true;
    for (int i = 0; i < 1500; i++) {
        r = r * 6364136223846793005ull + 1442695040888963407ull;
        uint64_t at = from + (r >> 20) % ((to - from - 65536) >> 16 << 16);
        if (turns && i % 2) at = (r >> 20) % (64 << 20); // back to the beginning every other time
        const auto one = Clock::now();
        lseek(f, (off_t)(at & ~65535ull), SEEK_SET), ok = all(f, a.data(), 65536, false) && ok;
        if (const double s = since(one); s > most) most = s;
    }
    say("  %s: %.3f ms each, at the most %.1f%s", what, since(t) / 1.5, most * 1000, ok ? "" : ", FAILED");
}
static void scattered() {
    const uint64_t size = 4000ull << 20;
    const size_t bit = 256 << 10;
    int f[3];
    const char *name[3] = {DIR "/scattered", DIR "/between", DIR "/whole"};
    for (int i = 0; i < 3; i++) f[i] = open(name[i], O_RDWR | O_CREAT | O_TRUNC, 0666);
    bool ok = f[0] >= 0 && f[1] >= 0 && f[2] >= 0;
    for (uint64_t at = 0; ok && at < size; at += bit) ok = all(f[0], a.data(), bit, true) && all(f[1], b.data(), bit, true);
    for (uint64_t at = 0; ok && at < size; at += STEP) ok = all(f[2], a.data(), STEP, true);
    for (int i = 0; i < 3; i++) close(f[i]);
    say("a file of 4.2 GB in pieces of 256 KB, and one written in a row: %s", ok ? "made" : "NOT MADE");
    for (int i = 0; ok && i < 3; i += 2) {
        const int g = open(name[i], O_RDONLY);
        const auto t = Clock::now();
        for (int k = 0; k < 64; k++) all(g, a.data(), STEP, false);
        say("%s: %.0f MB/s in a row", i ? "in a row" : "scattered", 64.0 * STEP / 1e6 / since(t));
        zone(g, "its first 200 MB", 0, 200 << 20, false), zone(g, "its last 200 MB", size - (200 << 20), size, false), zone(g, "anywhere", 0, size, false), zone(g, "end and beginning in turns", size - (200 << 20), size, true);
        close(g);
    }
    for (const char *n : name) remove(n);
}
void split_try() {
    appletSetMediaPlaybackState(true); // the console stays awake
    bool file;
    const uint64_t size = size_of(OWN, &file);
    say("start; the game's own Models.pak: %llu bytes", (unsigned long long)size);
    mkdir(DIR, 0777);
    { // does this card take large files as they are?
        const int f = open(DIR "/plain", O_RDWR | O_CREAT, 0666);
        const int r = ftruncate(f, ((off_t)1 << 32) + 1);
        say("a plain file over 4 GB: %s", r ? "refused, as on FAT32" : "taken");
        if (ftruncate(f, 0)) {}
        close(f), remove(DIR "/plain");
    }
    // As the download does it: grows, a gap first now and then, then gets its name
    bool ok = big_file_make(DIR "/grown.part");
    int in = open(OWN, O_RDONLY), out = open(DIR "/grown.part", O_RDWR | O_CREAT, 0666);
    auto t = Clock::now();
    for (uint64_t at = 0; ok && at < size; at += 2 * STEP) {
        const size_t n = size - at < STEP ? (size_t)(size - at) : STEP, m = size - at - n < STEP ? (size_t)(size - at - n) : STEP;
        ok = all(in, a.data(), n, false) && all(in, b.data(), m, false); // the second half first
        if (ok && m) ok = !ftruncate(out, (off_t)(at + n)) && lseek(out, (off_t)(at + n), SEEK_SET) == (off_t)(at + n) && all(out, b.data(), m, true);
        ok = ok && lseek(out, (off_t)at, SEEK_SET) == (off_t)at && all(out, a.data(), n, true);
    }
    ok = !fsync(out) && ok, ok = !close(out) && ok, close(in);
    const int renamed = rename(DIR "/grown.part", DIR "/grown");
    uint64_t is = size_of(DIR "/grown", &file);
    say("grown: written %s, %.0f MB/s; renamed %s; seen as %s of %llu bytes", ok ? "well" : "BADLY", (double)size / 1e6 / since(t), renamed ? "NOT" : "well", file ? "a file" : "NOT A FILE", (unsigned long long)is);
    compare(DIR "/grown", size);
    speed(OWN, size, 1), speed(DIR "/grown", size, 2), speed(OWN, size, 3), speed(DIR "/grown", size, 4);
    // From a computer: a folder with 00, 01, 02
    mkdir(DIR "/parts", 0777), ok = true, in = open(OWN, O_RDONLY);
    for (uint64_t at = 0, n = 0; ok && at < size; n++) {
        if (n) say("before the last part: joined %s", big_file_join(DIR "/parts", size) ? "ALREADY" : "not yet, right");
        out = open((std::string(DIR "/parts/0") + std::to_string(n)).c_str(), O_RDWR | O_CREAT | O_TRUNC, 0666);
        const uint64_t end = size - at < BIG_PART ? size : at + BIG_PART;
        while (ok && at < end) {
            const size_t k = end - at < STEP ? (size_t)(end - at) : STEP;
            ok = all(in, a.data(), k, false) && all(out, a.data(), k, true), at += k;
        }
        ok = !close(out) && ok;
    }
    close(in);
    for (const char *p : {"/parts/._00", "/parts/._01", "/parts/.DS_Store"}) if (FILE *f = fopen((std::string(DIR) + p).c_str(), "w")) fputs("a Mac's", f), fclose(f);
    const bool joined = big_file_join(DIR "/parts", size);
    is = size_of(DIR "/parts", &file);
    say("parts: written %s, joined %s; seen as %s of %llu bytes", ok ? "well" : "BADLY", joined ? "well" : "NOT", file ? "a file" : "NOT A FILE", (unsigned long long)is);
    compare(DIR "/parts", size);
    // Loose parts that never became one, and all away again
    mkdir(DIR "/loose", 0777);
    for (const char *p : {"/loose/00", "/loose/01", "/loose/._00"}) if (FILE *f = fopen((std::string(DIR) + p).c_str(), "w")) fputs("x", f), fclose(f);
    say("loose parts: cleared %s", big_file_clear(DIR "/loose") ? "well" : "NOT");
    scattered();
    const int gone = remove(DIR "/grown") || remove(DIR "/parts") || rmdir(DIR);
    say("everything away: %s", gone ? "NOT" : "yes");
    say("end");
    appletSetMediaPlaybackState(false);
}
