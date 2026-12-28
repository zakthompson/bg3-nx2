// The launcher on the console, a program of its own for now: "Play" has the homebrew loader start the game after it.
#include "page.hpp"
#include <cstdio>
#include <switch.h>

#define GAME "sdmc:/switch/bg3-nx2/bg3-nx2.nro"
#define SETTINGS "sdmc:/bg3-nx2/settings.txt"

int main() {
    // What borealis asks: files, fonts, language, theme, battery, network and the buttons' events
    romfsInit();
    plInitialize(PlServiceType_User);
    setInitialize();
    setsysInitialize();
    psmInitialize();
    nifmInitialize(NifmServiceType_User);
    hidsysInitialize();
    bool play = false;
    if (brls::Application::init()) {
        brls::Application::createWindow("bg3-nx2");
        brls::Application::getPlatform()->setThemeVariant(brls::ThemeVariant::DARK);
        brls::Application::pushActivity(new brls::Activity(bg3_launcher_page(SETTINGS, [&play] {
            play = true;
            brls::Application::quit();
        })));
        while (brls::Application::mainLoop()) {}
    }
    hidsysExit();
    nifmExit();
    psmExit();
    setsysExit();
    setExit();
    plExit();
    romfsExit();
    if (play && envHasNextLoad()) envSetNextLoad(GAME, GAME);
    return 0;
}
