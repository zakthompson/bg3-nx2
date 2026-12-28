// See steam_run.h.
#include "steam_run.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
static const CloudFile *in_cloud(const CloudList *l, const char *name) {
    for (size_t i = 0; i < l->n; i++) if (!strcmp(l->files[i].name, name)) return l->files[i].deleted ? NULL : &l->files[i];
    return NULL;
}
static bool as_seen(const CloudFile *a, const CloudFile *b) { return a && b ? !memcmp(a->sha, b->sha, 20) : !a && !b; }

static SyncClash clash_of(const SyncStep *t) {
    SyncClash c = {.here_size = t->here->size, .here_time = t->here->time, .there_size = t->there->size, .there_time = t->there->time};
    strcpy(c.name, t->name), memcpy(c.here, t->here->sha, 20), memcpy(c.there, t->there->sha, 20);
    return c;
}
static void choose(const SyncPlace *at, SyncStep *t) {
    for (int i = 0; i < at->choices; i++) {
        const SyncClash *c = &at->choice[i].of;
        if (!strcmp(c->name, t->name) && !memcmp(c->here, t->here->sha, 20) && !memcmp(c->there, t->there->sha, 20)) t->what = at->choice[i].send ? SYNC_SEND : SYNC_FETCH, t->chosen = true;
    }
}

typedef enum { SENT, CHANGED, FAILED } Sent;
// Sends one save if the cloud still is as it was when the plan was made, and looks whether it has arrived
static Sent send_one(SteamLine *s, const SyncPlace *at, const SyncStep *t) {
    CloudList l;
    Bytes b = {0};
    if (!cloud_list(s, BG3_APP, &l)) return FAILED;
    const bool still = as_seen(in_cloud(&l, t->name), t->there);
    cloud_list_free(&l);
    if (!still) return CHANGED;
    if (t->chosen) { // the cloud's version is given up, so it is kept here
        const bool kept = cloud_get(s, BG3_APP, t->there, &b) && sync_keep(at->copies, t->name, t->there->sha, &b);
        bytes_free(&b);
        if (!kept) return FAILED;
    }
    const bool ok = sync_load(at->root, t->here, &b) && cloud_put(s, BG3_APP, at->client, t->name, t->here->time ? t->here->time : (uint64_t)time(NULL), &b);
    bytes_free(&b);
    if (!ok || !cloud_list(s, BG3_APP, &l)) return FAILED;
    const CloudFile *now = in_cloud(&l, t->name);
    const bool there = now && now->size == t->here->size && !memcmp(now->sha, t->here->sha, 20);
    cloud_list_free(&l);
    return there ? SENT : FAILED;
}

// Deletes one save in the cloud if it still is what the plan was made for
static bool delete_one(SteamLine *s, const SyncPlace *at, const SyncStep *t) {
    CloudList l;
    if (sync_is_here(at->root, t->name) || !cloud_list(s, BG3_APP, &l)) return false;
    const bool still = as_seen(in_cloud(&l, t->name), t->there);
    cloud_list_free(&l);
    return still && cloud_delete(s, BG3_APP, at->client, t->name);
}

bool sync_run(SteamLine *s, const SyncPlace *at, int most, const bool *stop, SyncTold *told, void *user, SyncDone *d) {
    SyncList here = {0}, then = {0};
    CloudList there = {0};
    SyncPlan p = {0};
    *d = (SyncDone){.why = ""};
    told(user, SYNC_COMPARING, "", 0, 0);
    if (!sync_read(at->state, &then)) sync_list_free(&then); // unreadable: as if never synced. At worst the player is asked more often
    if (!sync_scan(at->root, &then, &here)) d->why = "The saves on the card couldn't be read.";
    else if (!cloud_list(s, BG3_APP, &there)) d->why = "The list of saves didn't come from Steam.";
    else if (!sync_plan(&here, &there, &then, &p)) d->why = "Out of memory.";
    bool ok = !*d->why, dirty = false;
    for (size_t i = 0; ok && i < p.n; i++) {
        SyncStep *t = &p.s[i];
        if (t->what == SYNC_ASK && !at->only_send) choose(at, t);
        if (t->what == SYNC_SAME) d->same++, dirty = true, ok = sync_add(&then, t->name, t->here->sha, t->here->size, t->here->time);
        else if (t->what == SYNC_ASK) { if (d->clashes < SYNC_CLASHES) d->clash[d->clashes++] = clash_of(t); d->ask++; }
        else if (t->what == SYNC_LEAVE && at->send && t->there && !t->here && sync_comes_and_goes(t->name) && sync_gone(at->gone, t->name)) t->what = SYNC_DELETE;
        else if (t->what == SYNC_LEAVE) d->leave++;
        else if (t->what == SYNC_SEND && !at->send) d->send++;
    }
    if (ok && dirty) ok = sync_write(at->state, &then);
    bool all = true;
    for (size_t i = 0; ok && i < p.n; i++) { // first, as it makes room. One that fails is no loss: it is tried again with the next sync
        if (p.s[i].what != SYNC_DELETE) continue;
        if (!steam_stopped(stop) && delete_one(s, at, &p.s[i])) d->deleted++;
        else d->leave++, all = false;
    }
    if (ok && all && at->send && !at->only_send && at->gone && !steam_stopped(stop)) remove(at->gone); // nothing in it is needed any more; not while the game may add to it
    uint64_t files = UINT64_MAX, bytes = UINT64_MAX; // room in the cloud
    bool asked = false;
    int moved = 0, in_a_row = 0; // three failures in a row: the line is gone or the card is full
    for (int fetch = 0; ok && fetch < 2; fetch++) {
        const SyncWhat what = fetch ? SYNC_FETCH : SYNC_SEND;
        int of = 0, n = 0;
        for (size_t i = 0; i < p.n; i++) of += p.s[i].what == what;
        if (most > 0 && of > most - moved) of = most - moved;
        if (fetch ? at->only_send : !at->send) continue;
        for (size_t i = 0; ok && i < p.n; i++) {
            const SyncStep *t = &p.s[i];
            if (t->what != what) continue;
            if (n >= of || in_a_row >= 3 || steam_stopped(stop)) { d->later++; continue; }
            const uint64_t old = !fetch && t->there ? t->there->size : 0, more = !fetch && t->here->size > old ? t->here->size - old : 0;
            if (!fetch && !asked) asked = true, cloud_room(s, BG3_APP, &files, &bytes); // if Steam doesn't say, it is tried
            if (!fetch && (more > bytes || (!t->there && !files))) { d->full++; continue; }
            told(user, fetch ? SYNC_FETCHING : SYNC_SENDING, t->name, ++n, of);
            moved++;
            SyncFile now;
            bool good;
            if (fetch) {
                Bytes b = {0};
                good = cloud_get(s, BG3_APP, t->there, &b) && sync_put(at->root, at->copies, t->there, &b, t->here, &now);
                bytes_free(&b);
            } else {
                const Sent r = send_one(s, at, t);
                if (r == CHANGED) { d->ask++, in_a_row = 0; continue; } // the next sync looks at it anew
                good = r == SENT;
                if (good) now = *t->here, bytes -= bytes == UINT64_MAX ? 0 : more, files -= files == UINT64_MAX || t->there ? 0 : 1;
            }
            if (good) {
                if (fetch) d->fetched++; else d->sent++;
                in_a_row = 0;
                ok = sync_add(&then, now.name, now.sha, now.size, now.time) && sync_write(at->state, &then); // after each one: the console may be switched off at any time
            } else if (steam_stopped(stop)) d->later++;
            else d->failed++, in_a_row++;
        }
    }
    if (!ok && !*d->why) d->why = "The card couldn't be written to.";
    if (d->failed) d->why = "Some saves didn't get through.";
    sync_plan_free(&p), cloud_list_free(&there), sync_list_free(&here), sync_list_free(&then);
    return ok && !d->failed;
}
