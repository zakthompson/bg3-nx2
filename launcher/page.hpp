// The launcher's only page: play, and the options of options.h. Every change is saved at once.
#pragma once
#include <borealis.hpp>
#include <functional>
#include <string>
// key: the file with the sign-in to Steam
brls::View *bg3_launcher_page(const std::string &settings, const std::string &key, std::function<void()> play);
