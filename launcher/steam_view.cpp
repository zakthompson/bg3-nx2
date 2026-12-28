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
#include <thread>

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

struct Shared { // the page's side is only touched on the interface's thread, and gone (nullptr) once the page is
    bool stop = false; // steam_stop, steam_stopped
    bool wanted = false; // "Sync now" was pressed; the same way
    SteamFiles files;
    QrCode *qr = nullptr;
    Label *text = nullptr;
    std::function<void()> changed; // someone has signed in or out
    std::function<void(bool)> ready; // "Sync now" can be pressed, or can't
};
using Ref = std::shared_ptr<Shared>;

void say(const Ref &s, std::string text, std::string code = "") {
    brls::sync([s, text, code] {
        if (!s->text) return;
        s->text->setText(text);
        s->qr->setCode(code);
    });
}
void nap(const Ref &s, SteamLine *line, float seconds) {
    for (int i = 0; i < (int)(seconds * 10) && !steam_stopped(&s->stop); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (i % 10 == 0 && !steam_idle(line)) return;
    }
}
void ready(const Ref &s, bool yes) {
    brls::sync([s, yes] { if (s->text) s->ready(yes); });
}
std::string count(int n, const char *one, const char *many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
// "Sync now", as often as it is pressed
void syncing(const Ref &s, SteamLine *line, const std::string &who) {
    const SyncPlace place = {s->files.saves.c_str(), s->files.copies.c_str(), s->files.synced.c_str()};
    while (!steam_stopped(&s->stop)) {
        ready(s, true);
        while (!__atomic_exchange_n(&s->wanted, false, __ATOMIC_ACQ_REL)) {
            nap(s, line, 1);
            if (steam_stopped(&s->stop)) return;
            if (!steam_idle(line)) return ready(s, false), say(s, "Signed in as " + who + ", but the connection to Steam has ended. Go back and open this page again.");
        }
        ready(s, false);
        say(s, "Comparing the saves...");
        SyncDone d;
        const bool ok = sync_run(line, &place, 0, &s->stop, [](void *user, const char *name, int at, int of) {
            std::string save = name;
            if (const size_t end = save.rfind('/'); end != std::string::npos) save = save.substr(0, end), save = save.substr(save.rfind('/') + 1); // the folder tells more than the file
            say(*(const Ref *)user, "Fetching " + std::to_string(at) + " of " + std::to_string(of) + ", the newest first\n" + save + "\nGoing back stops it; what is here by then stays.");
        }, (void *)&s, &d);
        std::string t = ok ? "Done. " : std::string(d.why) + "\n";
        t += count(d.fetched, "save", "saves") + " fetched, " + std::to_string(d.same) + " already the same.";
        if (d.failed) t += "\n" + count(d.failed + d.later, "is", "are") + " still missing. Sync again to go on.";
        if (d.ask) t += "\n" + count(d.ask, "save has", "saves have") + " changed both here and in the cloud. Nothing was done with them; choosing isn't built yet.";
        if (d.send) t += "\n" + count(d.send, "save is", "saves are") + " only here or newer here. Sending to the cloud isn't built yet.";
        say(s, t);
    }
}
// Everything that waits for Steam, on a thread of its own
void work(Ref s) {
    char error[200] = "";
    SteamKey key;
    const bool known = steam_key_read(s->files.key.c_str(), &key);
    say(s, "Connecting to Steam...");
    SteamLine *line = steam_open(&s->stop, error, sizeof error);
    if (!line) return say(s, error);
    int state = known ? 1 : 0;
    for (int codes = 0; !state && codes < 20 && !steam_stopped(&s->stop); codes++) { // a code lasts a while, then Steam wants a new one
        SteamSignIn in;
        if (!steam_signin_begin(line, &in)) { state = -1; break; }
        do {
            say(s, "Scan this with the Steam app on your phone and confirm there.", in.url);
            nap(s, line, in.every);
            state = steam_signin_poll(line, &in, &key);
        } while (!state && !steam_stopped(&s->stop));
        if (state == -1 && !*steam_error(line)) state = 0; // the line is well, so it was the code
    }
    if (state == 1) {
        if (!known && !steam_key_write(s->files.key.c_str(), &key)) say(s, "The sign-in couldn't be saved to the card.");
        else {
            const std::string who = key.account;
            if (!known) brls::sync([s] { if (s->text) s->changed(); });
            say(s, "Signed in as " + who + ". Looking into the cloud...");
            const int result = steam_logon(line, key.account, key.steamid, key.token);
            CloudList list;
            if (result != 1) say(s, std::string(steam_error(line)) + ". Sign out and in again if this stays.");
            else if (!cloud_list(line, BG3_APP, &list)) say(s, "Signed in as " + who + ", but the list of saves didn't come.");
            else {
                int saves = 0;
                for (size_t i = 0; i < list.n; i++) saves += !list.files[i].deleted && std::string(list.files[i].name).ends_with(".lsv");
                say(s, "Signed in as " + who + ".\n" + std::to_string(saves) + " saves in the Steam cloud. \"Sync now\" fetches what is new there. Nothing in the cloud is changed.");
                cloud_list_free(&list);
                steam_key_wipe(&key);
                syncing(s, line, who);
            }
        }
    } else if (!steam_stopped(&s->stop)) say(s, *steam_error(line) ? steam_error(line) : "Steam gave no code to sign in with.");
    steam_key_wipe(&key);
    steam_close(line);
}

class SteamBox : public Box {
  public:
    SteamBox(const SteamFiles &files, std::function<void()> changed) : Box(Axis::COLUMN) {
        setJustifyContent(JustifyContent::CENTER);
        setAlignItems(AlignItems::CENTER);
        setFocusable(true); // so that the buttons below reach this page
        setHideHighlight(true);
        shared->files = files;
        shared->qr = new QrCode();
        shared->qr->setDimensions(380, 380);
        addView(shared->qr);
        shared->text = new Label();
        shared->text->setHorizontalAlign(HorizontalAlign::CENTER);
        shared->text->setMarginTop(20);
        shared->text->setWidth(1000);
        addView(shared->text);
        registerAction("Sync now", BUTTON_A, [this](View *) {
            __atomic_store_n(&shared->wanted, true, __ATOMIC_RELEASE);
            setActionAvailable(BUTTON_A, false);
            return true;
        });
        setActionAvailable(BUTTON_A, false);
        shared->ready = [this](bool yes) {
            setActionAvailable(BUTTON_A, yes);
            Application::getGlobalHintsUpdateEvent()->fire();
        };
        registerAction("Sign out", BUTTON_X, [this](View *) {
            if (bg3_steam_account(shared->files.key).empty()) return true;
            halt();
            const bool gone = steam_key_forget(shared->files.key.c_str());
            shared->ready(false);
            shared->qr->setCode("");
            shared->text->setText(gone ? "Signed out. The device can also be taken off the list in Steam's settings, under security." : "The sign-in couldn't be deleted from the card.");
            shared->changed();
            return true;
        });
        setActionAvailable(BUTTON_X, !bg3_steam_account(files.key).empty());
        shared->changed = [this, changed] {
            setActionAvailable(BUTTON_X, !bg3_steam_account(shared->files.key).empty());
            changed();
        };
        thread = std::thread(work, shared);
    }
    ~SteamBox() override {
        halt();
        shared->text = nullptr, shared->qr = nullptr, shared->changed = nullptr, shared->ready = nullptr; // what the thread still had to say finds nobody
    }

  private:
    void halt() {
        steam_stop(&shared->stop);
        if (thread.joinable()) thread.join(); // about half a second at most, except while a name is being looked up
    }
    Ref shared = std::make_shared<Shared>();
    std::thread thread;
};
}

std::string bg3_steam_account(const std::string &path) {
    SteamKey key;
    std::string who = steam_key_read(path.c_str(), &key) ? key.account : "";
    steam_key_wipe(&key);
    return who;
}
View *bg3_steam_page(const SteamFiles &files, std::function<void()> changed) {
    auto *frame = new AppletFrame(new SteamBox(files, changed));
    frame->setTitle("Steam cloud");
    return frame;
}
