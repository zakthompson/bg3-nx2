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

View *bg3_launcher_page(const std::string &settings, const std::shared_ptr<Steam> &cloud, std::function<void()> play) {
    auto state = std::make_shared<State>();
    state->path = settings;
    options_read(settings.c_str(), state->picked);

    auto *list = new Box(Axis::COLUMN);
    list->setPadding(30, 60, 30, 60);

    auto *start = new DetailCell();
    start->setText("Play");
    start->setDetailText("Baldur's Gate 3");
    // While saves are on their way, the player decides: the newest might be the one still missing
    auto waiting = std::make_shared<bool>(false);
    start->registerClickAction([play, cloud, waiting](View *) {
        if (!bg3_steam_busy(cloud)) { play(); return true; }
        auto *ask = new Dialog("Your saves are still being synced with the Steam cloud.");
        ask->addButton("Play now", play);
        ask->addButton("Play when done", [play, cloud, waiting] {
            if (!bg3_steam_busy(cloud) && !bg3_steam_missing(cloud)) return play();
            *waiting = true;
        });
        ask->open();
        return true;
    });
    list->addView(start);

    auto *steam = new DetailCell();
    steam->setText("Steam cloud");
    steam->setDetailText(bg3_steam_status(cloud));
    bg3_steam_first_page(cloud, [steam, start, cloud, waiting, play] {
        steam->setDetailText(bg3_steam_status(cloud));
        if (*waiting && !bg3_steam_busy(cloud) && !bg3_steam_missing(cloud)) return play();
        if (*waiting && !bg3_steam_busy(cloud)) {
            *waiting = false;
            auto *ask = new Dialog("Not all saves could be synced: " + bg3_steam_status(cloud) + ".");
            ask->addButton("Play anyway", play);
            ask->addButton("Keep trying", [waiting] { *waiting = true; });
            ask->open();
        }
        start->setDetailText(*waiting ? "Starts when the saves are synced" : "Baldur's Gate 3");
    });
    steam->registerClickAction([cloud](View *) {
        Application::pushActivity(new Activity(bg3_steam_page(cloud)));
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
