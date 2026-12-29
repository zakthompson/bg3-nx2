// The launcher on the console, a program of its own for now: "Play" has the homebrew loader start the game after it.
#include "page.hpp"
#include <cstdio>
#include <curl/curl.h>
#include <switch.h>

#define GAME "sdmc:/switch/bg3-nx2/bg3-nx2.nro"
#define SETTINGS "sdmc:/bg3-nx2/settings.txt"
#define STEAM_KEY "sdmc:/bg3-nx2/steam.txt"
#define SAVES "sdmc:/bg3-nx2/user/Larian Studios/Baldur's Gate 3/PlayerProfiles/Public"
#define COPIES "sdmc:/bg3-nx2/save-copies"
#define SYNCED "sdmc:/bg3-nx2/sync.txt"

int main() {
    // What borealis asks: files, fonts, language, theme, battery, network and the buttons' events
    romfsInit();
    plInitialize(PlServiceType_User);
    setInitialize();
    setsysInitialize();
    psmInitialize();
    nifmInitialize(NifmServiceType_User);
    hidsysInitialize();
    socketInitializeDefault();
    curl_global_init(CURL_GLOBAL_DEFAULT);
    bool play = false;
    if (brls::Application::init()) {
        brls::Application::createWindow("bg3-nx2");
        brls::Application::getPlatform()->setThemeVariant(brls::ThemeVariant::DARK);
        const auto steam = bg3_steam_start({STEAM_KEY, SAVES, COPIES, SYNCED, "sdmc:/bg3-nx2/launcher.txt"});
        const auto game = std::make_shared<Game>(GamePlace{"sdmc:/bg3-nx2/game", "sdmc:/bg3-nx2/game/bin", "sdmc:/bg3-nx2/bg3.nxi", "sdmc:/bg3-nx2/launcher.txt"});
        brls::Application::pushActivity(new brls::Activity(bg3_launcher_page(SETTINGS, steam, game, [&play] {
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
    if (play && envHasNextLoad()) envSetNextLoad(GAME, GAME " --play"); // see player_defaults in platform/switch2/main.c
    return 0;
}
