// The list of saves in the Steam cloud (launcher/steam_cloud.c), from answers made up here.
#include "../launcher/steam_wire.c"
#include "../launcher/steam_cloud.c"
int steam_call(SteamLine *s, const char *method, const Bytes *ask, Bytes *answer, int seconds) { (void)s, (void)method, (void)ask, (void)answer, (void)seconds; return -1; }
bool steam_send(SteamLine *s, const char *h, const char *p, char l[][512], int c, const char *m, const void *b, size_t n) { (void)s, (void)h, (void)p, (void)l, (void)c, (void)m, (void)b, (void)n; return false; }
void steam_finish(SteamLine *s, bool on) { (void)s, (void)on; }
bool steam_fetch(SteamLine *s, const char *h, const char *p, char l[][512], int c, size_t m, Bytes *o) { (void)s, (void)h, (void)p, (void)l, (void)c, (void)m, (void)o; return false; }
#define CHECK(x) do { if (!(x)) { printf("steam_cloud_test: line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static void file(Bytes *to, const char *name, int prefix, int state) {
    Bytes f = {0};
    pb_str(&f, 1, name), pb_bytes(&f, 2, "abcdefghijklmnopqrst", 20), pb_u64(&f, 3, 1794925871), pb_u64(&f, 4, 2141);
    if (state) pb_u64(&f, 5, (uint64_t)state);
    if (prefix >= 0) pb_u64(&f, 7, (uint64_t)prefix);
    pb_bytes(to, 2, f.p, f.len), bytes_free(&f);
}
int main(void) {
    CloudList l;
    Bytes a = {0};
    CHECK(cloud_list_read(&a, &l) && !l.n && !l.files); // an empty cloud is a list too
    pb_u64(&a, 1, 42), file(&a, "_SAVE_Public/Savegames/Story/One/One.lsv", -1, 0), file(&a, "old.lsv", -1, 1);
    CHECK(cloud_list_read(&a, &l) && l.n == 2 && l.change == 42);
    CHECK(cloud_name_ok("_SAVE_Public/Savegames/Story/アスタリオン-1__下層都市 - 93h 18m/下層都市 - 93h 18m.lsv") && cloud_name_ok("_SAVE_Public/Savegames/Story/Астарион-1__Нижний город/Нижний город.WebP")); // the game names saves in its language
    CHECK(!strcmp(l.files[0].name, "_SAVE_Public/Savegames/Story/One/One.lsv") && !l.files[0].deleted && l.files[0].size == 2141 && l.files[0].time == 1794925871);
    CHECK(!memcmp(l.files[0].sha, "abcdefghijklmnopqrst", 20) && l.files[1].deleted);
    cloud_list_free(&l);
    for (size_t cut = 0; cut < a.len; cut++) { // cut off: refused, or whole files only
        uint8_t *p = malloc(cut ? cut : 1);
        memcpy(p, a.p, cut);
        if (cloud_list_read(&(Bytes){.p = p, .len = cut}, &l)) { CHECK(l.n < 2); cloud_list_free(&l); }
        CHECK(!l.files);
        free(p);
    }
    a.len = 0, file(&a, "a.lsv", -1, 0), file(&a, "b.lsv", 1, 0), pb_str(&a, 4, "First/"), pb_str(&a, 4, "Second/");
    CHECK(cloud_list_read(&a, &l) && !strcmp(l.files[0].name, "First/a.lsv") && !strcmp(l.files[1].name, "Second/b.lsv"));
    cloud_list_free(&l);
    a.len = 0, file(&a, "a.lsv", 2, 0), pb_str(&a, 4, "First/");
    CHECK(!cloud_list_read(&a, &l));
    a.len = 0; // as Steam really does it: a beginning for each save's folder, so dozens of them
    for (int i = 0; i < 300; i++) file(&a, "x.lsv", i, 0);
    for (int i = 0; i < 300; i++) { char t[60]; snprintf(t, sizeof t, "_SAVE_Public/Savegames/Story/Zar'ath-%d__AutoSave/", i); pb_str(&a, 4, t); }
    CHECK(cloud_list_read(&a, &l) && l.n == 300 && !strcmp(l.files[299].name, "_SAVE_Public/Savegames/Story/Zar'ath-299__AutoSave/x.lsv"));
    cloud_list_free(&l);
    // names that would leave the folder
    const char *bad[] = {"", "/etc/x", "../x", "a/../../x", "a/..", "a//b", "./a", "a/", "sdmc:/x", "a\\b", "a\nb"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) { a.len = 0, file(&a, bad[i], -1, 0); CHECK(!cloud_list_read(&a, &l)); }
    a.len = 0, file(&a, "..a/b..", -1, 0);
    CHECK(cloud_list_read(&a, &l));
    cloud_list_free(&l), bytes_free(&a);
    { // SHA-1: the examples of the standard, and every length around the end of a block against zlib-independent known sums
        uint8_t sum[20];
        sha1("abc", 3, sum);
        CHECK(!memcmp(sum, "\xa9\x99\x3e\x36\x47\x06\x81\x6a\xba\x3e\x25\x71\x78\x50\xc2\x6c\x9c\xd0\xd8\x9d", 20));
        sha1("", 0, sum);
        CHECK(!memcmp(sum, "\xda\x39\xa3\xee\x5e\x6b\x4b\x0d\x32\x55\xbf\xef\x95\x60\x18\x90\xaf\xd8\x07\x09", 20));
        sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, sum);
        CHECK(!memcmp(sum, "\x84\x98\x3e\x44\x1c\x3b\xd2\x6e\xba\xae\x4a\xa1\xf9\x51\x29\xe5\xe5\x46\x70\xf1", 20));
        char *million = malloc(1000000);
        memset(million, 'a', 1000000), sha1(million, 1000000, sum), free(million);
        CHECK(!memcmp(sum, "\x34\xaa\x97\x3c\xd4\xc4\xda\xa4\xf6\x1e\xeb\x2b\xdb\xad\x27\x31\x65\x34\x01\x6f", 20));
    }
    { // a save as it is, stored in a zip and packed in a zip; then each with something wrong
        uint8_t save[5000];
        for (size_t i = 0; i < sizeof save; i++) save[i] = (uint8_t)(i * i >> 5);
        CloudFile c = {.name = "x.lsv", .size = sizeof save};
        sha1(save, sizeof save, c.sha);
        Bytes out = {0};
        for (int how = -1; how <= 8; how += how < 0 ? 1 : 8) {
            Bytes z = {0};
            uint8_t head[30] = "PK\3\4\x14";
            head[8] = (uint8_t)(how < 0 ? 0 : how), head[26] = 1, head[28] = 2;
            if (how >= 0) bytes_add(&z, head, 30), bytes_add(&z, "z??", 3);
            if (how < 8) bytes_add(&z, save, sizeof save);
            else {
                uint8_t packed[8000];
                z_stream d = {.next_in = save, .avail_in = sizeof save, .next_out = packed, .avail_out = sizeof packed};
                CHECK(deflateInit2(&d, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK && deflate(&d, Z_FINISH) == Z_STREAM_END);
                bytes_add(&z, packed, sizeof packed - d.avail_out), deflateEnd(&d);
            }
            CHECK(cloud_open(&z, &c, &out) && out.len == sizeof save && !memcmp(out.p, save, sizeof save));
            for (size_t cut = 0; cut < z.len; cut += cut < 40 ? 1 : 61) { // cut off
                uint8_t *p = malloc(cut ? cut : 1);
                memcpy(p, z.p, cut);
                CHECK(!cloud_open(&(Bytes){.p = p, .len = cut}, &c, &out) && !out.len);
                free(p);
            }
            z.p[z.len / 2] ^= 1; // one bit wrong
            CHECK(!cloud_open(&z, &c, &out) && !out.len);
            bytes_free(&z);
        }
        bytes_free(&out);
    }
    printf("steam_cloud_test: ok\n");
    return 0;
}
