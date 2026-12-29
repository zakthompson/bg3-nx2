// The game itself, for the launcher's page: is it on the card, and is its code translated? Downloads it from Steam if the player wants
// that, and makes the translation when it is needed.
#pragma once
#include <borealis.hpp>
#include <functional>
#include <string>
#include <thread>
extern "C" {
#include "game_files.h"
#include "game_load.h"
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
    bool translated() const { return fits; }
    bool working() const { return state == TRANSLATING; }
    bool loading() const { return state == LOADING; }
    bool signed_in() const;
    void translate(bool then_done); // begins; `changed` tells about every step. then_done: `done` at the end, if it can be played
    void load();              // begins or goes on, and translates after it
    void stop();              // the download; what has come stays
    std::string text() const; // a few words for the page
    std::string help() const; // what to do when files are missing
    std::function<void()> changed, done;

  private:
    enum { IDLE, TRANSLATING, LOADING, DONE, FAILED };
    void begin(int what, const char *why, std::function<bool()> work, std::function<void(bool)> after);
    bool load_all();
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
    std::function<void(bool)> after;
    std::thread thread;
    brls::RepeatingTimer timer;
};
