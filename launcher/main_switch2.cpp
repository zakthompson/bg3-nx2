// The launcher on the console, a program of its own for now: "Play" has the homebrew loader start the game after it.
#include "page.hpp"
extern "C" {
#include "options.h"
#include "../platform/os/card_names.h"
#include "../platform/os/version.h"
}
#include <cstdio>
#include <curl/curl.h>
#include <ctime>
#include <switch.h>
#include <sys/statvfs.h>
#include <unistd.h>

// The launcher itself is bg3-nx2.nro there: of a folder the homebrew menu shows only the program with the folder's name, if there is one
#define GAME "sdmc:/switch/bg3-nx2/bg3-game.nro"
#define SETTINGS "sdmc:/bg3-nx2/settings.txt"
#define STEAM_KEY "sdmc:/bg3-nx2/steam.txt"
#define SAVES "sdmc:/bg3-nx2/user/Larian Studios/Baldur's Gate 3/PlayerProfiles/Public"
#define COPIES "sdmc:/bg3-nx2/save-copies"
#define SYNCED "sdmc:/bg3-nx2/sync.txt"
#ifdef BG3_PAGE_TRY // the page with a folder of its own, to try the download beside a game that is there
#define GAME_DIR "sdmc:/bg3-nx2/load-try"
void page_try(); // page_try.cpp
#else
#define GAME_DIR "sdmc:/bg3-nx2"
#endif
#ifdef BG3_SPLIT_TRY
void split_try();
#endif
#ifdef BG3_LOAD_TRY
void load_try(const char *key, int sessions);
#endif

// The download has many connections, each waiting in a thread of its own; every waiting one needs a session with the system's
// network service. 3 are usual; it gives 12, not 24. Larger receive buffers for the same reason
static void network() {
    SocketInitConfig c = *socketGetDefaultInitConfig();
    c.tcp_rx_buf_size = 0x20000, c.tcp_rx_buf_max_size = 0x40000;
    for (const u32 sessions : {12u, 3u}) {
        c.num_bsd_sessions = sessions;
        if (R_SUCCEEDED(socketInitialize(&c))) {
#ifdef BG3_LOAD_TRY
            load_try(STEAM_KEY, (int)sessions);
#endif
            return;
        }
    }
    socketInitializeDefault();
}

// For whoever reads the log of somebody else's console
static void about_this_console() {
    FILE *f = fopen("sdmc:/bg3-nx2/launcher.txt", "a");
    if (!f) return;
    const u32 v = hosversionGet();
    char when[32] = "";
    const time_t t = time(nullptr);
    if (const tm *l = localtime(&t)) strftime(when, sizeof when, "%F %T", l);
    struct statvfs card;
    const double left = statvfs("sdmc:/", &card) ? -1 : (double)card.f_bavail * (double)card.f_frsize / 1e9;
    fprintf(f, "%s launcher " BG3_VERSION ", build " BG3_BUILD "; system %u.%u.%u, %.1f GB free on the card\n", when, HOSVER_MAJOR(v), HOSVER_MINOR(v), HOSVER_MICRO(v), left);
    fclose(f);
}

int main() {
    // What borealis asks: files, fonts, language, theme, battery, network and the buttons' events
    card_names_start();
    romfsInit();
    plInitialize(PlServiceType_User);
    setInitialize();
    setsysInitialize();
    psmInitialize();
    nifmInitialize(NifmServiceType_User);
    hidsysInitialize();
    curl_global_init(CURL_GLOBAL_DEFAULT);
    network();
#ifdef BG3_SPLIT_TRY
    split_try();
#endif
#ifdef BG3_PAGE_TRY
    page_try();
#endif
    bool play = false;
    if (brls::Application::init()) {
        brls::Application::createWindow("bg3-nx2");
        brls::Application::getPlatform()->setThemeVariant(brls::ThemeVariant::DARK);
        options_tidy(SETTINGS);
        about_this_console();
        const auto steam = bg3_steam_start({STEAM_KEY, SAVES, COPIES, SYNCED, "sdmc:/bg3-nx2/launcher.txt"});
        const auto game = std::make_shared<Game>(GamePlace{GAME_DIR "/game", GAME_DIR "/game/bin", GAME_DIR "/bg3.nxi", "sdmc:/bg3-nx2/launcher.txt", STEAM_KEY, GAME_DIR "/download.bin"});
        brls::Application::pushActivity(new brls::Activity(bg3_launcher_page(SETTINGS, steam, game, [&play] {
            // What would otherwise end on a black screen or back in the menu without a word
            const AppletType t = appletGetAppletType();
            const char *why = access(GAME, F_OK) ? "bg3-game.nro is missing. It belongs beside the launcher, in switch/bg3-nx2 on the card."
                              : t != AppletType_Application && t != AppletType_SystemApplication
                                  ? "The game needs the console's whole memory. Close the homebrew menu, then hold R while you start any game: the homebrew menu opens in its place."
                              : !envHasNextLoad() ? "The launcher can't start the game from this homebrew menu. Please open it from hbmenu."
                                                  : nullptr;
            if (why) {
                auto *say = new brls::Dialog(why);
                say->addButton("OK", [] {});
                say->open();
                return;
            }
            play = true;
            brls::Application::quit();
        })));
        while (brls::Application::mainLoop()) {}
        bg3_steam_end(steam);
    }
    curl_global_cleanup();
    socketExit();
    hidsysExit();
    nifmExit();
    psmExit();
    setsysExit();
    setExit();
    plExit();
    romfsExit();
    if (play) envSetNextLoad(GAME, GAME " --play"); // see player_defaults in platform/switch2/main.c
    return 0;
}
