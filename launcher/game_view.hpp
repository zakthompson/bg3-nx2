// The game itself, for the launcher's page: is it on the card, and is its code translated? Makes the translation when it is needed.
#pragma once
#include <borealis.hpp>
#include <functional>
#include <string>
#include <thread>
extern "C" {
#include "game_files.h"
}
struct GamePlace {
    std::string game, bin, image, log; // the folder with bin and Data; the one with the program files; the translation; notes
};
class Game {
  public:
    explicit Game(const GamePlace &p) : at(p) { look(); }
    ~Game();
    bool look();              // again; true: all the files are there
    bool translated() const { return fits; }
    bool working() const { return state == RUNNING; }
    void translate();         // begins; `changed` tells about every step, and `done` when it can be played
    std::string text() const; // a few words for the page
    std::string help() const; // what to do when files are missing
    std::function<void()> changed, done;

  private:
    enum { IDLE, RUNNING, DONE, FAILED };
    GamePlace at;
    GameLook seen;
    bool complete = false, fits = false;
    int state = IDLE, ended = IDLE; // ended: the worker's, __atomic
    std::thread thread;
    brls::RepeatingTimer timer;
};
