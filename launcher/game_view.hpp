// The game itself, for the launcher's page: is it on the card, and is it prepared? Downloads it from Steam if the player wants that. Preparing
// it means to translate its code, and to write its large textures again without their finest level (small_textures.h).
#pragma once
#include <borealis.hpp>
#include <functional>
#include <string>
#include <thread>
extern "C" {
#include "../platform/os/small_textures.h"
#include "game_files.h"
#include "game_load.h"
#include "language.h"
}
struct GamePlace {
    std::string game, bin, image, log; // the folder with bin and Data; the one with the program files; the translation; notes
    std::string key, state;            // the sign-in to Steam; what remembers how far a download is
};
class Game { // for the interface's thread
  public:
    explicit Game(const GamePlace &p) : at(p) { look(); }
    ~Game();
    bool look();              // again; true: all the files are there
    bool prepared() const { return fits && !textures_missing(); }
    bool working() const { return state == TRANSLATING; }
    bool loading() const { return state == LOADING; }
    bool signed_in() const;
    void prepare(bool then_done); // begins; `changed` tells about every step. then_done: `done` at the end, if it can be played
    void load();              // begins or goes on, and prepares the game after it
    int language() const { return seen.language; } // of language.h; -1: the game isn't there yet
    bool can_speak(int l) const { return language_there(at.game.c_str(), l) || signed_in(); }
    void speak(int l, std::function<void(const char *)> then); // changes the language of the game's texts, and downloads it first if it isn't on the card. then: nullptr, or why it stays as it was
    bool has_game() const { return !seen.missing && !seen.wrong; } // maybe without the files of its language
    void stop();              // the download; what has come stays
    std::string text() const; // a few words for the page
    std::string help() const; // what to do when files are missing
    std::function<void()> changed, done;

  private:
    enum { IDLE, TRANSLATING, LOADING, DONE, FAILED };
    void begin(int what, const char *why, std::function<bool()> work, std::function<void(bool)> after);
    bool load_all();
    bool load_parts(bool rest, int language, const LoadDepot *depot, const LoadDepot *speech, char hosts[][128], int servers, const char **why);
    bool textures_missing() const; // and there is room for them; the game also runs without them
    std::string small() const { return at.game + "/Data/TexturesSmall.pak"; }
    void note(const char *text) const;
    void tell(const char *why) { __atomic_store_n(&trouble, why, __ATOMIC_RELEASE); }
    GamePlace at;
    GameLook seen;
    bool complete = false, fits = false;
    int state = IDLE, ended = 0; // ended: the worker's, __atomic; 1: all is well, 2: not
    bool stopping = false;       // __atomic, see steam_net.h
    const char *trouble = nullptr; // __atomic: why the download waits
    LoadProgress progress{};     // __atomic
    uint64_t came_before = 0;    // for the speed, about every 5 seconds
    double speed = 0;
    int ticks = 0;
    int chosen = -1;     // the language to change to with this download; -1: none
    int large_said = 0; // in the log, once
    SmallTextures textures{}; // __atomic
    int small_stop = 0;       // __atomic
    bool small_failed = false; // not again before the next start
    std::function<void(bool)> after;
    std::thread thread;
    brls::RepeatingTimer timer;
};
