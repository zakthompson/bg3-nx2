// The download of the game against made-up servers that fail, send rubbish and are cut off; stopped and gone on with, until all files are right.
#include "../launcher/steam_wire.c"
#include "../launcher/steam_cloud.c"
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
// A card of FAT32: files of g_limit bytes and more only if they were made as large ones
static uint64_t g_limit = UINT64_MAX;
static ino_t g_big[200];
static int g_bigs;
static _Bool too_long(int fd, uint64_t end) {
    struct stat st;
    if (end < g_limit || fstat(fd, &st)) return 0;
    for (int i = 0; i < g_bigs; i++) if (g_big[i] == st.st_ino) return 0;
    return 1;
}
static int card_truncate(int fd, off_t n) { return too_long(fd, (uint64_t)n) ? -1 : ftruncate(fd, n); }
static ssize_t card_write(int fd, const void *p, size_t n) { return too_long(fd, (uint64_t)lseek(fd, 0, SEEK_CUR) + n) ? -1 : write(fd, p, n); }
#define ftruncate card_truncate
#define write card_write
#include "../launcher/game_load.c"
#undef ftruncate
#undef write
static bool make(const char *path) {
    struct stat st;
    const int f = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    return f >= 0 && !fstat(f, &st) && g_bigs < 200 && (g_big[g_bigs++] = st.st_ino, true) && !close(f);
}
static bool mark(const char *path) { (void)path; return false; }
#define BIG_FILE_TEST
#include "../launcher/big_file.c"
#include <time.h>
static void check(bool ok, int line, const char *what) { if (!ok) printf("game_load_test: line %d: %s\n", line, what), exit(1); }
#define CHECK(x) check(x, __LINE__, #x)
enum { SIZE = 5000 };
static int g_ask, g_fail_every, g_rubbish_every, g_stop_after;
static bool g_gone, g_stop;
static uint8_t g_seen[4096]; // how often each piece was fetched
struct SteamPipe { int x; };
SteamPipe *steam_pipe_open(const bool *stop) { (void)stop; return calloc(1, sizeof(SteamPipe)); }
void steam_pipe_close(SteamPipe *p) { free(p); }
const char *steam_pipe_error(const SteamPipe *p) { (void)p; return ""; }
static uint8_t byte_of(unsigned piece, size_t i) { return (uint8_t)(piece * 31 + i * 7 + i / 251); }
bool steam_pipe_get(SteamPipe *p, const char *host, const char *path, size_t most, Bytes *out) {
    (void)p, (void)host, (void)most;
    const int n = __atomic_add_fetch(&g_ask, 1, __ATOMIC_RELAXED);
    unsigned a, b;
    CHECK(sscanf(path, "/%u/%u", &a, &b) == 2);
    out->len = 0, out->failed = false;
    if (g_stop_after && n >= g_stop_after) steam_stop(&g_stop);
    if (g_gone || (g_fail_every && n % g_fail_every == 0)) return false;
    uint32_t w[2] = {b, g_rubbish_every && n % g_rubbish_every == 0};
    bytes_add(out, w, sizeof w);
    __atomic_fetch_add(&g_seen[b], 1, __ATOMIC_RELAXED);
    return true;
}
// steam_depot_test has the real ones
void depot_piece_path(uint32_t depot, const DepotPiece *p, char path[80]) { snprintf(path, 80, "/%u/%u", depot, p->check); }
bool depot_piece_open(Bytes *came, const uint8_t key[32], const DepotPiece *p, uint8_t *out) {
    uint32_t w[2];
    CHECK(key[0] == 9 && came->len == 8), memcpy(w, came->p, 8);
    for (size_t i = 0; i < p->size; i++) out[i] = byte_of(w[0], i);
    return !w[1] && w[0] == p->check;
}
void depot_list_free(DepotList *l) { (void)l; }
bool depot_key(SteamLine *s, uint32_t a, uint32_t d, uint8_t k[32]) { (void)s, (void)a, (void)d, (void)k; return false; }
int depot_servers(SteamLine *s, char h[][128], int m) { (void)s, (void)h, (void)m; return 0; }
bool depot_list(SteamLine *s, uint32_t a, uint32_t d, uint64_t m, const uint8_t k[32], const char *h, DepotList *o) { (void)s, (void)a, (void)d, (void)m, (void)k, (void)h, (void)o; return false; }
int steam_call(SteamLine *s, const char *m, const Bytes *a, Bytes *b, int t) { (void)s, (void)m, (void)a, (void)b, (void)t; return -1; }
bool steam_fetch(SteamLine *s, const char *h, const char *p, char l[][512], int n, size_t m, Bytes *o) { (void)s, (void)h, (void)p, (void)l, (void)n, (void)m, (void)o; return false; }
bool steam_send(SteamLine *s, const char *h, const char *p, char l[][512], int n, const char *m, const void *d, size_t z) { (void)s, (void)h, (void)p, (void)l, (void)n, (void)m, (void)d, (void)z; return false; }
void steam_finish(SteamLine *s, bool on) { (void)s, (void)on; }

static char dir[] = "/tmp/bg3-load-XXXXXX", game[100], state[100], hosts[2][128] = {"one", "two"};
static DepotFile files[2][5];
static DepotPiece pieces[400];
static LoadDepot depot[2];
static GameFile want[6];
static int wanted, piece_count;
static void add(int d, const char *name, int n, int last, bool wish) {
    DepotFile *f = &files[d][depot[d].list.n++];
    snprintf(f->name, sizeof f->name, "%s", name), f->pieces = pieces + piece_count, f->n = (size_t)n;
    for (int i = 0; i < n; i++) f->pieces[i] = (DepotPiece){.check = (uint32_t)piece_count++, .size = i == n - 1 ? (uint32_t)last : SIZE, .packed = 100, .at = f->size}, f->size += f->pieces[i].size;
    if (wish) want[wanted++] = (GameFile){f->name, f->size};
}
static bool right(void) { // every wanted file, byte for byte, and nothing left over
    for (int w = 0; w < wanted; w++) {
        const DepotFile *f = NULL;
        for (int d = 0; d < 2; d++) for (size_t i = 0; i < depot[d].list.n; i++) if (!strcmp(files[d][i].name, want[w].path)) f = &files[d][i];
        char path[300];
        snprintf(path, sizeof path, "%s/%s", game, f->name);
        FILE *in = fopen(path, "rb");
        if (!in) return false;
        bool ok = true;
        for (size_t k = 0; k < f->n; k++) for (size_t i = 0; i < f->pieces[k].size; i++) ok = ok && getc(in) == byte_of(f->pieces[k].check, i);
        ok = ok && getc(in) == EOF;
        fclose(in);
        struct stat st;
        strcat(path, ".part");
        if (!ok || !stat(path, &st)) return false;
    }
    struct stat st;
    return stat(state, &st) != 0;
}
static bool load(LoadProgress *p, const char **why) {
    const LoadPlace at = {game, state, want, wanted, 5, false};
    g_stop = false, g_ask = 0;
    return game_load_run(&at, depot, 2, hosts, 2, &g_stop, p, why);
}
static void clean(void) { char c[300]; snprintf(c, sizeof c, "rm -rf '%s' '%s'", game, state); CHECK(!system(c)); memset(g_seen, 0, sizeof g_seen); }
int main(void) {
    CHECK(mkdtemp(dir));
    g_wait = 1000000;
    snprintf(game, sizeof game, "%s/a/game", dir), snprintf(state, sizeof state, "%s/a/download.bin", dir);
    for (int d = 0; d < 2; d++) depot[d].list.files = files[d], depot[d].list.depot = (uint32_t)d, depot[d].list.manifest = 100 + (uint64_t)d, depot[d].key[0] = 9;
    add(0, "bin/bg3", 20, 17, true), add(0, "bin/other", 3, 5, false), add(0, "bin/lib.so", 1, 5000, true);
    add(1, "Data/Localization/English.pak", 90, 1, true), add(1, "Data/empty", 0, 0, true), add(1, "Data/Gustav.pak", 250, 4999, true);
    uint64_t all = 0;
    for (int w = 0; w < wanted; w++) all += want[w].size;
    LoadProgress p;
    const char *why;
    // all goes well
    CHECK(load(&p, &why) && !why && right() && p.done == all && p.all == all && g_ask == 361);
    for (int i = 20; i < 23; i++) CHECK(!g_seen[i]); // what isn't wanted isn't fetched
    CHECK(load(&p, &why) && right() && !g_ask && p.done == all); // nothing left to do
    // one file is cut short, another gone: only these again
    char path[300];
    snprintf(path, sizeof path, "%s/bin/bg3", game), CHECK(!truncate(path, 7));
    snprintf(path, sizeof path, "%s/bin/lib.so", game), CHECK(!unlink(path));
    CHECK(load(&p, &why) && right() && g_ask == 21);
    // servers that fail and send rubbish now and then
    clean(), g_fail_every = 7, g_rubbish_every = 11;
    CHECK(load(&p, &why) && right() && p.done == all);
    g_fail_every = g_rubbish_every = 0;
    // stopped again and again: goes on where it was, and hardly anything is fetched twice
    clean();
    int turns = 0;
    for (bool done = false; !done; turns++) {
        g_stop_after = 40;
        const uint64_t before = turns ? p.done : 0;
        done = load(&p, &why);
        CHECK(turns < 30 && !why && p.done >= before && (done || !right()));
    }
    g_stop_after = 0;
    CHECK(turns > 5 && right());
    int twice = 0;
    for (int i = 0; i < piece_count; i++) twice += g_seen[i] > 1;
    CHECK(twice <= 6 * turns); // those on their way when it was stopped
    // FAT32: only the files that are too large are made as large ones, once each, also when it is stopped and goes on
    clean(), g_large = g_limit = 1000000, g_bigs = 0; // Gustav.pak has 1249999 bytes, the next 445001
    CHECK(load(&p, &why) && !why && right() && g_bigs == 1 && p.large == 2);
    clean(), g_bigs = 0;
    for (bool done = false; !done;) g_stop_after = 40, done = load(&p, &why), CHECK(!why);
    g_stop_after = 0;
    CHECK(right() && g_bigs == 1);
    // incomplete parts from a computer make room for the download
    snprintf(path, sizeof path, "%s/Data/Gustav.pak", game), CHECK(!unlink(path) && !mkdir(path, 0755));
    strcat(path, "/00"), CHECK(!close(open(path, O_WRONLY | O_CREAT, 0644)));
    CHECK(load(&p, &why) && right() && g_ask == 250);
    g_limit = UINT64_MAX, clean(), g_bigs = 0;
    CHECK(load(&p, &why) && right() && !g_bigs && p.large == 1); // a card that takes them
    g_large = (uint64_t)1 << 32;
    // a part deleted meanwhile, a state of other files, a broken state
    clean(), g_stop_after = 200, CHECK(!load(&p, &why)), g_stop_after = 0;
    snprintf(path, sizeof path, "%s/Data/Gustav.pak.part", game), CHECK(!unlink(path));
    CHECK(load(&p, &why) && right());
    clean(), g_stop_after = 200, CHECK(!load(&p, &why)), g_stop_after = 0, memset(g_seen, 0, sizeof g_seen);
    depot[1].list.manifest++;
    CHECK(load(&p, &why) && right() && g_ask == 361 - (int)files[0][0].n - 1 - 90);
    depot[1].list.manifest--;
    // the part is shorter than remembered: what lay behind its end comes again
    clean(), g_stop_after = 200, CHECK(!load(&p, &why)), g_stop_after = 0;
    snprintf(path, sizeof path, "%s/Data/Gustav.pak.part", game), CHECK(!truncate(path, 3 * SIZE + 9));
    CHECK(load(&p, &why) && right());
    clean(), g_stop_after = 200, CHECK(!load(&p, &why)), g_stop_after = 0;
    CHECK(!truncate(state, 50));
    CHECK(load(&p, &why) && right());
    // no network: ends with a reason after its attempts, and later goes on
    clean(), g_gone = true;
    const time_t t = time(NULL);
    CHECK(!load(&p, &why) && why && strstr(why, "connection") && time(NULL) - t < 60);
    g_gone = false;
    CHECK(load(&p, &why) && right());
    // a card that takes nothing; a list that isn't ours
    clean(), CHECK(!mkdir(game, 0555) && !load(&p, &why) && why && strstr(why, "card") && !chmod(game, 0755));
    want[0].size++, CHECK(!load(&p, &why) && why && strstr(why, "list")), want[0].size--;
    snprintf(path, sizeof path, "rm -rf %s", dir), CHECK(!system(path));
    puts("ok");
    return 0;
}
