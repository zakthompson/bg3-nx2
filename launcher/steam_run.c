// See steam_run.h.
#include "steam_run.h"
bool sync_run(SteamLine *s, const SyncPlace *at, int most, const bool *stop, void (*told)(void *, const char *, int, int), void *user, SyncDone *d) {
    SyncList here = {0}, then = {0};
    CloudList there = {0};
    SyncPlan p = {0};
    int all = 0, tries = 0, in_a_row = 0;
    *d = (SyncDone){.why = ""};
    if (!sync_read(at->state, &then)) sync_list_free(&then); // unreadable: as if never synced. At worst the player is asked more often
    if (!sync_scan(at->root, &then, &here)) d->why = "The saves on the card couldn't be read.";
    else if (!cloud_list(s, BG3_APP, &there)) d->why = "The list of saves didn't come from Steam.";
    else if (!sync_plan(&here, &there, &then, &p)) d->why = "Out of memory.";
    for (size_t i = 0; i < p.n; i++) all += p.s[i].what == SYNC_FETCH;
    if (most > 0 && all > most) all = most;
    bool ok = !*d->why, dirty = false;
    for (size_t i = 0; ok && i < p.n; i++) {
        const SyncStep *t = &p.s[i];
        SyncFile now;
        Bytes b = {0};
        switch (t->what) {
        case SYNC_SAME: d->same++, ok = sync_add(&then, t->name, t->here->sha, t->here->size, t->here->time), dirty = true; break;
        case SYNC_SEND: d->send++; break;
        case SYNC_ASK: d->ask++; break;
        case SYNC_LEAVE: d->leave++; break;
        case SYNC_FETCH:
            if (tries >= all || in_a_row >= 3 || (stop && steam_stopped(stop))) { d->later++; break; } // three in a row: the line is gone or the card is full
            told(user, t->name, ++tries, all);
            if (cloud_get(s, BG3_APP, t->there, &b) && sync_put(at->root, at->copies, t->there, &b, t->here, &now)) {
                d->fetched++, in_a_row = 0;
                ok = sync_add(&then, now.name, now.sha, now.size, now.time) && sync_write(at->state, &then); // after each one: the console may be switched off at any time
                dirty = false;
            } else if (stop && steam_stopped(stop)) d->later++;
            else d->failed++, in_a_row++;
            bytes_free(&b);
        }
    }
    if (ok && dirty) ok = sync_write(at->state, &then);
    if (!ok && !*d->why) d->why = "The card couldn't be written to.";
    if (d->failed) d->why = "Some saves couldn't be fetched.";
    sync_plan_free(&p), cloud_list_free(&there), sync_list_free(&here), sync_list_free(&then);
    return ok && !d->failed;
}
