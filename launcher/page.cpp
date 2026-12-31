// See page.hpp.
#include "page.hpp"
#include "steam_view.hpp"
extern "C" {
#include "options.h"
#include "../platform/os/version.h"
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

View *bg3_launcher_page(const std::string &settings, const std::shared_ptr<Steam> &cloud, const std::shared_ptr<Game> &game, std::function<void()> play) {
    auto state = std::make_shared<State>();
    state->path = settings;
    options_read(settings.c_str(), state->picked);

    auto *list = new Box(Axis::COLUMN);
    list->setPadding(30, 60, 30, 60);

    auto *start = new DetailCell();
    start->setText("Play");
    start->setDetailText(game->text());
    // While saves are on their way, the player decides: the newest might be the one still missing
    auto waiting = std::make_shared<bool>(false);
    const auto go = [play, cloud, waiting] {
        if (!bg3_steam_busy(cloud) && !*waiting) return play();
        auto *ask = new Dialog(bg3_steam_busy(cloud) ? "Your saves are still being synced with the Steam cloud." : "Some saves aren't synced yet. It is tried again by itself.");
        ask->addButton("Play now", play);
        ask->addButton("Play when done", [play, cloud, waiting] {
            if (!bg3_steam_busy(cloud) && !bg3_steam_missing(cloud)) return play();
            *waiting = true;
        });
        ask->open();
    };
    start->registerClickAction([go, game](View *) {
        if (game->working()) return true;
        if (game->loading()) {
            auto *ask = new Dialog("The game is being downloaded. If you stop it, what has come stays, and it goes on from there later.");
            ask->addButton("Go on", [] {});
            ask->addButton("Stop", [game] { game->stop(); });
            ask->open();
        } else if (!game->look()) {
            auto *help = new Dialog(game->help());
            help->addButton("Close", [] {});
            help->addButton("Download from Steam", [game] {
                if (game->signed_in()) return game->load();
                auto *first = new Dialog("Sign in to Steam first: choose \"Steam cloud\" on this page.");
                first->addButton("OK", [] {});
                first->open();
            });
            help->open();
        } else if (!game->prepared()) game->prepare(true);
        else go();
        return true;
    });
    const auto detail = [start, game, waiting] { start->setDetailText(*waiting ? "Starts when the saves are synced" : game->text()); };
    game->changed = detail;
    game->done = go;
    list->addView(start);

    auto *steam = new DetailCell();
    steam->setText("Steam cloud");
    steam->setDetailText(bg3_steam_status(cloud));
    bg3_steam_first_page(cloud, [steam, cloud, waiting, play, detail] {
        steam->setDetailText(bg3_steam_status(cloud));
        if (*waiting && !bg3_steam_busy(cloud) && !bg3_steam_missing(cloud)) return play();
        detail();
    });
    steam->registerClickAction([cloud](View *) {
        Application::pushActivity(new Activity(bg3_steam_page(cloud)));
        return true;
    });
    list->addView(steam);

    auto *header = new Header();
    header->setTitle("Settings");
    header->setSubtitle("The first choice of each is what we recommend");
    header->setMarginTop(24);
    list->addView(header);

    std::vector<std::string> languages;
    for (int l = 0; l < bg3_language_count; l++) languages.push_back(described({bg3_languages[l].name, nullptr, bg3_languages[l].own}));
    auto *speech = new SelectorCell();
    speech->init("Text language", languages, std::max(game->language(), 0), [](int) {}, [game, speech](int l) { // only after the list has closed: it would close a message instead of itself
        const int before = std::max(game->language(), 0);
        if (l < 0 || l == before) return;
        const char *no = game->working() || game->loading() ? "Please wait until the launcher is done with the game's files." :
                         !game->has_game() ? "Get the game first, then choose its language." :
                         !game->can_speak(l) ? "This language has to be downloaded. Sign in to Steam first: choose \"Steam cloud\" on this page." : nullptr;
        if (no) {
            speech->setSelection(before, true);
            auto *say = new Dialog(no);
            say->addButton("OK", [] {});
            return say->open();
        }
        game->speak(l, [game, speech](const char *why) {
            speech->setSelection(std::max(game->language(), 0), true);
            if (why) Application::notify(*why ? why : "The language stays as it was");
        });
    });
    list->addView(speech);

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
    frame->setTitle("bg3-nx2 " BG3_VERSION);
    return frame;
}
