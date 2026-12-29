// See game_view.hpp.
#include "game_view.hpp"
extern "C" {
#include "../runtime/src/translate.h"
#include "translate_host.h"
}

bool Game::look() {
    complete = game_look(at.game.c_str(), &seen);
    fits = bg3_translation_fits(at.image.c_str());
    return complete;
}
void Game::translate() {
    if (state == RUNNING) return;
    if (thread.joinable()) thread.join();
    state = RUNNING, ended = IDLE;
    translate_log(at.log.c_str());
    brls::Application::getPlatform()->disableScreenDimming(true, "the game is being prepared", "bg3-nx2");
    thread = std::thread([this] {
        const int failed = bg3_translate(at.bin.c_str(), at.image.c_str(), 5); // the sixth core is for the page
        __atomic_store_n(&ended, failed ? FAILED : DONE, __ATOMIC_RELEASE);
    });
    timer.setCallback([this] {
        const int e = __atomic_load_n(&ended, __ATOMIC_ACQUIRE);
        if (e == IDLE) { if (changed) changed(); return; }
        timer.stop();
        thread.join();
        brls::Application::getPlatform()->disableScreenDimming(false, "", "bg3-nx2");
        state = e;
        look();
        if (changed) changed();
        if (e == DONE && fits && done) done();
    });
    timer.start(200);
    if (changed) changed();
}
Game::~Game() {
    timer.stop();
    if (!thread.joinable()) return;
    bg3_translate_stop(1);
    thread.join();
    bg3_translate_stop(0);
}
std::string Game::text() const {
    if (state == RUNNING) return "Preparing the game, once: " + std::to_string(bg3_translate_percent()) + " %";
    if (!complete) return seen.other_version ? "Another version of the game" : seen.there ? "The game isn't complete" : "The game isn't on the card yet";
    if (state == FAILED) return "Couldn't be prepared";
    return fits ? "Baldur's Gate 3" : "Prepares the game first, about half a minute";
}
std::string Game::help() const {
    if (seen.other_version) return "The game on the card is another version than the one this port is made for: 4.1.1.7854485 for Linux. The README says how to get that one.";
    if (!seen.there) return "Baldur's Gate 3 isn't on the card yet.\n\nCopy the folders bin and Data of its Linux version into the folder bg3-nx2/game on the card. The README says how to get them.";
    const int n = seen.missing + seen.wrong;
    char size[32];
    snprintf(size, sizeof size, "%.1f GB", (double)seen.bytes / 1e9);
    std::string s = std::to_string(n) + " of the game's " + std::to_string(bg3_game_file_count) + " files " + (n == 1 ? "is" : "are") + " missing or cut short (" + size + ")" + (n == 1 ? ": " : ", the first is ") + seen.first + ".";
    if (seen.too_large == n) s += "\n\nOnly files over 4 GB are affected. A card formatted as FAT32 can't hold them; it has to be exFAT.";
    return s;
}
