// Only in a build with BG3_PAGE_TRY=ON, whose page has a game folder of its own: once everything is in it, all of it is compared, byte for
// byte, with the game that is there. What differs and the result go into launcher.txt.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <switch.h>
#include <thread>
#include <vector>
extern "C" {
#include "game_files.h"
}
#define GAME "sdmc:/bg3-nx2"
#define TRY GAME "/load-try"
static void say(const char *text) {
    if (FILE *f = fopen(GAME "/launcher.txt", "a")) fprintf(f, "[try] %s\n", text), fclose(f);
}
static bool same(const char *name, std::vector<char> &x, std::vector<char> &y, uint64_t *bytes) {
    FILE *f = fopen((std::string(TRY "/") + name).c_str(), "rb"), *g = fopen((std::string(GAME "/") + name).c_str(), "rb");
    bool ok = f && g;
    if (f) setvbuf(f, nullptr, _IONBF, 0);
    if (g) setvbuf(g, nullptr, _IONBF, 0);
    while (ok) {
        const size_t n = fread(x.data(), 1, x.size(), f), m = fread(y.data(), 1, y.size(), g);
        ok = n == m && !memcmp(x.data(), y.data(), n) && !ferror(f) && !ferror(g);
        if (!n) break;
        *bytes += n;
    }
    if (f) fclose(f);
    if (g) fclose(g);
    return ok;
}
void page_try() {
    GameLook l;
    if (!game_look(TRY "/game", &l)) return;
    new std::thread([] { // kept, not detached: the console's library refuses that (88), and std::thread throws then
        appletSetMediaPlaybackState(true); // the console stays awake
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<char> x(8 << 20), y(8 << 20);
        uint64_t bytes = 0;
        int other = 0, files = 0;
        const auto look = [&](const std::string &name) {
            const bool ok = same(name.c_str(), x, y, &bytes);
            files++, other += !ok;
            if (!ok) say(("NOT the same: " + name).c_str());
        };
        say("comparing");
        look("bg3.nxi"), look("game/Data/TexturesSmall.pak");
        for (int i = 0; i < bg3_game_file_count; i++) look(std::string("game/") + bg3_game_files[i].path);
        char s[200];
        snprintf(s, sizeof s, "compared: %d files, %d not the same, %llu bytes, %.0f s", files, other, (unsigned long long)bytes, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        say(s);
        appletSetMediaPlaybackState(false);
    });
}
