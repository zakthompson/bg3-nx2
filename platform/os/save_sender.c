// See save_sender.h.
#include "save_sender.h"
#include "os.h"
#include "../../launcher/steam_login.h"
#include "../../launcher/steam_run.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#ifndef SENDER_SECOND // the test's are shorter
#define SENDER_SECOND 1000000000ull
#endif
enum { QUIET = 5, AGAIN = 60, FIRST = 60 }; // seconds: after the last save; after a failure; after the start, for what was made without a connection

static char g_key[256], g_root[512], g_copies[300], g_gone[300], g_state[256];
static uint64_t g_due;           // when to send, 0: nothing to send
static int g_state_of_it;        // 0: not started, 1: waits, 2: sends
static bool g_stop, g_finishing;
static uint64_t load(uint64_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static uint64_t in(int seconds) { return os_monotonic_ns() + (uint64_t)seconds * SENDER_SECOND; }

void save_sender_written(void) { __atomic_store_n(&g_due, in(QUIET), __ATOMIC_RELEASE); }
void save_sender_deleted(const char *path) {
    if (strncmp(path, g_root, strlen(g_root)) || !sync_gone_add(g_gone, path)) return;
    fprintf(stderr, "[cloud] the game has deleted %s\n", strrchr(path, '/') + 1);
    save_sender_written(); // sent along with the save it had to make room for
}
static void told(void *user, SyncStage stage, const char *name, int at, int of) {
    (void)user;
    if (stage == SYNC_SENDING) fprintf(stderr, "[cloud] sending %d of %d: %s\n", at, of, name);
}
static bool send_all(void) {
    SteamKey key;
    SyncDone d = {.why = ""};
    char error[200] = "";
    if (!steam_key_read(g_key, &key)) return true; // signed out: nothing more to do
    const uint64_t begin = os_monotonic_ns(), client = key.client;
    bool ok = os_network(1);
    SteamLine *line = ok ? steam_open(&g_stop, error, sizeof error) : NULL;
    ok = line && steam_logon(line, key.account, key.steamid, key.token) == 1;
    steam_key_wipe(&key);
    if (line && !ok) snprintf(error, sizeof error, "%s", steam_error(line));
    if (ok) ok = sync_run(line, &(SyncPlace){g_root, g_copies, g_state, true, client, .only_send = true, .gone = g_gone}, 0, &g_stop, told, NULL, &d) && !d.later;
    steam_close(line);
    os_network(0);
    fprintf(stderr, "[cloud] %s after %.1f s: %d sent, %d deleted there, %d failed, %d the same, %d changed on both sides, %d without room in the cloud %s%s\n", ok ? "done" : "not done", (double)(os_monotonic_ns() - begin) / 1e9, d.sent, d.deleted, d.failed, d.same, d.ask, d.full, error, d.why);
    return ok;
}
static void sender(void *unused) {
    (void)unused;
    os_thread_name("SaveSender");
    for (;;) {
        uint64_t due = load(&g_due);
        if (due && (os_monotonic_ns() >= due || __atomic_load_n(&g_finishing, __ATOMIC_ACQUIRE))) {
            __atomic_store_n(&g_state_of_it, 2, __ATOMIC_SEQ_CST);
            const bool ok = send_all();
            // a save made meanwhile has set its own time, which stays
            __atomic_compare_exchange_n(&g_due, &due, ok || __atomic_load_n(&g_finishing, __ATOMIC_ACQUIRE) ? 0 : in(AGAIN), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
            __atomic_store_n(&g_state_of_it, 1, __ATOMIC_SEQ_CST);
        }
        os_sleep_ns(SENDER_SECOND / 5);
    }
}
void save_sender_start(const char *key, const char *user, const char *state) {
    if (!key || !*key || access(key, F_OK)) return;
    snprintf(g_key, sizeof g_key, "%s", key), snprintf(g_state, sizeof g_state, "%s", state), snprintf(g_copies, sizeof g_copies, "%s.copies", state), snprintf(g_gone, sizeof g_gone, "%s.gone", state);
    snprintf(g_root, sizeof g_root, "%s/Larian Studios/Baldur's Gate 3/PlayerProfiles/Public", user);
    g_due = in(FIRST);
    if (!os_thread_start(sender, NULL, 256 << 10)) g_state_of_it = 1, fprintf(stderr, "[cloud] saves go to the Steam cloud\n");
}
void save_sender_finish(int seconds) {
    if (!__atomic_load_n(&g_state_of_it, __ATOMIC_SEQ_CST)) return;
    __atomic_store_n(&g_finishing, true, __ATOMIC_SEQ_CST);
    const uint64_t end = in(seconds);
    while ((load(&g_due) || __atomic_load_n(&g_state_of_it, __ATOMIC_SEQ_CST) == 2) && os_monotonic_ns() < end) os_sleep_ns(SENDER_SECOND / 20);
    if (__atomic_load_n(&g_state_of_it, __ATOMIC_SEQ_CST) != 2) return;
    fprintf(stderr, "[cloud] not finished in time: the launcher goes on with it\n");
    steam_stop(&g_stop);
    for (const uint64_t last = in(6); __atomic_load_n(&g_state_of_it, __ATOMIC_SEQ_CST) == 2 && os_monotonic_ns() < last;) os_sleep_ns(SENDER_SECOND / 20); // so that Steam hears of it
}
