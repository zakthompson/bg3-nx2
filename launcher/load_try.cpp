// Only in a build with BG3_LOAD_TRY=ON: downloads one file of more than 4 GB into a folder of its own on the console, instead of
// showing the page, and compares it with the one of the game that is there. Speeds and result go into launcher.txt.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sys/statvfs.h>
#include <thread>
#include <vector>
extern "C" {
#include "game_files.h"
#include "game_load.h"
#include "steam_login.h"
#include "steam_net.h"
}
#define DIR "sdmc:/bg3-nx2/load-try"
#ifndef BG3_LOAD_SPLIT
#define BG3_LOAD_SPLIT 0 // 1: in parts, as on a card of FAT32 (big_file.h)
#endif
static void say(const char *text) {
    if (FILE *f = fopen("sdmc:/bg3-nx2/launcher.txt", "a")) fprintf(f, "[try] %s\n", text), fclose(f);
}
static void compare(const char *name) {
    char a[300], b[300], s[400];
    snprintf(a, sizeof a, DIR "/game/%s", name), snprintf(b, sizeof b, "sdmc:/bg3-nx2/game/%s", name);
    FILE *f = fopen(a, "rb"), *g = fopen(b, "rb");
    std::vector<char> x(8 << 20), y(8 << 20);
    unsigned long long at = 0;
    bool same = f && g;
    while (same) {
        const size_t n = fread(x.data(), 1, x.size(), f), m = fread(y.data(), 1, y.size(), g);
        same = n == m && !memcmp(x.data(), y.data(), n);
        if (!n) break;
        at += n;
    }
    if (f) fclose(f);
    if (g) fclose(g);
    snprintf(s, sizeof s, "%s: %s the game's own, %llu bytes compared", name, same ? "the same as" : "NOT the same as", at), say(s);
}
void load_try(const char *key, int sessions) {
    char s[300], error[200] = "";
    struct statvfs fs;
    if (!statvfs("sdmc:/", &fs)) snprintf(s, sizeof s, "%d socket sessions; card: %.1f GB free", sessions, (double)fs.f_bavail * (double)fs.f_frsize / 1e9), say(s);
    static GameFile want[1];
    int n = 0;
    for (int i = 0; i < bg3_game_file_count && !n; i++)
        if (!strcmp(bg3_game_files[i].path, "Data/Models.pak")) want[n++] = bg3_game_files[i];
    snprintf(s, sizeof s, "off_t has %d bytes", (int)sizeof(off_t)), say(s);
    SteamKey k;
    if (!steam_key_read(key, &k)) return say("no sign-in");
    LoadDepot depot[2] = {};
    char hosts[8][128];
    int servers = 0;
    const char *why = "";
    SteamLine *line = steam_open(nullptr, error, sizeof error);
    const bool ok = line && steam_logon(line, k.account, k.steamid, k.token) == 1 && game_load_ask(line, depot, hosts, 8, &servers, &why);
    steam_key_wipe(&k), steam_close(line);
    if (!ok) return snprintf(s, sizeof s, "nothing to load: %s %s", error, why), say(s);
    bool went = false, all = false;
    for (const int threads : {10, 10}) { // the second goes on where the first is stopped
        bool stop = false;
        std::atomic<bool> ended{false};
        LoadProgress p{};
        const LoadPlace at = {DIR "/game", DIR "/download.bin", want, n, threads, BG3_LOAD_SPLIT};
        using Clock = std::chrono::steady_clock;
        const auto t0 = Clock::now();
        const auto since = [&] { return std::chrono::duration<double>(Clock::now() - t0).count(); };
        uint64_t came0 = 0, done0 = 0;
        double from = 0, to = 0, stopped = 0;
        std::thread watch([&] { // the first 8 seconds don't count: the connections are only being made
            while (!ended && since() < 8) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            came0 = __atomic_load_n(&p.came, __ATOMIC_RELAXED), done0 = __atomic_load_n(&p.done, __ATOMIC_RELAXED), from = since();
            while (!ended && since() < (went ? 1200 : 68)) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            came0 = __atomic_load_n(&p.came, __ATOMIC_RELAXED) - came0, done0 = __atomic_load_n(&p.done, __ATOMIC_RELAXED) - done0, to = since();
            steam_stop(&stop), stopped = since();
        });
        why = "";
        all = game_load_run(&at, depot, 2, hosts, servers, &stop, &p, &why);
        ended = true;
        const double end = since();
        watch.join();
        snprintf(s, sizeof s, "%d connections: %.1f MB/s over the line, %.1f MB/s of files, for %.0f s; stopping took %.1f s; %s%s", threads, (double)came0 / 1e6 / (to - from), (double)done0 / 1e6 / (to - from), to - from, end - stopped, all ? "complete " : "", why ? why : "");
        say(s);
        say(p.large == 2 ? "written in parts" : p.large == 1 ? "written as an ordinary file" : "nothing large");
        went = true;
        if (all) break;
    }
    game_load_forget(depot);
    if (all) compare(want[0].path);
    say("end");
}
