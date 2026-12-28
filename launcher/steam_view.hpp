// Steam in the launcher: one worker for as long as the launcher runs, which syncs by itself whenever it can, and the page behind "Steam cloud".
#pragma once
#include <borealis.hpp>
#include <functional>
#include <memory>
#include <string>
struct SteamFiles {
    std::string key;    // the sign-in
    std::string saves;  // the game's PlayerProfiles/Public
    std::string copies; // saves that a sync has replaced
    std::string synced; // what both sides had after the last sync
    std::string log;
};
class Steam; // everything here is for the interface's thread
std::shared_ptr<Steam> bg3_steam_start(const SteamFiles &files); // begins to sync if somebody is signed in
void bg3_steam_end(const std::shared_ptr<Steam> &steam);         // stops and waits for it, some seconds at most
std::string bg3_steam_status(const std::shared_ptr<Steam> &steam); // a few words for the first page
bool bg3_steam_busy(const std::shared_ptr<Steam> &steam);
bool bg3_steam_missing(const std::shared_ptr<Steam> &steam); // the last sync didn't get everything through
void bg3_steam_first_page(const std::shared_ptr<Steam> &steam, std::function<void()> changed); // called whenever one of the three above changes
brls::View *bg3_steam_page(const std::shared_ptr<Steam> &steam);
