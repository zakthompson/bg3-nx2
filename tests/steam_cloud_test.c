// The list of saves in the Steam cloud (launcher/steam_cloud.c), from answers made up here.
#include "../launcher/steam_wire.c"
#include "../launcher/steam_cloud.c"
int steam_call(SteamLine *s, const char *method, const Bytes *ask, Bytes *answer, int seconds) { (void)s, (void)method, (void)ask, (void)answer, (void)seconds; return -1; }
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
    // names that would leave the folder
    const char *bad[] = {"", "/etc/x", "../x", "a/../../x", "a/..", "a//b", "./a", "a/", "sdmc:/x", "a\\b", "a\nb"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) { a.len = 0, file(&a, bad[i], -1, 0); CHECK(!cloud_list_read(&a, &l)); }
    a.len = 0, file(&a, "..a/b..", -1, 0);
    CHECK(cloud_list_read(&a, &l));
    cloud_list_free(&l), bytes_free(&a);
    printf("steam_cloud_test: ok\n");
    return 0;
}
