// See page.hpp.
#include "page.hpp"
#include "steam_view.hpp"
extern "C" {
#include "options.h"
}
#include <cstdio>

using namespace brls;

namespace {
struct State { // lives as long as the page's cells
    std::string path;
    int picked[OPTIONS_MAX];
};
// A choice's name, and what it costs next to it in the list that opens
std::string described(const Choice &c) { return *(c.cost ? c.cost : "") ? std::string(c.label) + "  (" + c.cost + ")" : c.label; }
}

View *bg3_launcher_page(const std::string &settings, const SteamFiles &files, std::function<void()> play) {
    auto state = std::make_shared<State>();
    state->path = settings;
    options_read(settings.c_str(), state->picked);

    auto *list = new Box(Axis::COLUMN);
    list->setPadding(30, 60, 30, 60);

    auto *start = new DetailCell();
    start->setText("Play");
    start->setDetailText("Baldur's Gate 3");
    start->registerClickAction([play](View *) { play(); return true; });
    list->addView(start);

    auto *steam = new DetailCell();
    auto name = [steam, key = files.key] {
        const std::string who = bg3_steam_account(key);
        steam->setDetailText(who.empty() ? "Sign in" : who);
    };
    steam->setText("Steam cloud");
    name();
    steam->registerClickAction([files, name](View *) {
        Application::pushActivity(new Activity(bg3_steam_page(files, name)));
        return true;
    });
    list->addView(steam);

    auto *header = new Header();
    header->setTitle("Picture and speed");
    header->setSubtitle("The first choice of each is what runs best");
    header->setMarginTop(24);
    list->addView(header);

    for (int i = 0; i < bg3_option_count; i++) {
        const Option &o = bg3_options[i];
        std::vector<std::string> names;
        for (int c = 0; c < options_choices(&o); c++) names.push_back(described(o.choice[c]));
        auto *cell = new SelectorCell();
        cell->init(o.label, names, state->picked[i], [state, i, cell](int c) {
            if (c < 0 || c == state->picked[i]) return;
            const int before = state->picked[i];
            state->picked[i] = c;
            if (options_write(state->path.c_str(), state->picked)) { // the page shows what the game will get
                state->picked[i] = before;
                cell->setSelection(before, true);
                Application::notify("The choice couldn't be saved to the card");
            }
        });
        list->addView(cell);
    }

    auto *scroll = new ScrollingFrame();
    scroll->setContentView(list);
    auto *frame = new AppletFrame(scroll);
    frame->setTitle("bg3-nx2");
    return frame;
}
