// See steam_view.hpp.
#include "steam_view.hpp"
extern "C" {
#include "qrcodegen/qrcodegen.h"
#include "steam_cloud.h"
#include "steam_login.h"
#include "steam_run.h"
}
#include <chrono>
#include <cstring>
#include <ctime>
#include <mutex>
#include <thread>
#include <vector>

using namespace brls;

namespace {
class QrCode : public Box {
  public:
    // "" takes the code away
    void setCode(const std::string &text) {
        uint8_t scratch[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
        size = !text.empty() && qrcodegen_encodeText(text.c_str(), scratch, code, qrcodegen_Ecc_MEDIUM, 1, 10, qrcodegen_Mask_AUTO, true) ? qrcodegen_getSize(code) : 0;
        invalidate();
    }
    void draw(NVGcontext *vg, float x, float y, float w, float h, Style style, FrameContext *ctx) override {
        if (!size) return;
        const float one = (float)(int)(std::min(w, h) / (float)(size + 8)); // whole pixels, and the white edge of four that readers need
        const float all = one * (float)(size + 8), left = x + (w - all) / 2, top = y + (h - all) / 2;
        nvgSave(vg);
        nvgShapeAntiAlias(vg, false); // softened edges leave light lines between the rows
        nvgBeginPath(vg);
        nvgRect(vg, left, top, all, all);
        nvgFillColor(vg, nvgRGB(255, 255, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        for (int r = 0; r < size; r++)
            for (int c = 0; c < size; c++) {
                int n = 0; // neighbours in one piece, so no light line shows between them
                while (c + n < size && qrcodegen_getModule(code, c + n, r)) n++;
                if (n) nvgRect(vg, left + one * (float)(c + 4), top + one * (float)(r + 4), one * (float)n, one), c += n;
            }
        nvgFillColor(vg, nvgRGB(0, 0, 0));
        nvgFill(vg);
        nvgRestore(vg);
    }

  private:
    uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
    int size = 0;
};

std::string count(int n, const char *one, const char *many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
struct Shown { // what the worker has to say; the interface's thread gets whole copies of it
    std::string status, text, code; // for the first page; for the page behind it; for the QR code
    std::vector<SyncClash> clashes; // saves for which the player has to choose
    bool busy = false, known = false, missing = false; // known: somebody is signed in; missing: the last sync didn't get everything through
};
// "Astarion-328126211158__QuickSave_10/QuickSave_10.lsv" is "QuickSave_10" of "Astarion"
std::string save_name(const std::string &path) {
    const size_t end = path.rfind('/'), from = end == std::string::npos ? end : path.rfind('/', end - 1);
    const std::string folder = end == std::string::npos ? path : path.substr(from == std::string::npos ? 0 : from + 1, end - (from == std::string::npos ? 0 : from + 1));
    const size_t two = folder.find("__"), dash = folder.rfind('-', two);
    return two == std::string::npos || dash == std::string::npos ? folder : folder.substr(0, dash) + ", " + folder.substr(two + 2);
}
std::string date(uint64_t when) {
    const time_t t = (time_t)when;
    char s[64] = "at an unknown time";
    if (const tm *l = when ? localtime(&t) : nullptr) strftime(s, sizeof s, "%e %b %Y, %H:%M", l);
    return s;
}
bool flag(const bool *b) { return __atomic_load_n(b, __ATOMIC_ACQUIRE); }
void set(bool *b, bool v) { __atomic_store_n(b, v, __ATOMIC_RELEASE); }
}

class Steam : public std::enable_shared_from_this<Steam> {
  public:
    explicit Steam(const SteamFiles &f) : files(f) {
        SteamKey key;
        shown.known = steam_key_read(files.key.c_str(), &key);
        shown.status = shown.known ? key.account : "Sign in";
        steam_key_wipe(&key);
        shown.busy = want_sync = shown.known;
    }
    void start() { thread = std::thread([this] { work(); }); }
    void end() {
        set(&quit, true), steam_stop(&stop);
        if (thread.joinable()) thread.join();
        changed = nullptr, page_changed = nullptr;
    }
    // Only for the interface's thread
    Shown shown;
    std::function<void()> changed, page_changed;
    bool awake = false;
    void sync() { shown.busy = true, set(&want_sync, true); }
    void choose(const SyncClash &c, bool send) { // for the next sync. An old choice does no harm, as it is for two certain versions
        const std::lock_guard<std::mutex> l(lock);
        choices.push_back({c, send});
    }
    void code(bool wanted) { // the QR code is only asked for while its page is open
        set(&want_code, wanted);
        if (!wanted && !shown.known) steam_stop(&stop);
    }
    void sign_out() { set(&want_out, true), steam_stop(&stop); }

  private:
    SteamFiles files;
    std::thread thread;
    std::mutex lock;
    std::vector<SyncChoice> choices; // under the lock
    bool quit = false, stop = false, want_sync = false, want_code = false, want_out = false; // __atomic, see steam_net.h
    // Only for the worker
    SteamLine *line = nullptr;
    Shown now;

    void show() {
        brls::sync([weak = weak_from_this(), copy = now] {
            const auto self = weak.lock();
            if (!self || flag(&self->quit)) return;
            if (copy.busy != self->awake) Application::getPlatform()->disableScreenDimming(self->awake = copy.busy, "saves are being synced", "bg3-nx2"); // asleep, the console has no network
            self->shown = copy;
            if (self->changed) self->changed();
            if (self->page_changed) self->page_changed();
        });
    }
    void say(const std::string &status, const std::string &text, bool busy, const std::string &code = "") {
        now.status = status, now.text = text, now.busy = busy, now.code = code;
        show();
    }
    // A few lines for when something goes wrong; never a token. Small, and begins anew when it isn't
    void note(const std::string &text) {
        if (files.log.empty()) return;
        FILE *f = fopen(files.log.c_str(), "a");
        if (f && ftell(f) > 100000) f = freopen(files.log.c_str(), "w", f);
        if (!f) return;
        const time_t t = time(nullptr);
        char when[32] = "";
        if (const tm *l = localtime(&t)) strftime(when, sizeof when, "%F %T", l);
        fprintf(f, "%s %s\n", when, text.c_str());
        fclose(f);
    }
    void drop() { steam_close(line), line = nullptr; }
    bool connect(std::string *why) {
        char error[200] = "";
        if (line && steam_idle(line)) return true;
        drop();
        line = steam_open(&stop, error, sizeof error);
        *why = error;
        return line != nullptr;
    }
    static void told(void *user, SyncStage stage, const char *name, int at, int of) {
        auto *self = (Steam *)user;
        if (stage == SYNC_COMPARING) return self->say("Comparing saves...", "Comparing the saves...", true);
        std::string save = name;
        if (const size_t end = save.rfind('/'); end != std::string::npos) save = save.substr(0, end), save = save.substr(save.rfind('/') + 1); // the folder tells more than the file
        const std::string where = std::to_string(at) + " of " + std::to_string(of), what = stage == SYNC_SENDING ? "Sending " : "Fetching ";
        self->say(what + where, what + where + (stage == SYNC_SENDING ? "\n" : ", the newest first\n") + save, true);
    }
    // One sync. false: the connection was missing or broke, so it is worth trying again
    bool sync_once() {
        SteamKey key;
        std::string why;
        if (!steam_key_read(files.key.c_str(), &key)) return true;
        const std::string who = key.account;
        const uint64_t client = key.client;
        now.known = true;
        say("Connecting...", "Connecting to Steam...", true);
        const bool fresh = !line || !steam_idle(line);
        bool ok = connect(&why);
        const int result = !ok ? -1 : fresh ? steam_logon(line, key.account, key.steamid, key.token) : 1;
        steam_key_wipe(&key);
        if (steam_stopped(&stop)) return true;
        if (result != 1) {
            const bool refused = result != -1;
            if (ok) why = steam_error(line);
            note("no connection: " + why);
            drop();
            now.missing = true;
            say(refused ? "Sign in again" : "Offline", refused ? why + ". Sign out and in again if this stays." : "Not connected: " + why + "\nThe game can be played all the same. It is tried again by itself.", false);
            return refused;
        }
        std::vector<SyncChoice> chosen;
        { const std::lock_guard<std::mutex> l(lock); chosen = choices; }
        const std::string gone = files.synced + ".gone"; // as the game names it: save_sender.c
        const SyncPlace place = {files.saves.c_str(), files.copies.c_str(), files.synced.c_str(), true, client, false, chosen.data(), (int)chosen.size(), gone.c_str()};
        SyncDone d;
        ok = sync_run(line, &place, 0, &stop, told, this, &d);
        if (steam_stopped(&stop)) return true;
        now.missing = !ok;
        now.clashes.assign(d.clash, d.clash + d.clashes);
        std::string t = "Signed in as " + who + ".\n" + (ok ? "" : std::string(d.why) + "\n");
        t += count(d.fetched, "save", "saves") + " fetched, " + std::to_string(d.sent) + " sent, " + std::to_string(d.same) + " already the same.";
        if (d.deleted) t += "\n" + count(d.deleted, "old quick save or autosave", "old quick saves and autosaves") + " that the game had deleted here went from the cloud, too.";
        if (d.failed) t += "\n" + count(d.failed + d.later, "is", "are") + " still missing. It is tried again by itself." + (*steam_error(line) ? "\n(" + std::string(steam_error(line)) + ")" : "");
        note("sync: " + std::to_string(d.fetched) + " fetched, " + std::to_string(d.sent) + " sent, " + std::to_string(d.deleted) + " deleted there, " + std::to_string(d.same) + " the same, " + std::to_string(d.ask) + " on both sides, " + std::to_string(d.failed) + " failed, " + std::to_string(d.later) + " not reached, " + std::to_string(d.full) + " without room; " + d.why + " " + steam_error(line));
        if (d.full) t += "\nThe Steam cloud is full for this game: " + count(d.full, "save stays", "saves stay") + " only on this console. Deleting old saves in the game on a PC makes room.";
        if (d.ask) t += "\n" + count(d.ask, "save has", "saves have") + " changed both here and in the cloud." + (d.clashes ? " Press Y to choose which to keep." : "");
        say(!ok ? "Not everything synced" : d.ask ? count(d.ask, "save", "saves") + " changed on both sides" : d.full ? "Cloud full" : "Up to date", t, false);
        return ok;
    }
    void sign_in() {
        std::string why;
        SteamKey key;
        now.known = false;
        say("Sign in", "Connecting to Steam...", false);
        if (!connect(&why)) return say("Sign in", why, false), rest(5);
        int state = 0;
        while (!state && !steam_stopped(&stop)) { // a code lasts a while, then Steam wants a new one
            SteamSignIn in;
            if (!steam_signin_begin(line, &in)) { state = -1; break; }
            do {
                say("Sign in", "Scan this with the Steam app on your phone and confirm there.\nYour saves are then synced with the Steam cloud.\nThis launcher isn't made by Valve; more in the README.", false, in.url);
                rest(in.every);
                if (steam_stopped(&stop)) return;
                state = steam_signin_poll(line, &in, &key);
            } while (!state);
            if (state == -1 && !*steam_error(line)) state = 0; // the line is well, so it was the code
        }
        if (state == 1) {
            if (steam_key_write(files.key.c_str(), &key)) set(&want_sync, true), now.known = true;
            else say("Sign in", "The sign-in couldn't be saved to the card.", false), rest(5);
        } else if (!steam_stopped(&stop)) say("Sign in", *steam_error(line) ? steam_error(line) : "Steam gave no code to sign in with.", false), rest(5);
        steam_key_wipe(&key);
        drop(); // a session of its own for the account
    }
    void rest(float seconds) {
        for (int i = 0; i < (int)(seconds * 10) && !steam_stopped(&stop); i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (line && i % 10 == 9 && !steam_idle(line)) return;
        }
    }
    static time_t seconds() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec; }
    void work() {
        time_t again = 0; // when to try once more, 0: no need
        for (;;) {
            set(&stop, false); // whoever sets it has said before what for, and that is looked at below
            if (flag(&quit)) break;
            if (__atomic_exchange_n(&want_out, false, __ATOMIC_ACQ_REL)) {
                drop();
                const bool gone = steam_key_forget(files.key.c_str());
                now.clashes.clear();
                now.known = !gone, again = 0, set(&want_sync, false);
                say("Sign in", gone ? "Signed out. The device can also be taken off the list in Steam's settings, under security." : "The sign-in couldn't be deleted from the card.", false);
                rest(4); // to be read, before the next code takes its place
            } else if (now.known || flag(&want_sync)) {
                if (__atomic_exchange_n(&want_sync, false, __ATOMIC_ACQ_REL) || (again && seconds() >= again)) again = sync_once() ? 0 : seconds() + 30;
                else rest(0.2f);
                if (line && !steam_idle(line)) drop();
            } else if (flag(&want_code)) sign_in();
            else rest(0.2f);
        }
        drop();
    }
};

namespace {
class SteamBox : public Box {
  public:
    explicit SteamBox(const std::shared_ptr<Steam> &s) : Box(Axis::COLUMN), steam(s) {
        setJustifyContent(JustifyContent::CENTER);
        setAlignItems(AlignItems::CENTER);
        setFocusable(true); // so that the buttons below reach this page
        setHideHighlight(true);
        qr->setDimensions(380, 380);
        addView(qr);
        text->setHorizontalAlign(HorizontalAlign::CENTER);
        text->setMarginTop(20);
        text->setWidth(1000);
        addView(text);
        registerAction("Sync now", BUTTON_A, [this](View *) {
            if (steam->shown.known && !steam->shown.busy) steam->sync(), update();
            return true;
        });
        registerAction("Choose", BUTTON_Y, [this](View *) {
            if (steam->shown.known && !steam->shown.busy && !steam->shown.clashes.empty()) ask(steam, steam->shown.clashes, 0, false);
            return true;
        });
        registerAction("Sign out", BUTTON_X, [this](View *) {
            if (steam->shown.known) steam->sign_out();
            return true;
        });
        steam->page_changed = [this] { update(); };
        steam->code(true);
        update();
    }
    ~SteamBox() override {
        steam->page_changed = nullptr;
        steam->code(false);
    }

  private:
    // One question after the other; the sync comes after the last one
    static void ask(const std::shared_ptr<Steam> &steam, const std::vector<SyncClash> &all, size_t at, bool chosen) {
        if (at >= all.size()) {
            if (chosen) steam->sync();
            if (steam->page_changed) steam->page_changed();
            return;
        }
        const SyncClash c = all[at];
        auto *d = new Dialog(save_name(c.name) + "\nhas changed on both sides.\nWhich one is to stay?\n\nThis console: " + date(c.here_time) + "\nSteam cloud: " + date(c.there_time) +
                             "\n\nThe other one is kept on the card.");
        d->addButton("This console's", [=] { steam->choose(c, true), ask(steam, all, at + 1, true); });
        d->addButton("The cloud's", [=] { steam->choose(c, false), ask(steam, all, at + 1, true); });
        d->addButton("Later", [=] { ask(steam, all, at + 1, chosen); });
        d->setCancelable(false);
        d->open();
    }
    void update() {
        const Shown &n = steam->shown;
        text->setText(n.text.empty() ? "Connecting to Steam..." : n.text);
        qr->setCode(n.code);
        setActionAvailable(BUTTON_A, n.known && !n.busy);
        setActionAvailable(BUTTON_X, n.known);
        setActionAvailable(BUTTON_Y, n.known && !n.busy && !n.clashes.empty());
        Application::getGlobalHintsUpdateEvent()->fire();
    }
    std::shared_ptr<Steam> steam;
    QrCode *qr = new QrCode();
    Label *text = new Label();
};
}

std::shared_ptr<Steam> bg3_steam_start(const SteamFiles &files) {
    auto s = std::make_shared<Steam>(files);
    s->start();
    return s;
}
void bg3_steam_end(const std::shared_ptr<Steam> &s) { s->end(); }
std::string bg3_steam_status(const std::shared_ptr<Steam> &s) { return s->shown.status; }
bool bg3_steam_busy(const std::shared_ptr<Steam> &s) { return s->shown.busy; }
bool bg3_steam_missing(const std::shared_ptr<Steam> &s) { return s->shown.missing; }
void bg3_steam_first_page(const std::shared_ptr<Steam> &s, std::function<void()> changed) { s->changed = std::move(changed); }
View *bg3_steam_page(const std::shared_ptr<Steam> &s) {
    auto *frame = new AppletFrame(new SteamBox(s));
    frame->setTitle("Steam cloud");
    return frame;
}
