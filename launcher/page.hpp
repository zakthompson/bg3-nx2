// The launcher's only page: play, and the options of options.h. Every change is saved at once.
#pragma once
#include "steam_view.hpp"
#include <borealis.hpp>
#include <functional>
#include <string>
brls::View *bg3_launcher_page(const std::string &settings, const std::shared_ptr<Steam> &steam, std::function<void()> play);
