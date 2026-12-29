// Only in a build with BG3_LOAD_TRY=ON: measures the download on the console instead of showing the page. Fetches into a folder of
// its own, with several numbers of connections one after the other, and writes the speeds into launcher.txt.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <sys/statvfs.h>
#include <thread>
extern "C" {
#include "game_files.h"
#include "game_load.h"
#include "steam_login.h"
#include "steam_net.h"
}
#define DIR "sdmc:/bg3-nx2/load-try"
static void say(const char *text) {
    if (FILE *f = fopen("sdmc:/bg3-nx2/launcher.txt", "a")) fprintf(f, "[try] %s\n", text), fclose(f);
}
void load_try(const char *key, int sessions) {
    char s[300], error[200] = "";
    struct statvfs fs;
    if (!statvfs("sdmc:/", &fs)) snprintf(s, sizeof s, "%d socket sessions; card: %.1f GB free", sessions, (double)fs.f_bavail * (double)fs.f_frsize / 1e9), say(s);
    // Few files, so that the room for the whole game isn't needed: two large ones
    static GameFile want[2];
    int n = 0;
    for (int i = 0; i < bg3_game_file_count && n < 2; i++)
        if (bg3_game_files[i].size > 2000000000 && bg3_game_files[i].size < 4000000000) want[n++] = bg3_game_files[i];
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
    for (const int threads : {4, 12, 24, 40}) {
        bool stop = false;
        std::atomic<bool> ended{false};
        LoadProgress p{};
        const LoadPlace at = {DIR "/game", DIR "/download.bin", want, n, threads};
        using Clock = std::chrono::steady_clock;
        const auto t0 = Clock::now();
        const auto since = [&] { return std::chrono::duration<double>(Clock::now() - t0).count(); };
        uint64_t came0 = 0, done0 = 0;
        double from = 0, to = 0, stopped = 0;
        std::thread watch([&] { // the first 8 seconds don't count: the connections are only being made
            while (!ended && since() < 8) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            came0 = __atomic_load_n(&p.came, __ATOMIC_RELAXED), done0 = __atomic_load_n(&p.done, __ATOMIC_RELAXED), from = since();
            while (!ended && since() < 38) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            came0 = __atomic_load_n(&p.came, __ATOMIC_RELAXED) - came0, done0 = __atomic_load_n(&p.done, __ATOMIC_RELAXED) - done0, to = since();
            steam_stop(&stop), stopped = since();
        });
        why = "";
        const bool all = game_load_run(&at, depot, 2, hosts, servers, &stop, &p, &why);
        ended = true;
        const double end = since();
        watch.join();
        snprintf(s, sizeof s, "%d connections: %.1f MB/s over the line, %.1f MB/s of files, for %.0f s; stopping took %.1f s; %s%s", threads, (double)came0 / 1e6 / (to - from), (double)done0 / 1e6 / (to - from), to - from, end - stopped, all ? "complete " : "", why ? why : "");
        say(s);
        if (all) break;
    }
    game_load_forget(depot);
    say("end");
}
