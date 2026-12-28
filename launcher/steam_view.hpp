// The page behind "Steam cloud": a QR code to sign in with, then "Sync now".
#pragma once
#include <borealis.hpp>
#include <functional>
#include <string>
struct SteamFiles {
    std::string key;    // the sign-in
    std::string saves;  // the game's PlayerProfiles/Public
    std::string copies; // saves that a sync has replaced
    std::string synced; // what both sides had after the last sync
};
std::string bg3_steam_account(const std::string &key); // who is signed in, "" for nobody
// `changed` is called on the interface's thread after a sign-in or a sign-out
brls::View *bg3_steam_page(const SteamFiles &files, std::function<void()> changed);
