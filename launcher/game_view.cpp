// See game_view.hpp.
#include "game_view.hpp"
#include <chrono>
#include <cstring>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <vector>
extern "C" {
#include "steam_login.h"
#include "../runtime/src/translate.h"
#include "translate_host.h"
}

bool Game::look() {
    complete = game_look(at.game.c_str(), &seen);
    fits = bg3_translation_fits(at.image.c_str());
    if (seen.joined) note((std::to_string(seen.joined) + " large files came in parts and are joined").c_str());
    return complete;
}
bool Game::signed_in() const {
    SteamKey k;
    const bool ok = steam_key_read(at.key.c_str(), &k);
    steam_key_wipe(&k);
    return ok;
}
void Game::note(const char *text) const {
    if (FILE *f = fopen(at.log.c_str(), "a")) fprintf(f, "[game] %s\n", text), fclose(f);
}
void Game::begin(int what, const char *why, std::function<bool()> work, std::function<void(bool)> then) {
    if (thread.joinable()) thread.join();
    state = what, ended = 0, after = std::move(then);
    brls::Application::getPlatform()->disableScreenDimming(true, why, "bg3-nx2");
    thread = std::thread([this, work = std::move(work)] { __atomic_store_n(&ended, work() ? 1 : 2, __ATOMIC_RELEASE); });
    timer.setCallback([this] {
        const int e = __atomic_load_n(&ended, __ATOMIC_ACQUIRE);
        if (!e) {
            const int large = __atomic_load_n(&progress.large, __ATOMIC_ACQUIRE);
            if (state == LOADING && large != large_said && (large_said = large)) note(large == 2 ? "the card refuses files over 4 GB (FAT32): they are written in parts" : "the card takes files over 4 GB");
            if (state == LOADING && ++ticks % 25 == 0) {
                const uint64_t came = __atomic_load_n(&progress.done, __ATOMIC_RELAXED);
                const double now = came > came_before && came_before ? (double)(came - came_before) / 5 : 0;
                speed = speed > 0 && now > 0 ? speed * 0.8 + now * 0.2 : now, came_before = came;
            }
            if (changed) changed();
            return;
        }
        timer.stop();
        thread.join();
        brls::Application::getPlatform()->disableScreenDimming(false, "", "bg3-nx2");
        state = e == 1 ? DONE : FAILED;
        look();
        const auto next = std::move(after);
        after = nullptr;
        next(e == 1);
        if (changed) changed();
    });
    timer.start(200);
    if (changed) changed();
}
bool Game::textures_missing() const {
    struct stat is;
    struct statvfs fs;
    if (small_failed || !stat(small().c_str(), &is)) return false;
    return !statvfs(at.game.c_str(), &fs) && (uint64_t)fs.f_bavail * fs.f_frsize > 5ull << 30; // they take 3.3 GiB, and saves need room, too
}
void Game::prepare(bool then_done) {
    if (state == TRANSLATING || state == LOADING) return;
    translate_log(at.log.c_str());
    textures = {};
    begin(TRANSLATING, "the game is being prepared", [this] {
        if (!fits && bg3_translate(at.bin.c_str(), at.image.c_str(), 5)) return false; // the sixth core is for the page
        if (__atomic_load_n(&small_stop, __ATOMIC_RELAXED)) return true;
        if (!textures_missing()) {
            struct stat is;
            if (stat(small().c_str(), &is)) note("no room for the small textures: fine textures will take longer to appear");
            return true;
        }
        small_failed = !small_textures_make((at.game + "/Data").c_str(), small().c_str(), 3, &textures, &small_stop); // the card isn't faster with more (log 425)
        note(small_failed ? "the small textures couldn't be made" : "the small textures are made");
        return true;
    },
          [this, then_done](bool ok) { if (ok && fits && then_done && done) done(); });
}
void Game::load() {
    if (state == TRANSLATING || state == LOADING) return;
    stopping = false, trouble = nullptr, progress = {}, came_before = 0, speed = 0, ticks = 0, chosen = -1;
    begin(LOADING, "the game is being downloaded", [this] { return load_all(); }, [this](bool ok) {
        if (ok && complete) prepare(false); // the player may have gone away meanwhile: nothing starts by itself
        else if (!steam_stopped(&stopping)) state = FAILED;
        else state = IDLE;
    });
}
void Game::speak(int l, std::function<void(const char *)> then) {
    if (state == TRANSLATING || state == LOADING) return then("");
    if (language_there(at.game.c_str(), l)) {
        const bool ok = language_set(at.game.c_str(), l);
        note(ok ? (std::string("the game's language is ") + bg3_languages[l].name).c_str() : "the game's language couldn't be changed");
        look();
        if (changed) changed();
        return then(ok ? nullptr : "The card can't be written to, or it is full");
    }
    stopping = false, trouble = nullptr, progress = {}, came_before = 0, speed = 0, ticks = 0, chosen = l;
    begin(LOADING, "the game's language is being downloaded", [this] { return load_all(); }, [this, l, then](bool ok) {
        const char *why = __atomic_load_n(&trouble, __ATOMIC_ACQUIRE);
        if (!ok) state = IDLE; // the game itself is as it was
        note(ok ? (std::string("the game's language is ") + bg3_languages[l].name).c_str() : "the game's language stays as it was");
        then(ok ? nullptr : why ? why : "");
    });
}
void Game::stop() { steam_stop(&stopping); }
// The worker's. A lost connection isn't the end: after a while it goes on, also when the console has slept
bool Game::load_all() {
    GameLook l;
    game_look(at.game.c_str(), &l);
    const bool rest = l.missing || l.wrong;
    const int language = chosen >= 0 ? chosen : l.language;
    const bool speech = language > 0 && !language_there(at.game.c_str(), language);
    // The console has 12 sessions for the network (main_switch2.cpp); 12 connections were as fast as 24 (22 MB/s over Wi-Fi), and those broke off
    while (!steam_stopped(&stopping)) {
        SteamKey k;
        char error[200] = "";
        const char *why = "Steam can't be reached";
        bool again = true;
        LoadDepot depot[2] = {}, own = {};
        char hosts[8][128];
        int servers = 0;
        if (!steam_key_read(at.key.c_str(), &k)) return tell("Sign in to Steam first"), false;
        if (SteamLine *line = steam_open(&stopping, error, sizeof error)) {
            const int r = steam_logon(line, k.account, k.steamid, k.token);
            bool got = r == 1;
            if (got && rest) got = game_load_ask(line, depot, hosts, 8, &servers, &why);
            else if (got && (servers = depot_servers(line, hosts, 8)) < 1) got = false, why = "Steam names no servers for the download";
            if (got && speech) got = game_load_ask_one(line, bg3_languages[language].depot, bg3_languages[language].manifest, &own, hosts, servers, &why);
            if (r == 1 && !got) servers = 0, note(why), game_load_forget(depot), depot_list_free(&own.list);
            else if (r != 1) note(steam_error(line));
            steam_close(line);
        } else note(error);
        steam_key_wipe(&k);
        if (servers) {
            tell(nullptr);
            const bool ok = load_parts(rest, speech ? language : 0, depot, &own, hosts, servers, &why);
            game_load_forget(depot), depot_list_free(&own.list);
            if (ok && chosen >= 0 && !language_set(at.game.c_str(), chosen)) return tell("The card can't be written to, or it is full"), false;
            if (ok) return true;
            if (why) note(why);
            again = why && strstr(why, "connection"); // everything else needs the player
        }
        if (steam_stopped(&stopping)) break;
        tell(why);
        if (!again) return false;
        for (int i = 0; i < 150 && !steam_stopped(&stopping); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return false;
}
bool Game::load_parts(bool rest, int language, const LoadDepot *depot, const LoadDepot *speech, char hosts[][128], int servers, const char **why) {
    if (rest) { // language.lsx stays if it names a language: the one that comes with the game says English
        std::vector<GameFile> files(bg3_game_files, bg3_game_files + bg3_game_file_count);
        if (language_now(at.game.c_str()) >= 0) std::erase_if(files, [](const GameFile &f) { return !strcmp(f.path, LANGUAGE_FILE); });
        else remove((at.game + "/" LANGUAGE_FILE).c_str()); // none that the game could use, but maybe one of the right size
        const LoadPlace place = {at.game.c_str(), at.state.c_str(), files.data(), (int)files.size(), 10, false};
        if (!game_load_run(&place, depot, 2, hosts, servers, &stopping, &progress, why)) return false;
    }
    if (language <= 0) return true;
    const std::string state_too = at.state + ".language";
    const LoadPlace place = {at.game.c_str(), state_too.c_str(), bg3_languages[language].files, language_files(&bg3_languages[language]), 4, false};
    return game_load_run(&place, speech, 1, hosts, servers, &stopping, &progress, why);
}
Game::~Game() {
    timer.stop();
    if (!thread.joinable()) return;
    bg3_translate_stop(1), stop(), __atomic_store_n(&small_stop, 1, __ATOMIC_RELAXED);
    thread.join();
    bg3_translate_stop(0);
}
std::string Game::text() const {
    const char *why = __atomic_load_n(&trouble, __ATOMIC_ACQUIRE);
    if (state == TRANSLATING) { // about half a minute for the code and a minute for the textures
        const uint32_t all = __atomic_load_n(&textures.files, __ATOMIC_RELAXED), have = __atomic_load_n(&textures.done, __ATOMIC_RELAXED);
        const int percent = all ? 30 + (int)(have * 70ull / all) : bg3_translate_percent() * 30 / 100;
        return "Preparing the game, once: " + std::to_string(percent) + " %";
    }
    if (state == LOADING) {
        const uint64_t all = __atomic_load_n(&progress.all, __ATOMIC_RELAXED), have = __atomic_load_n(&progress.done, __ATOMIC_RELAXED);
        char s[120];
        if (steam_stopped(&stopping)) return "Stopping the download";
        if (why) return std::string(why) + ", trying again";
        if (!all) return "Asking Steam for the files";
        if (all < 1000000000) return snprintf(s, sizeof s, "Downloading: %.0f of %.0f MB", (double)have / 1e6, (double)all / 1e6), s; // a language: a few seconds
        const int n = snprintf(s, sizeof s, "Downloading: %.1f of %.1f GB", (double)have / 1e9, (double)all / 1e9);
        if (speed > 1e5) {
            const int minutes = (int)((double)(all - have) / speed / 60) + 1;
            if (minutes < 60) snprintf(s + n, sizeof s - (size_t)n, ", about %d min", minutes);
            else snprintf(s + n, sizeof s - (size_t)n, ", about %d h %02d min", minutes / 60, minutes % 60);
        }
        return s;
    }
    if (state == FAILED && !complete && why) return why;
    if (seen.no_language && has_game()) return std::string("The files for ") + bg3_languages[seen.language].name + " are missing";
    if (!complete) return seen.other_version ? "Another version of the game" : seen.there ? "The game isn't complete" : "The game isn't on the card yet";
    if (state == FAILED) return "Couldn't be prepared";
    return prepared() ? "Baldur's Gate 3" : "Prepares the game first, about a minute and a half";
}
std::string Game::help() const {
    if (seen.other_version) return "The game on the card is another version than the one this port is made for: 4.1.1.7854485 for Linux. The README says how to get that one.";
    if (!seen.there) return "Baldur's Gate 3 isn't on the card yet.\n\nThe launcher can download it if your Steam account owns it: 128 GB, and 165 GB of room on the card. Or copy the folders bin and Data of its Linux version into bg3-nx2/game, see the README.";
    if (seen.no_language && has_game()) return std::string("The game is set to ") + bg3_languages[seen.language].name + ", but that language's files aren't on the card or cut short. The launcher can download them, or choose another language on this page.";
    const int n = seen.missing + seen.wrong;
    char size[32];
    if (seen.bytes < 1000000000) snprintf(size, sizeof size, "%.0f MB", (double)seen.bytes / 1e6 + 0.5);
    else snprintf(size, sizeof size, "%.1f GB", (double)seen.bytes / 1e9);
    std::string s = std::to_string(n) + " of the game's " + std::to_string(bg3_game_file_count) + " files " + (n == 1 ? "is" : "are") + " missing or cut short (" + size + ")" + (n == 1 ? ": " : ", the first is ") + seen.first + ".";
    if (seen.too_large == n) s += "\n\nOnly files over 4 GB are affected. On a card formatted as FAT32 they have to be split when they come from a computer; the README says how. The launcher's own download does that by itself.";
    return s;
}
