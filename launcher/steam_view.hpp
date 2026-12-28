// The page behind "Steam cloud": a QR code to sign in with, then what is in the cloud.
#pragma once
#include <borealis.hpp>
#include <functional>
#include <string>
std::string bg3_steam_account(const std::string &key); // who is signed in, "" for nobody
// `changed` is called on the interface's thread after a sign-in or a sign-out
brls::View *bg3_steam_page(const std::string &key, std::function<void()> changed);
