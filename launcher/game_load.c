// See game_load.h.
#include "game_load.h"
#include "big_file.h"
#include "steam_cloud.h"
#include "../platform/os/os.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

bool game_load_ask_one(SteamLine *s, uint32_t depot, uint64_t manifest, LoadDepot *out, char hosts[][128], int servers, const char **why) {
    memset(out, 0, sizeof *out);
    if (!depot_key(s, BG3_APP, depot, out->key)) return *why = "Steam doesn't give the game to this account. Does it own Baldur's Gate 3?", false;
    for (int h = 0; h < servers; h++)
        if (depot_list(s, BG3_APP, depot, manifest, out->key, hosts[h], &out->list)) return true;
    return *why = "Steam doesn't give the list of the game's files", false;
}
bool game_load_ask(SteamLine *s, LoadDepot depot[2], char hosts[][128], int most, int *servers, const char **why) {
    static const struct { uint32_t depot; uint64_t manifest; } D[2] = {{2330359, 7214081855074270273}, {2378501, 2237837045496325922}}; // game_files.c
    memset(depot, 0, 2 * sizeof *depot);
    if ((*servers = depot_servers(s, hosts, most)) < 1) return *why = "Steam names no servers for the download", false;
    for (int i = 0; i < 2; i++) {
        if (game_load_ask_one(s, D[i].depot, D[i].manifest, &depot[i], hosts, *servers, why)) continue;
        game_load_forget(depot);
        return false;
    }
    return true;
}
void game_load_forget(LoadDepot depot[2]) {
    for (int i = 0; i < 2; i++) depot_list_free(&depot[i].list), memset(depot[i].key, 0, 32);
}

typedef struct { const DepotFile *file; const LoadDepot *from; size_t first; /* its first piece's number among all */ size_t left; int fd; uint64_t size; /* of the part, so far */ bool there; } Item;
typedef struct {
    const LoadPlace *at;
    Item *item;
    int items, next;    // next, piece: where the search for work goes on
    size_t piece, pieces, since; // since: pieces since the state was last written
    uint8_t *have;      // a bit for each piece
    int state;          // the state's file
    char (*hosts)[128];
    int servers, begun, ended; // begun: also each worker's number
    const bool *stop;
    LoadProgress *p;
    const char *why;    // the first failure ends it all
    bool split;         // the card is FAT32: large files in parts
    pthread_mutex_t lock; // for all of the above, and for writing: the card does one thing at a time anyway
} Load;
static uint64_t g_wait = 100000000; // the test has less time
static uint64_t g_large = (uint64_t)1 << 32; // and smaller files
typedef struct { char magic[8]; uint64_t pieces, manifest[2]; } Head;
static bool has(const Load *l, size_t i) { return l->have[i / 8] >> (i % 8) & 1; }
static void path_of(const Load *l, const Item *i, bool part, char out[700]) { snprintf(out, 700, "%s/%s%s", l->at->game, i->file->name, part ? ".part" : ""); }
static bool write_at(int fd, uint64_t at, const void *p, size_t n) {
    if (lseek(fd, (off_t)at, SEEK_SET) != (off_t)at) return false;
    for (size_t done = 0; done < n;) {
        const ssize_t w = write(fd, (const uint8_t *)p + done, n - done);
        if (w <= 0) return false;
        done += (size_t)w;
    }
    return true;
}
// First the pieces, then the word that they are there. If the power fails in between, some are fetched again
static bool remember(Load *l) {
    bool ok = true;
    for (int i = 0; i < l->items; i++) if (l->item[i].fd >= 0) ok = !fsync(l->item[i].fd) && ok;
    l->since = 0;
    return ok && write_at(l->state, sizeof(Head), l->have, (l->pieces + 7) / 8) && !fsync(l->state);
}
static void fail(Load *l, const char *why) { if (!l->why) __atomic_store_n(&l->why, why, __ATOMIC_RELEASE); } // read without the lock, too
static bool folders(char *path) {
    for (char *s = strchr(path + 1, '/'); s; s = strchr(s + 1, '/')) {
        if (s[-1] == ':') continue; // "sdmc:/"
        *s = 0;
        struct stat st;
        const bool ok = !mkdir(path, 0777) || (!stat(path, &st) && S_ISDIR(st.st_mode));
        *s = '/';
        if (!ok) return false;
    }
    return true;
}
static bool open_item(Load *l, Item *i) {
    char path[700];
    struct stat st;
    path_of(l, i, true, path);
    if (!folders(path) || (l->split && i->file->size >= g_large && stat(path, &st) && !big_file_make(path))) return false;
    if ((i->fd = open(path, O_RDWR | O_CREAT, 0666)) < 0 || fstat(i->fd, &st)) return false;
    i->size = (uint64_t)st.st_size;
    return true;
}
// The file grows with its pieces, which come nearly in order. With its whole size at once some file systems write zeros into all of the rest when it is closed: 21 s for 3.9 GB
static bool put(Item *i, const DepotPiece *p, const uint8_t *data) {
    if (p->at > i->size && ftruncate(i->fd, (off_t)p->at)) return false;
    if (!write_at(i->fd, p->at, data, p->size)) return false;
    if (p->at + p->size > i->size) i->size = p->at + p->size;
    return true;
}
// FAT32 has no files of 4 GB
static bool takes_large(const Load *l) {
    char path[700];
    snprintf(path, sizeof path, "%s/size.part", l->at->game);
    const int fd = open(path, O_RDWR | O_CREAT, 0666);
    if (fd < 0) return true; // another trouble, which shows by itself
    struct stat st;
    const bool ok = !ftruncate(fd, (off_t)g_large + 1) && !fstat(fd, &st) && (uint64_t)st.st_size == g_large + 1;
    if (ftruncate(fd, 0)) {} // so that nothing is filled with zeros
    close(fd), remove(path);
    return ok;
}
static bool finish_item(Load *l, Item *i) {
    char part[700], path[700];
    path_of(l, i, true, part), path_of(l, i, false, path);
    if (i->fd < 0 && !open_item(l, i)) return false; // all of its pieces came last time, or it is empty
    const bool synced = i->size == i->file->size && !fsync(i->fd), ok = !close(i->fd) && synced;
    i->fd = -1;
    if (!big_file_clear(path)) remove(path); // one of another size, or parts from a computer; the console doesn't rename over a file that is there
    return ok && !rename(part, path) && (i->there = true);
}
// Under the lock: the next piece to fetch, or false. The files one after the other, each from its beginning
static bool take(Load *l, Item **item, size_t *piece) {
    for (; l->next < l->items; l->next++, l->piece = 0) {
        Item *i = &l->item[l->next];
        if (i->there) continue;
        for (; l->piece < i->file->n; l->piece++)
            if (!has(l, i->first + l->piece)) {
                if (i->fd < 0 && !open_item(l, i)) return fail(l, "The card can't be written to, or it is full"), false;
                return *item = i, *piece = l->piece++, true;
            }
    }
    return false;
}
static void worker(void *to) {
    Load *l = to;
    SteamPipe *pipe = steam_pipe_open(l->stop);
    uint8_t *out = malloc(DEPOT_PIECE_MOST);
    Bytes came = {0};
    pthread_mutex_lock(&l->lock);
    int host = l->begun++;
    if (!pipe || !out) fail(l, "There isn't enough memory");
    Item *i;
    for (size_t n; !l->why && !steam_stopped(l->stop) && take(l, &i, &n);) {
        pthread_mutex_unlock(&l->lock);
        const DepotPiece *p = &i->file->pieces[n];
        char path[80];
        bool ok = false;
        depot_piece_path(i->from->list.depot, p, path);
        for (int again = 0; !ok && again < 6 && !steam_stopped(l->stop) && !__atomic_load_n(&l->why, __ATOMIC_ACQUIRE); again++) {
            for (int w = 0; again > 1 && w < 5 << again && !steam_stopped(l->stop); w++) os_sleep_ns(g_wait); // 2, 4, 8, 16 s
            ok = steam_pipe_get(pipe, l->hosts[host % l->servers], path, p->packed, &came) && depot_piece_open(&came, i->from->key, p, out);
            if (!ok) host++; // the next server
        }
        pthread_mutex_lock(&l->lock);
        if (steam_stopped(l->stop) && !ok) break;
        if (!ok) { fail(l, "The connection to Steam's servers is gone"); break; }
        if (l->why) break;
        if (!put(i, p, out)) { fail(l, "The card can't be written to, or it is full"); break; }
        l->have[(i->first + n) / 8] |= (uint8_t)(1 << ((i->first + n) % 8));
        __atomic_fetch_add(&l->p->done, p->size, __ATOMIC_RELAXED), __atomic_fetch_add(&l->p->came, came.len, __ATOMIC_RELAXED);
        if (++l->since >= 128 && !remember(l)) fail(l, "The card can't be written to, or it is full");
        if (!--i->left && !finish_item(l, i)) fail(l, "The card can't be written to, or it is full");
    }
    pthread_mutex_unlock(&l->lock);
    steam_pipe_close(pipe), bytes_free(&came), free(out);
    __atomic_fetch_add(&l->ended, 1, __ATOMIC_RELEASE); // the last thing it does with l
}
// The state of an earlier run, if it is of the same files
static bool open_state(Load *l, const LoadDepot *depot, int depots) {
    Head want = {.magic = "BG3LOAD", .pieces = l->pieces}, is = {0};
    for (int i = 0; i < depots && i < 2; i++) want.manifest[i] = depot[i].list.manifest;
    const size_t n = (l->pieces + 7) / 8;
    char path[700];
    if (snprintf(path, sizeof path, "%s", l->at->state) >= (int)sizeof path || !folders(path) || (l->state = open(path, O_RDWR | O_CREAT, 0666)) < 0) return false;
    if (read(l->state, &is, sizeof is) == (ssize_t)sizeof is && !memcmp(&is, &want, sizeof is) && read(l->state, l->have, n) == (ssize_t)n) return true;
    memset(l->have, 0, n);
    return write_at(l->state, 0, &want, sizeof want) && write_at(l->state, sizeof want, l->have, n);
}
bool game_load_run(const LoadPlace *at, const LoadDepot *depot, int depots, char hosts[][128], int servers, const bool *stop, LoadProgress *p, const char **why) {
    Load l = {.at = at, .hosts = hosts, .servers = servers, .stop = stop, .p = p, .state = -1, .item = calloc((size_t)at->count, sizeof(Item))};
    uint64_t room = 0;
    bool complete = false, large = false;
    *p = (LoadProgress){0};
    pthread_mutex_init(&l.lock, NULL);
    if (!l.item) { fail(&l, "There isn't enough memory"); goto end; }
    for (int d = 0; d < depots; d++) // all pieces of all depots have a number, wanted or not: so it stays the same when the wish changes
        for (size_t f = 0; f < depot[d].list.n; l.pieces += depot[d].list.files[f++].n) {
            const DepotFile *file = &depot[d].list.files[f];
            for (int w = 0; w < at->count; w++)
                if (!file->folder && !strcmp(file->name, at->wanted[w].path) && file->size == at->wanted[w].size && l.items < at->count)
                    l.item[l.items++] = (Item){.file = file, .from = &depot[d], .first = l.pieces, .left = file->n, .fd = -1};
        }
    if (l.items != at->count) { fail(&l, "Steam's list of files isn't the expected one"); goto end; }
    if (!(l.have = calloc(l.pieces / 8 + 1, 1))) { fail(&l, "There isn't enough memory"); goto end; }
    if (!open_state(&l, depot, depots)) { fail(&l, "The card can't be written to, or it is full"); goto end; }
    for (int n = 0; n < l.items; n++) {
        Item *i = &l.item[n];
        char path[700];
        struct stat st;
        path_of(&l, i, false, path);
        i->there = !stat(path, &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size == i->file->size;
        path_of(&l, i, true, path);
        const uint64_t part = !i->there && !stat(path, &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size <= i->file->size ? (uint64_t)st.st_size : 0;
        p->all += i->file->size;
        for (size_t k = 0; k < i->file->n; k++) {
            const size_t bit = i->first + k;
            if (i->file->pieces[k].at + i->file->pieces[k].size > part) l.have[bit / 8] &= (uint8_t)~(1 << (bit % 8)); // somebody has deleted it
            if (i->there || has(&l, bit)) i->left--, p->done += i->file->pieces[k].size;
        }
        if (!i->there) room += i->file->size - part, large |= i->file->size >= g_large;
    }
    mkdir(at->game, 0777);
    struct statvfs fs;
    if (room && !statvfs(at->game, &fs) && fs.f_frsize && (uint64_t)fs.f_bavail * fs.f_frsize < room + (64u << 20)) { fail(&l, "There isn't enough room on the card"); goto end; }
    l.split = at->split || (large && !takes_large(&l));
    __atomic_store_n(&p->large, !large ? 0 : l.split ? 2 : 1, __ATOMIC_RELEASE);
    for (int n = 0; n < l.items; n++)
        if (!l.item[n].there && !l.item[n].left && !finish_item(&l, &l.item[n])) { fail(&l, "The card can't be written to, or it is full"); goto end; }
    int started = 0;
    pthread_mutex_lock(&l.lock); // until all are counted
    for (int t = 0; t < at->threads; t++) started += !os_thread_start(worker, &l, 1 << 20);
    pthread_mutex_unlock(&l.lock);
    if (!started) fail(&l, "There isn't enough memory");
    while (__atomic_load_n(&l.ended, __ATOMIC_ACQUIRE) < started) os_sleep_ns(20000000);
    if (!remember(&l)) fail(&l, "The card can't be written to, or it is full");
    complete = !l.why;
    for (int n = 0; n < l.items; n++) {
        if (l.item[n].fd >= 0) close(l.item[n].fd);
        complete = complete && l.item[n].there;
    }
end:
    if (l.state >= 0) close(l.state);
    if (complete) remove(at->state);
    free(l.item), free(l.have);
    pthread_mutex_destroy(&l.lock);
    *why = l.why;
    return complete;
}
