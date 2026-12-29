// The download of the game's files without a network: decrypting, unpacking in all three ways, the list of files, and that nothing broken gets through.
#include "../launcher/steam_wire.c"
#include "../launcher/steam_cloud.c"
#include "../launcher/steam_depot.c"
#include "../launcher/unpack.c"
#include "../launcher/lzma/LzmaDec.c"
#include "../launcher/zstd/zstddeclib.c"
#include "steam_depot_data.h"
// no network here
int steam_call(SteamLine *s, const char *m, const Bytes *a, Bytes *b, int t) { (void)s, (void)m, (void)a, (void)b, (void)t; return -1; }
int steam_ask(SteamLine *s, uint32_t k, uint32_t r, const Bytes *a, Bytes *b, int t) { (void)s, (void)k, (void)r, (void)a, (void)b, (void)t; return -1; }
bool steam_fetch(SteamLine *s, const char *h, const char *p, char l[][512], int n, size_t m, Bytes *o) { (void)s, (void)h, (void)p, (void)l, (void)n, (void)m, (void)o; return false; }
bool steam_send(SteamLine *s, const char *h, const char *p, char l[][512], int n, const char *m, const void *d, size_t z) { (void)s, (void)h, (void)p, (void)l, (void)n, (void)m, (void)d, (void)z; return false; }
void steam_finish(SteamLine *s, bool on) { (void)s, (void)on; }
#define CHECK(x) do { if (!(x)) { printf("steam_depot_test: line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static bool list(const uint8_t *p, size_t n, uint32_t depot, uint64_t manifest, DepotList *l) {
    Bytes b = {0};
    bytes_add(&b, p, n);
    const bool ok = depot_list_read(&b, depot, manifest, KEY, l);
    return bytes_free(&b), ok;
}
static bool open_piece(const uint8_t *p, size_t n, const DepotPiece *d, uint8_t *out) {
    Bytes b = {0};
    bytes_add(&b, p, n);
    const bool ok = depot_piece_open(&b, KEY, d, out);
    return bytes_free(&b), ok;
}
int main(void) {
    enum { DEPOT = 4711 };
    const uint64_t VERSION_ = 7214081855074270273;
    DepotList l;
    CHECK(list(LIST, sizeof LIST, DEPOT, VERSION_, &l));
    CHECK(l.n == 3 && l.piece_count == 4 && l.depot == DEPOT);
    CHECK(!strcmp(l.files[0].name, "Data/Folder") && l.files[0].folder && !l.files[0].n);
    CHECK(!strcmp(l.files[1].name, "Data/Folder/one.pak") && !l.files[1].folder && l.files[1].n == 3 && l.files[1].size == 8700);
    CHECK(!strcmp(l.files[2].name, "bin/two") && l.files[2].n == 1 && l.files[2].size == 900);
    // they come in any order and are sorted
    CHECK(l.files[1].pieces[0].at == 0 && l.files[1].pieces[1].at == 3000 && l.files[1].pieces[2].at == 8000);
    char path[80];
    depot_piece_path(DEPOT, &l.files[1].pieces[0], path);
    CHECK(!strncmp(path, "/depot/4711/chunk/", 18) && strlen(path) == 58);
    static const struct { const uint8_t *came; size_t n; const uint8_t *plain; size_t size; } T[] = {
        {CAME0, sizeof CAME0, PLAIN0, sizeof PLAIN0}, {CAME1, sizeof CAME1, PLAIN1, sizeof PLAIN1}, {CAME2, sizeof CAME2, PLAIN2, sizeof PLAIN2}, {CAME3, sizeof CAME3, PLAIN3, sizeof PLAIN3}};
    for (int i = 0; i < 4; i++) {
        const DepotPiece *d = i < 3 ? &l.files[1].pieces[i] : &l.files[2].pieces[0];
        uint8_t *out = malloc(T[i].size), *bad = malloc(T[i].n);
        CHECK(d->size == T[i].size && d->packed == T[i].n);
        CHECK(open_piece(T[i].came, T[i].n, d, out) && !memcmp(out, T[i].plain, T[i].size));
        // any single damaged byte is noticed, and none of it does harm (run with the sanitizers)
        for (size_t k = 0; k < T[i].n; k++) {
            memcpy(bad, T[i].came, T[i].n), bad[k] ^= 1 << (k % 8);
            CHECK(!open_piece(bad, T[i].n, d, out) || !memcmp(out, T[i].plain, T[i].size));
        }
        for (size_t n = 0; n < T[i].n; n += 7) CHECK(!open_piece(T[i].came, n, d, out));
        CHECK(!open_piece(T[(i + 1) % 4].came, T[(i + 1) % 4].n, d, out)); // another piece
        free(out), free(bad);
    }
    depot_list_free(&l);
    CHECK(!list(LIST, sizeof LIST, DEPOT + 1, VERSION_, &l) && !list(LIST, sizeof LIST, DEPOT, VERSION_ + 1, &l) && !l.files);
    CHECK(!list(LIST_OUTSIDE, sizeof LIST_OUTSIDE, DEPOT, VERSION_, &l)); // "../outside"
    CHECK(!list(LIST_GAP, sizeof LIST_GAP, DEPOT, VERSION_, &l) && !list(LIST_SHORT, sizeof LIST_SHORT, DEPOT, VERSION_, &l));
    for (size_t n = 0; n < sizeof LIST - 100; n += 5) CHECK(!list(LIST, n, DEPOT, VERSION_, &l)); // what follows the packed data itself isn't looked at
    uint8_t broken[sizeof LIST];
    for (size_t k = 0; k < sizeof LIST; k++) { // must end, and without harm; a changed number may still be a possible list
        memcpy(broken, LIST, sizeof LIST), broken[k] ^= 0x10;
        if (list(broken, sizeof LIST, DEPOT, VERSION_, &l)) depot_list_free(&l);
    }
    puts("steam_depot_test: ok");
    return 0;
}
