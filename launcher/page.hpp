// The launcher's only page: play, and the options of options.h. Every change is saved at once.
#pragma once
#include "game_view.hpp"
#include "steam_view.hpp"
#include <borealis.hpp>
#include <functional>
#include <string>
brls::View *bg3_launcher_page(const std::string &settings, const std::shared_ptr<Steam> &steam, const std::shared_ptr<Game> &game, std::function<void()> play);
