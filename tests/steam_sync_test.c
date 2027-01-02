// The rules of syncing saves, and that nothing is lost on the card
#include "../launcher/steam_wire.c"
#include "../launcher/steam_cloud.c"
#include "../launcher/steam_sync.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int bad;
#define CHECK(x) do { if (!(x)) printf("steam_sync_test: line %d: %s\n", __LINE__, #x), bad++; } while (0)
#define S "_SAVE_Public/Savegames/Story/"
// steam_cloud.c names these, but nothing here calls them
int steam_call(SteamLine *s, const char *m, const Bytes *a, Bytes *b, int n) { (void)s, (void)m, (void)a, (void)b, (void)n; return -1; }
bool steam_send(SteamLine *s, const char *h, const char *p, char l[][512], int c, const char *m, const void *b, size_t n) { (void)s, (void)h, (void)p, (void)l, (void)c, (void)m, (void)b, (void)n; return false; }
void steam_finish(SteamLine *s, bool on) { (void)s, (void)on; }
bool steam_fetch(SteamLine *s, const char *h, const char *p, char l[][512], int n, size_t most, Bytes *o) { (void)s, (void)h, (void)p, (void)l, (void)n, (void)most, (void)o; return false; }
static char top[] = "/tmp/bg3-sync-XXXXXX", root[64], copies[64], state[64];
static void put(const char *rel, const char *text) {
    char p[300];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    for (char *q = p + strlen(top) + 1; (q = strchr(q, '/')); *q++ = '/') *q = 0, mkdir(p, 0777);
    FILE *f = fopen(p, "w"); if (!f) { bad++; return; }
    fputs(text, f), fclose(f);
}
static bool holds(const char *path, const char *text) {
    char t[100] = ""; FILE *f = fopen(path, "r"); if (!f) return false;
    const size_t n = fread(t, 1, sizeof t - 1, f); fclose(f); return n == strlen(text) && !strcmp(t, text);
}
static CloudFile cloud(const char *name, const char *text, uint64_t time) {
    CloudFile f = {.size = (uint32_t)strlen(text), .time = time};
    snprintf(f.name, sizeof f.name, "%s", name), sha1(text, strlen(text), f.sha); return f;
}
static SyncWhat rule(const char *here, const char *there, const char *then) { // contents, or NULL for no file
    SyncList h = {0}, t = {0}; CloudFile c; CloudList l = {&c, 0, 0}; SyncPlan p; uint8_t sum[20];
    if (here) sha1(here, strlen(here), sum), sync_add(&h, S "a/a.lsv", sum, 1, 1);
    if (then) sha1(then, strlen(then), sum), sync_add(&t, S "a/a.lsv", sum, 1, 1);
    if (there) c = cloud(S "a/a.lsv", there, 1), l.n = 1;
    CHECK(sync_plan(&h, &l, &t, &p) && p.n == 1);
    const SyncWhat w = p.n ? p.s[0].what : (SyncWhat)-1;
    sync_plan_free(&p), sync_list_free(&h), sync_list_free(&t); return w;
}
int main(void) {
    CHECK(rule("1", "1", NULL) == SYNC_SAME); CHECK(rule("2", "2", "1") == SYNC_SAME);
    CHECK(rule(NULL, "1", NULL) == SYNC_FETCH); CHECK(rule("1", "2", "1") == SYNC_FETCH); CHECK(rule(NULL, "2", "1") == SYNC_FETCH);
    CHECK(rule("1", NULL, NULL) == SYNC_SEND); CHECK(rule("2", "1", "1") == SYNC_SEND); CHECK(rule("2", NULL, "1") == SYNC_SEND);
    CHECK(rule("1", "2", NULL) == SYNC_ASK); CHECK(rule("2", "3", "1") == SYNC_ASK);
    CHECK(rule(NULL, "1", "1") == SYNC_LEAVE); CHECK(rule("1", NULL, "1") == SYNC_LEAVE);

    if (!mkdtemp(top)) return 1;
    snprintf(root, sizeof root, "%s/Public", top), snprintf(copies, sizeof copies, "%s/copies", top), snprintf(state, sizeof state, "%s/sync.txt", top);
    SyncList none = {0}, here, back; SyncPlan p; SyncFile now; Bytes b = {0}; char t[300];
    CHECK(sync_scan(root, &none, &here) && here.n == 0); // before the first start of the game
    // The game names saves in its language: both ways through folders and the state file
    const char *own = "アスタリオン-48__地獄のノーチロイド - 0時間06分/地獄のノーチロイド - 0時間06分.lsv", *theirs = "Астарион-1__QuickSave_3/QuickSave_3.lsv";
    char far[300], near[300];
    snprintf(t, sizeof t, "Savegames/Story/%s", own), put(t, "own"), snprintf(far, sizeof far, S "%s", own);
    CHECK(sync_scan(root, &none, &here) && here.n == 1 && sync_find(&here, far));
    snprintf(near, sizeof near, "%s/Savegames/Story/%s", root, own), sync_list_free(&here);
    CHECK(!unlink(near));
    CloudFile other = cloud("", "their", 1);
    snprintf(other.name, sizeof other.name, S "%s", theirs), bytes_add(&b, "their", 5);
    CHECK(sync_put(root, copies, &other, &b, NULL, &now) && !strcmp(now.name, other.name));
    b.len = 0;
    snprintf(near, sizeof near, "%s/Savegames/Story/%s", root, theirs);
    CHECK(holds(near, "their") && !unlink(near));
    CloudFile first = cloud(S "f/f.lsv", "f", 1); // not even the profile's folder is there
    bytes_add(&b, "f", 1); CHECK(sync_put(root, copies, &first, &b, NULL, &now)); b.len = 0;
    snprintf(t, sizeof t, "%s/Savegames/Story/f/f.lsv", root); CHECK(holds(t, "f") && !unlink(t));
    put("Savegames/Story/Zar'ath-1__Auto Save/Auto Save.lsv", "old"), put("Savegames/Story/Zar'ath-1__Auto Save/Auto Save.WebP", "x");
    put("Savegames/Story/b/b.lsv", "bb"), put("Savegames/Story/b/._b.lsv", "mac"), put("Savegames/Story/b/c.lsv.part", "half"), put("config.lsf", "y");
    CHECK(sync_scan(root, &none, &here) && here.n == 2);
    CHECK(sync_find(&here, S "Zar'ath-1__Auto Save/Auto Save.lsv") && sync_find(&here, S "b/b.lsv"));
    // settings and deleted ones stay out of the plan; the newest come first
    CloudFile c[5] = {cloud(S "n/n.lsv", "nn", 5), cloud("_PROFILE_Public/config.lsf", "z", 99), cloud(S "Zar'ath-1__Auto Save/Auto Save.lsv", "new", 7), cloud(S "d/d.lsv", "d", 50), cloud(S "b/b.lsv", "bb", 1)};
    c[3].deleted = true;
    CloudList l = {c, 5, 0};
    CHECK(sync_plan(&here, &l, &none, &p) && p.n == 3 && p.s[0].what == SYNC_ASK && p.s[1].what == SYNC_FETCH && p.s[2].what == SYNC_SAME);
    sync_plan_free(&p);
    // a new one, into folders that aren't there
    bytes_add(&b, "nn", 2);
    CHECK(sync_put(root, copies, &c[0], &b, NULL, &now) && now.size == 2 && !strcmp(now.name, c[0].name));
    snprintf(t, sizeof t, "%s/Savegames/Story/n/n.lsv", root); CHECK(holds(t, "nn"));
    CHECK(!sync_put(root, copies, &c[0], &b, NULL, &now)); // by now something is there
    // over an old one: that is kept
    const SyncFile *had = sync_find(&here, c[2].name);
    b.len = 0, bytes_add(&b, "bad", 3); CHECK(!sync_put(root, copies, &c[2], &b, had, &now)); // not what the list says
    snprintf(t, sizeof t, "%s/Savegames/Story/Zar'ath-1__Auto Save/Auto Save.lsv", root); CHECK(holds(t, "old"));
    b.len = 0, bytes_add(&b, "new", 3); CHECK(sync_put(root, copies, &c[2], &b, had, &now)); CHECK(holds(t, "new"));
    snprintf(t, sizeof t, "%s/Zar'ath-1__Auto Save %02x%02x%02x%02x/Auto Save.lsv", copies, had->sha[0], had->sha[1], had->sha[2], had->sha[3]); CHECK(holds(t, "old"));
    CHECK(!sync_put(root, copies, &c[2], &b, had, &now)); // it isn't what was scanned any more
    CloudFile out = cloud("_SAVE_Public/Savegames/../../x.lsv", "new", 1); CHECK(!sync_put(root, copies, &out, &b, NULL, &now));
    sync_list_free(&here);
    // what is remembered
    CHECK(sync_read(state, &back) && back.n == 0);
    { // a record from before 0.2.0 forgets saves that the console couldn't find again; a newer one doesn't
        SyncList l = {0}; uint8_t sum[20] = {1};
        FILE *f = fopen(state, "w"); for (int i = 0; i < 2; i++) { for (int k = 0; k < 20; k++) fputs("07", f); fprintf(f, " 1 1 " S "%s/a.lsv\n", i ? "Zoë-1__a" : "Zoe-1__a"); } fputs("end\n", f); fclose(f);
        CHECK(sync_read(state, &l) && l.n == 1 && sync_find(&l, S "Zoe-1__a/a.lsv") && sync_add(&l, S "Zoë-1__a/a.lsv", sum, 1, 1) && sync_write(state, &l)); sync_list_free(&l);
        CHECK(sync_read(state, &l) && l.n == 2); sync_list_free(&l), unlink(state);
    }
    CHECK(sync_scan(root, &none, &here) && here.n == 3 && sync_write(state, &here) && sync_write(state, &here) && sync_read(state, &back) && back.n == 3);
    for (size_t i = 0; i < here.n && i < back.n; i++) CHECK(!strcmp(here.f[i].name, back.f[i].name) && !memcmp(here.f[i].sha, back.f[i].sha, 20) && here.f[i].size == back.f[i].size && here.f[i].time == back.f[i].time);
    snprintf(t, sizeof t, "%s.new", state); CHECK(!rename(state, t)); sync_list_free(&back);
    CHECK(sync_read(state, &back) && back.n == 3); sync_list_free(&back); // power gone before the renaming
    FILE *f = fopen(state, "w"); if (f) fputs("half a li", f), fclose(f);
    CHECK(!sync_read(state, &back)); // not mistaken for "never synced"
    sync_list_free(&here), bytes_free(&b);
    snprintf(t, sizeof t, "rm -rf '%s'", top); if (system(t)) bad++;
    if (!bad) printf("steam_sync_test: ok\n");
    return bad != 0;
}
