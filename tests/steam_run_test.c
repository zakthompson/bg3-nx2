// A whole sync against a made-up Steam cloud that can refuse, break off and change underneath
#include "../launcher/steam_wire.c"
#include "../launcher/steam_cloud.c"
#include "../launcher/steam_sync.c"
#include "../launcher/steam_run.c"
#include <sys/time.h>
static int bad;
#define CHECK(x) do { if (!(x)) printf("steam_run_test: line %d: %s\n", __LINE__, #x), bad++; } while (0)
#define S "_SAVE_Public/Savegames/Story/"
typedef struct { char name[400]; Bytes b; bool deleted; } Stored;
static Stored cloud[40];
static size_t stored;
static struct { char name[400]; uint8_t sha[20]; uint8_t *b; size_t size, got; bool open; } up; // the upload that is going on
static int batches, ended_ok, ended_bad, deletes, calls, blocks_of = 5; // blocks_of: bytes in one block
static int said_failed; // uploads we ourselves called failed
static int really_deleted; static bool refuse_delete;
static bool lose_blocks, skip_block, lie, stop, stop_in_block, finishing;
static uint64_t room_files = 1000, room_bytes = 1 << 20; // in all; 0 files: Steam doesn't say
static const char *sneak; // another computer changes this one as soon as somebody has the list
static const char *sneak_here; // this one appears on the card as soon as somebody has the list
static void put(const char *rel, const char *text);
static Stored *find(const char *n) { for (size_t i = 0; i < stored; i++) if (!strcmp(cloud[i].name, n)) return &cloud[i]; return NULL; }
static void store(const char *name, const void *p, size_t n) {
    Stored *t = find(name);
    if (!t) t = &cloud[stored++], snprintf(t->name, sizeof t->name, "%s", name);
    t->deleted = false, t->b.len = 0, bytes_add(&t->b, p, n);
}
void steam_finish(SteamLine *s, bool on) { (void)s, finishing = on; }
int steam_call(SteamLine *s, const char *m, const Bytes *ask, Bytes *answer, int seconds) {
    (void)s, (void)seconds, calls++;
    if (steam_stopped(&stop) && !finishing) return -1;
    char name[400] = ""; uint64_t v[16] = {0}; PbField sha = {0}, f;
    PbIn in = pb_in(ask->p, ask->len);
    while (pb_next(&in, &f)) {
        if (f.type == 0 && f.field < 16) v[f.field] = f.v;
        else if (f.type == 2 && f.n == 20 && (f.field == 4 || f.field == 3) && !strstr(m, "Batch")) sha = f;
        else if (f.type == 2 && f.n < sizeof name && f.field != 2) memcpy(name, f.p, f.n), name[f.n] = 0;
        else if (f.type == 2 && (strstr(m, "Download") || strstr(m, "ClientDeleteFile"))) memcpy(name, f.p, f.n), name[f.n] = 0;
        if (strstr(m, "BeginAppUploadBatch") && f.field == 4) deletes++;
    }
    if (strstr(m, "GetAppFileChangelist")) {
        for (size_t i = 0; i < stored; i++) {
            uint8_t sum[20]; Bytes o = {0}; sha1(cloud[i].b.p, cloud[i].b.len, sum);
            pb_str(&o, 1, cloud[i].name), pb_bytes(&o, 2, sum, 20), pb_u64(&o, 3, 100 + i), pb_u64(&o, 4, cloud[i].b.len);
            if (cloud[i].deleted) pb_u64(&o, 5, 2);
            pb_bytes(answer, 2, o.p, o.len), bytes_free(&o);
        }
        if (sneak_here) put(sneak_here, "LSPK new here"), sneak_here = NULL;
        if (sneak) store(sneak, "LSPK from the PC", 16), sneak = NULL;
        return 1;
    }
    if (strstr(m, "ClientGetAppQuotaUsage")) {
        uint64_t n = 0, sum = 0;
        for (size_t i = 0; i < stored; i++) if (!cloud[i].deleted) n++, sum += cloud[i].b.len;
        CHECK(v[1] == BG3_APP); pb_u64(answer, 1, n), pb_u64(answer, 2, sum), pb_u64(answer, 3, room_files), pb_u64(answer, 4, room_bytes); return room_files ? 1 : 2;
    }
    if (strstr(m, "ClientDeleteFile")) {
        CHECK(v[1] == BG3_APP && v[4] == 77 && deletes); Stored *t = find(name); CHECK(t && !t->deleted);
        if (refuse_delete) return 2;
        t->deleted = true, really_deleted++; return 1;
    }
    if (strstr(m, "ClientFileDownload")) { pb_str(answer, 7, "host"), pb_str(answer, 8, name); return find(name) ? 1 : 9; }
    if (strstr(m, "BeginAppUploadBatch")) { batches++, pb_u64(answer, 1, 77); return 1; }
    if (strstr(m, "ClientBeginFileUpload")) {
        CHECK(v[1] == BG3_APP && v[13] == 77 && v[2] == v[3] && sha.n == 20 && v[5]);
        snprintf(up.name, sizeof up.name, "%s", name), memcpy(up.sha, sha.p, 20), free(up.b), up.b = calloc(1, v[2]), up.size = v[2], up.got = 0, up.open = true;
        for (uint64_t at = skip_block ? (uint64_t)blocks_of : 0; at < v[2]; at += (uint64_t)blocks_of) {
            Bytes o = {0}, h = {0}; char path[40]; snprintf(path, sizeof path, "/%llu", (unsigned long long)at);
            pb_str(&h, 1, "X-Sign"), pb_str(&h, 2, "abc"), pb_str(&o, 1, "host"), pb_str(&o, 2, path), pb_u64(&o, 3, 1), pb_u64(&o, 4, 4), pb_bytes(&o, 5, h.p, h.len);
            pb_u64(&o, 6, at), pb_u64(&o, 7, v[2] - at < (uint64_t)blocks_of ? v[2] - at : (uint64_t)blocks_of), pb_bytes(answer, 2, o.p, o.len), bytes_free(&o), bytes_free(&h);
        }
        return 1;
    }
    if (strstr(m, "ClientCommitFileUpload")) {
        uint8_t sum[20]; sha1(up.b, up.size, sum);
        const bool good = v[1] && up.open && up.got == up.size && !memcmp(sum, up.sha, 20) && !strcmp(name, up.name);
        if (good && !lie) store(up.name, up.b, up.size);
        said_failed += !v[1], up.open = false, pb_u64(answer, 1, good); return 1;
    }
    if (strstr(m, "CompleteAppUploadBatchBlocking")) { CHECK(v[2] == 77); if (v[3] == 1) ended_ok++; else ended_bad++; return 1; }
    return 2;
}
bool steam_fetch(SteamLine *s, const char *h, const char *p, char l[][512], int c, size_t m, Bytes *o) {
    (void)s, (void)h, (void)l, (void)c; const Stored *t = find(p); if (!t || t->b.len > m || steam_stopped(&stop)) return false; bytes_add(o, t->b.p, t->b.len); return true;
}
bool steam_send(SteamLine *s, const char *h, const char *p, char l[][512], int c, const char *m, const void *b, size_t n) {
    (void)s; CHECK(!strcmp(h, "host") && c == 1 && !strcmp(l[0], "X-Sign: abc") && !strcmp(m, "PUT"));
    if (stop_in_block) steam_stop(&stop);
    const size_t at = (size_t)atoi(p + 1); if (lose_blocks || steam_stopped(&stop) || at + n > up.size) return false; memcpy(up.b + at, b, n), up.got += n; return true;
}
static char top[] = "/tmp/bg3-run-XXXXXX", root[64], copies[64], state[64];
static void put(const char *rel, const char *text) {
    char p[300]; snprintf(p, sizeof p, "%s/Savegames/Story/%s", root, rel);
    for (char *q = p + strlen(top) + 1; (q = strchr(q, '/')); *q++ = '/') *q = 0, mkdir(p, 0777);
    FILE *f = fopen(p, "w"); if (!f) { bad++; return; } fputs(text, f), fclose(f);
}
static void dated(const char *rel, time_t when) { // a file of the same size and second counts as unchanged
    char p[300]; snprintf(p, sizeof p, "%s/Savegames/Story/%s", root, rel);
    CHECK(!utimes(p, (struct timeval[2]){{when, 0}, {when, 0}}));
}
static bool here(const char *rel, const char *text) {
    char p[300], t[100] = ""; snprintf(p, sizeof p, "%s/Savegames/Story/%s", root, rel);
    FILE *f = fopen(p, "r"); if (!f) return !text; const size_t n = fread(t, 1, sizeof t - 1, f); fclose(f); return text && n == strlen(text) && !strcmp(t, text);
}
static bool kept(const char *save, const char *text) { // is this version among the copies?
    uint8_t sum[20]; char p[400], t[100] = ""; sha1(text, strlen(text), sum);
    snprintf(p, sizeof p, "%s/%s %02x%02x%02x%02x/%s.lsv", copies, save, sum[0], sum[1], sum[2], sum[3], save);
    FILE *f = fopen(p, "r"); if (!f) return false; const size_t n = fread(t, 1, sizeof t - 1, f); fclose(f); return n == strlen(text) && !strcmp(t, text);
}
static bool there(const char *name, const char *text) { const Stored *t = find(name); return t ? text && t->b.len == strlen(text) && !memcmp(t->b.p, text, t->b.len) : !text; }
static void told(void *u, SyncStage g, const char *n, int at, int of) { (void)n; CHECK(g == SYNC_COMPARING || (at >= 1 && at <= of)); if (g == SYNC_FETCHING) CHECK(!*(int *)u || of); }
static SyncDone d;
static char gone[80];
static SyncChoice choice[2]; static int choices;
static bool run(bool send, int most) { int u = 0; return sync_run(NULL, &(SyncPlace){root, copies, state, send, 5, false, choice, choices, gone}, most, &stop, told, &u, &d); }
int main(void) {
    if (!mkdtemp(top)) return 1;
    snprintf(root, sizeof root, "%s/Public", top), snprintf(copies, sizeof copies, "%s/copies", top), snprintf(state, sizeof state, "%s/sync.txt", top), snprintf(gone, sizeof gone, "%s/sync.txt.gone", top);
    store(S "pc/pc.lsv", "LSPK pc 1", 9), store("_PROFILE_Public/config.lsf", "x", 1);
    put("nx/nx.lsv", "LSPK nx 1"), put("odd/odd.lsv", "not a save");
    CHECK(run(false, 0) && d.fetched == 1 && d.send == 2 && !d.sent && !batches && here("pc/pc.lsv", "LSPK pc 1"));
    // sending; what isn't a save stays here
    CHECK(!run(true, 0) && d.sent == 1 && d.failed == 1 && d.same == 1 && there(S "nx/nx.lsv", "LSPK nx 1") && there(S "odd/odd.lsv", NULL) && batches == 1 && ended_ok == 1);
    char t[300]; snprintf(t, sizeof t, "%s/Savegames/Story/odd/odd.lsv", root); unlink(t);
    CHECK(run(true, 0) && d.same == 2 && !d.sent && !d.fetched && batches == 1);
    // played on here, then there
    put("nx/nx.lsv", "LSPK nx 22"); CHECK(run(true, 0) && d.sent == 1 && there(S "nx/nx.lsv", "LSPK nx 22"));
    store(S "nx/nx.lsv", "LSPK nx 333", 11); CHECK(run(true, 0) && d.fetched == 1 && here("nx/nx.lsv", "LSPK nx 333"));
    // on both sides: nobody is overwritten
    put("nx/nx.lsv", "LSPK here"), store(S "nx/nx.lsv", "LSPK there", 10);
    CHECK(run(true, 0) && d.ask == 1 && !d.sent && !d.fetched && here("nx/nx.lsv", "LSPK here") && there(S "nx/nx.lsv", "LSPK there"));
    store(S "nx/nx.lsv", "LSPK here", 9); CHECK(run(true, 0) && d.same == 2);
    // the PC sends its own while we are about to: ours must not go over it
    put("nx/nx.lsv", "LSPK here again"), sneak = S "nx/nx.lsv"; const int before = batches;
    CHECK(run(true, 0) && d.ask == 1 && batches == before && there(S "nx/nx.lsv", "LSPK from the PC") && here("nx/nx.lsv", "LSPK here again"));
    store(S "nx/nx.lsv", "LSPK here again", 15); CHECK(run(true, 0));
    // the line breaks; Steam says yes but doesn't have it: neither counts as sent, and the next sync sends again
    put("nx/nx.lsv", "LSPK line"), lose_blocks = true; int worse = ended_bad;
    CHECK(!run(true, 0) && d.failed == 1 && !d.sent && ended_bad == worse + 1 && said_failed == 1 && there(S "nx/nx.lsv", "LSPK here again")); lose_blocks = false;
    skip_block = true; CHECK(!run(true, 0) && d.failed == 1 && said_failed == 2); skip_block = false; // Steam asks for less than all of it
    lie = true; CHECK(!run(true, 0) && d.failed == 1 && !d.sent); lie = false;
    // stopped in the middle: Steam is told
    stop_in_block = true, worse = ended_bad; CHECK(run(true, 0) && d.later == 1 && !d.sent && ended_bad == worse + 1 && !up.open && there(S "nx/nx.lsv", "LSPK here again")); stop_in_block = stop = false;
    CHECK(run(true, 0) && d.sent == 1 && there(S "nx/nx.lsv", "LSPK line"));
    // deleted here or there: stays deleted there, and nothing is deleted on the other side
    snprintf(t, sizeof t, "%s/Savegames/Story/pc/pc.lsv", root); unlink(t); find(S "nx/nx.lsv")->deleted = true;
    CHECK(run(true, 0) && d.leave == 2 && !d.sent && !d.fetched && here("nx/nx.lsv", "LSPK line") && there(S "pc/pc.lsv", "LSPK pc 1") && !deletes);
    // no more than wanted
    put("a/a.lsv", "LSPK a"), put("b/b.lsv", "LSPK b"), store(S "c/c.lsv", "LSPK c", 6);
    CHECK(run(true, 1) && d.sent == 1 && d.later == 2); CHECK(run(true, 0) && d.sent == 1 && d.fetched == 1 && !d.later);
    // from within the game: sends, and leaves alone what is new in the cloud
    put("g/g.lsv", "LSPK g"), store(S "h/h.lsv", "LSPK h", 6);
    CHECK(sync_run(NULL, &(SyncPlace){root, copies, state, true, 5, true, choice, choices, gone}, 0, &stop, told, &(int){0}, &d) && d.sent == 1 && !d.fetched && !d.later && here("h/h.lsv", NULL) && there(S "g/g.lsv", "LSPK g"));
    CHECK(run(true, 0) && d.fetched == 1 && here("h/h.lsv", "LSPK h"));
    // no room: nothing is begun, it isn't a failure, and it goes up once there is some
    uint64_t used = 0, count = 0;
    for (size_t i = 0; i < stored; i++) if (!cloud[i].deleted) used += cloud[i].b.len, count++;
    put("big/big.lsv", "LSPK a long one"), put("s/s.lsv", "LSPK s"), batches = 0, room_bytes = used + 14;
    CHECK(run(true, 0) && d.full == 1 && d.sent == 1 && !d.failed && batches == 1 && there(S "big/big.lsv", NULL) && there(S "s/s.lsv", "LSPK s"));
    room_bytes = used + 6, put("s/s.lsv", "LSPK t"), dated("s/s.lsv", 1000); // the same size as the one it replaces always fits
    CHECK(run(true, 0) && d.full == 1 && d.sent == 1 && there(S "s/s.lsv", "LSPK t"));
    room_bytes = used + 6 + 9, put("t/t.lsv", "LSPK t1"), put("v/v.lsv", "LSPK v1"); // room for one of the two
    CHECK(run(true, 0) && d.full == 2 && d.sent == 1);
    room_bytes = used + 6 + 14;
    CHECK(run(true, 0) && d.full == 1 && d.sent == 1 && there(S "t/t.lsv", "LSPK t1") && there(S "v/v.lsv", "LSPK v1"));
    room_bytes = used + 6 + 14 + 1, put("s/s.lsv", "LSPK tt"); // one more byte than before
    CHECK(run(true, 0) && d.full == 1 && d.sent == 1 && there(S "s/s.lsv", "LSPK tt"));
    room_bytes = 1 << 20, room_files = count + 3;
    CHECK(run(true, 0) && d.full == 1 && !d.sent);
    room_files++, put("w/w.lsv", "LSPK w");
    CHECK(run(true, 0) && d.full == 1 && d.sent == 1);
    room_files = 0;
    CHECK(run(true, 0) && !d.full && d.sent == 1 && there(S "big/big.lsv", "LSPK a long one") && there(S "w/w.lsv", "LSPK w"));
    room_files = 1000;
    // what the game deletes by itself goes from the cloud, too, and nothing else does
    static const char *const quick[] = {"C-1__QuickSave_1/QuickSave_1", "C-2__QuickSave_2/QuickSave_2", "C-3__AutoSave_3/AutoSave_3", "C-4__My castle/My castle", "C-5__HonourMode/HonourMode", "C-6__QuickSave_6/QuickSave_6", "C-7__QuickSave_7/QuickSave_7"};
    char n7[7][100], r7[7][100];
    for (int i = 0; i < 7; i++) snprintf(r7[i], 100, "%s.lsv", quick[i]), snprintf(n7[i], 100, S "%s", r7[i]), put(r7[i], "LSPK quick");
    CHECK(run(true, 0) && d.sent == 7); deletes = 0;
    for (int i = 0; i < 7; i++) { snprintf(t, sizeof t, "%s/Savegames/Story/%s", root, r7[i]); if (i != 6) unlink(t); if (i != 5) { char g[400]; snprintf(g, sizeof g, "/PlayerProfiles/Public/Savegames/Story/%s", r7[i]); CHECK(sync_gone_add(gone, g)); } }
    store(n7[1], "LSPK played on", 14); // on the PC, since
    CHECK(run(false, 0) && !d.deleted && !deletes && !access(gone, F_OK)); // only fetching; brings back the one played on
    CHECK(here(r7[1], "LSPK played on"));
    refuse_delete = true; CHECK(run(true, 0) && !d.deleted && !d.failed && !really_deleted && !access(gone, F_OK)); refuse_delete = false; // no failure, and not forgotten
    sneak = n7[0]; CHECK(run(true, 0) && d.deleted == 1 && really_deleted == 1 && there(n7[0], "LSPK from the PC") && find(n7[2])->deleted && !access(gone, F_OK)); // changed just now: stays
    CHECK(run(true, 0) && d.fetched == 1 && !d.deleted && really_deleted == 1 && access(gone, F_OK)); // done with
    CHECK(here(r7[0], "LSPK from the PC") && !find(n7[3])->deleted && !find(n7[4])->deleted && !find(n7[5])->deleted && !find(n7[6])->deleted); // named by the player, Honour Mode, not deleted by the game, still here
    CHECK(sync_gone_add(gone, "/PlayerProfiles/Public/Savegames/Story/C-6__QuickSave_6/QuickSave_6.lsv")); // while the game runs: deleted, but the list stays
    CHECK(sync_run(NULL, &(SyncPlace){root, copies, state, true, 5, true, choice, choices, gone}, 0, &stop, told, &(int){0}, &d) && d.deleted == 1 && find(n7[5])->deleted && !access(gone, F_OK));
    put(r7[5], "LSPK again"), dated(r7[5], 2000), room_bytes = 0; for (size_t i = 0; i < stored; i++) if (!cloud[i].deleted) room_bytes += cloud[i].b.len; // full; but what is deleted first makes room
    snprintf(t, sizeof t, "%s/Savegames/Story/%s", root, r7[6]); unlink(t); CHECK(sync_gone_add(gone, "/x/PlayerProfiles/Public/Savegames/Story/C-7__QuickSave_7/QuickSave_7.lsv"));
    CHECK(run(true, 0) && d.deleted == 1 && d.sent == 1 && !d.full); room_bytes = 1 << 20;
    snprintf(t, sizeof t, "%s/Savegames/Story/%s", root, r7[5]); unlink(t); CHECK(sync_gone_add(gone, "/PlayerProfiles/Public/Savegames/Story/C-6__QuickSave_6/QuickSave_6.lsv")); // one of that name is written meanwhile
    sneak_here = r7[5]; const int so_far = really_deleted;
    CHECK(run(true, 0) && !d.deleted && really_deleted == so_far && !find(n7[5])->deleted && here(r7[5], "LSPK new here")); CHECK(run(true, 0) && d.sent == 1);
    FILE *cut = fopen(gone, "w"); if (cut) fputs(n7[0], cut), fclose(cut); // the console was switched off while writing
    CHECK(!sync_gone(gone, n7[0])); unlink(gone);
    CHECK(!sync_gone_add(gone, "/PlayerProfiles/Public/Savegames/Story/a/../../x.lsv") && !sync_gone_add(gone, "/Temp/a/QuickSave_1.lsv") && !sync_gone_add(gone, "/PlayerProfiles/Public/profile8.lsf") && access(gone, F_OK));
    static const struct { const char *n; bool yes; } names[] = {{S "C-1__QuickSave_12/QuickSave_12.lsv", true}, {S "C-1__AutoSave_0/AutoSave_0.lsv", true}, {S "C-1__QuickSave_/QuickSave_.lsv", false}, {S "C-1__AutoSave_/AutoSave_.lsv", false}, {S "C-1__QuickSave_1 b/QuickSave_1 b.lsv", false},
        {S "C-1__QuickSave_2/QuickSave_1.lsv", false}, {S "QuickSave_1/QuickSave_1.lsv", false}, {S "__QuickSave_1/QuickSave_1.lsv", false}, {S "C-1__My QuickSave_1/My QuickSave_1.lsv", false}, {S "C-1__My QuickSave_1/QuickSave_1.lsv", false}, {S "C-1__HonourMode/HonourMode.lsv", false}, {S "C-1__A/A.lsv", false}, {"_PROFILE_Public/C-1__QuickSave_1/QuickSave_1.lsv", false}};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (sync_comes_and_goes(names[i].n) != names[i].yes) printf("name %s\n", names[i].n), bad++;
    // changed on both sides, and the player chooses
    put("a/a.lsv", "LSPK a here"), store(S "a/a.lsv", "LSPK a cloud", 12), put("b/b.lsv", "LSPK b here"), store(S "b/b.lsv", "LSPK b cloud", 12);
    CHECK(run(true, 0) && d.ask == 2 && d.clashes == 2 && !d.sent && !d.fetched);
    const int a = strcmp(d.clash[0].name, S "a/a.lsv") ? 1 : 0;
    CHECK(!strcmp(d.clash[a].name, S "a/a.lsv") && !strcmp(d.clash[!a].name, S "b/b.lsv") && d.clash[a].here_size == 11 && d.clash[a].there_size == 12 && d.clash[a].here_time > 1000000 && d.clash[a].there_time >= 100 && d.clash[a].there_time < 200);
    choice[0] = (SyncChoice){d.clash[a], true}, choices = 1; // one of them: ours goes up, the cloud's is kept
    CHECK(sync_run(NULL, &(SyncPlace){root, copies, state, true, 5, true, choice, choices, gone}, 0, &stop, told, &(int){0}, &d) && d.ask == 2 && !d.sent); // not while the game runs
    CHECK(run(false, 0) && d.ask == 1 && d.send == 1 && there(S "a/a.lsv", "LSPK a cloud") && !kept("a", "LSPK a cloud"));
    CHECK(run(true, 0) && d.sent == 1 && d.ask == 1 && !d.fetched && there(S "a/a.lsv", "LSPK a here") && here("a/a.lsv", "LSPK a here") && kept("a", "LSPK a cloud"));
    CHECK(here("b/b.lsv", "LSPK b here") && there(S "b/b.lsv", "LSPK b cloud"));
    choice[1] = (SyncChoice){d.clash[0], false}, choices = 2; // the other: the cloud's comes, ours is kept
    put("b/b.lsv", "LSPK b later"); // but it has changed again since: the choice is void
    CHECK(run(true, 0) && d.ask == 1 && !d.sent && !d.fetched && here("b/b.lsv", "LSPK b later") && d.clashes == 1);
    choice[1].of = d.clash[0], store(S "b/b.lsv", "LSPK b other", 12);
    CHECK(run(true, 0) && d.ask == 1 && !d.fetched && here("b/b.lsv", "LSPK b later"));
    choice[1].of = d.clash[0];
    CHECK(run(true, 0) && !d.ask && d.fetched == 1 && here("b/b.lsv", "LSPK b other") && kept("b", "LSPK b later") && there(S "b/b.lsv", "LSPK b other"));
    CHECK(run(true, 0) && !d.ask && !d.sent && !d.fetched);
    // the cloud's version can't be kept: then it isn't replaced
    put("a/a.lsv", "LSPK a new"), store(S "a/a.lsv", "LSPK a newer", 12); CHECK(run(true, 0) && d.clashes == 1);
    choice[0] = (SyncChoice){d.clash[0], true}; uint8_t sum[20]; sha1("LSPK a newer", 12, sum);
    snprintf(t, sizeof t, "%s/a %02x%02x%02x%02x", copies, sum[0], sum[1], sum[2], sum[3]); FILE *w = fopen(t, "w"); if (w) fclose(w); // a file where the folder should be
    CHECK(!run(true, 0) && d.failed == 1 && !d.sent && there(S "a/a.lsv", "LSPK a newer")); unlink(t);
    CHECK(run(true, 0) && d.sent == 1 && there(S "a/a.lsv", "LSPK a new") && kept("a", "LSPK a newer"));
    for (int i = 0; i < 9; i++) { char n[60]; snprintf(n, sizeof n, "m%d/m.lsv", i), put(n, "LSPK m here"); snprintf(n, sizeof n, S "m%d/m.lsv", i), store(n, "LSPK m cloud", 12); }
    CHECK(run(true, 0) && d.ask == 9 && d.clashes == 8); // more than are asked about at once
    for (size_t i = 0; i < stored; i++) bytes_free(&cloud[i].b);
    free(up.b); snprintf(t, sizeof t, "rm -rf '%s'", top); if (system(t)) bad++;
    if (!bad) printf("steam_run_test: ok\n");
    return bad != 0;
}
