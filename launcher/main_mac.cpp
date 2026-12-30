// The launcher on the Mac, to work on the page: launcher-mac <settings.txt>. The sign-in to Steam goes beside it, into <settings.txt>.steam, and the saves into the folder <settings.txt>.saves, which it syncs both ways. "Play" only says so and ends.
// BG3_LAUNCHER_GAME=<folder with bin and Data>, BG3_LAUNCHER_BIN=<folder with the three program files>: the game, and the translation goes into <settings.txt>.nxi. BG3_LAUNCHER_KEY=<file of a sign-in>: for downloading the game.
// BG3_LAUNCHER_FOR=<s>: ends by itself after so long. BG3_LAUNCHER_PRESS=<a, b, x, y, u, d, l, r ...>: presses these, one every half second; anything else is a pause.
#include "page.hpp"
extern "C" {
#include "options.h"
}
#include <chrono>
#include <cstdlib>
#include <filesystem>

#include <curl/curl.h>

int main(int argc, char **argv) {
    const std::string settings = std::filesystem::absolute(argc > 1 ? argv[1] : "settings.txt"); // borealis goes to another folder
    curl_global_init(CURL_GLOBAL_DEFAULT);
    if (!brls::Application::init()) return 1;
    brls::Application::createWindow("bg3-nx2 launcher");
    brls::Application::getPlatform()->setThemeVariant(brls::ThemeVariant::DARK);
    options_tidy(settings.c_str());
    const auto steam = bg3_steam_start({settings + ".steam", settings + ".saves/Public", settings + ".saves/copies", settings + ".saves/sync.txt", settings + ".log"});
    const auto from = [](const char *name) { const char *v = getenv(name); return std::string(v ? v : ""); };
    const auto game = std::make_shared<Game>(GamePlace{from("BG3_LAUNCHER_GAME"), from("BG3_LAUNCHER_BIN"), settings + ".nxi", settings + ".log", from("BG3_LAUNCHER_KEY"), settings + ".load"});
    brls::Application::pushActivity(new brls::Activity(bg3_launcher_page(settings, steam, game, [] {
        printf("play\n");
        brls::Application::quit();
    })));
    const char *limit = getenv("BG3_LAUNCHER_FOR");
    const auto begin = std::chrono::steady_clock::now();
    const char *press = getenv("BG3_LAUNCHER_PRESS");
    size_t pressed = 0;
    while (brls::Application::mainLoop()) {
        const auto since = std::chrono::steady_clock::now() - begin;
        if (press && press[pressed] && since > std::chrono::milliseconds(500 * (pressed + 2))) {
            const char p = press[pressed++];
            const std::string names = "abxyudlr";
            const brls::ControllerButton buttons[] = {brls::BUTTON_A, brls::BUTTON_B, brls::BUTTON_X, brls::BUTTON_Y, brls::BUTTON_NAV_UP, brls::BUTTON_NAV_DOWN, brls::BUTTON_NAV_LEFT, brls::BUTTON_NAV_RIGHT};
            if (const size_t at = names.find(p); at != std::string::npos) brls::Application::onControllerButtonPressed(buttons[at], false);
        }
        if (limit && since > std::chrono::seconds(atoi(limit))) break;
    }
    bg3_steam_end(steam);
    return 0;
}
