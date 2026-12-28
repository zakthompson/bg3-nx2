// The sign-in to Steam (launcher/steam_login.c) without Steam: what its answers mean, and the file with the key.
#include "../launcher/steam_wire.c"
#include "../launcher/steam_login.c"
int steam_call(SteamLine *s, const char *method, const Bytes *ask, Bytes *answer, int seconds) { (void)s, (void)method, (void)ask, (void)answer, (void)seconds; return -1; }
#define CHECK(x) do { if (!(x)) { printf("steam_login_test: line %d: %s\n", __LINE__, #x); return 1; } } while (0)
// {"iss":"steam","sub":"76561197960265729","aud":["client"]}, made up: the first account there could be
#define TOKEN "e30.eyJpc3MiOiJzdGVhbSIsInN1YiI6Ijc2NTYxMTk3OTYwMjY1NzI5IiwiYXVkIjpbImNsaWVudCJdfQ.c2ln"
#define OWNER 76561197960265729u

int main(void) {
    uint64_t owner = 0;
    CHECK(steam_token_owner(TOKEN, &owner) && owner == OWNER);
    CHECK(!steam_token_owner("", &owner) && !steam_token_owner("e30.e30", &owner) && !steam_token_owner("e30.e30.x", &owner));
    CHECK(!steam_token_owner("a.eyJzdWIiOiI3NjU2In0.b", &owner)); // {"sub":"7656"}
    CHECK(!steam_token_owner("a.e+0.b", &owner));

    char dir[] = "/tmp/steam_login_test.XXXXXX", path[100], text[4096];
    CHECK(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/steam.txt", dir);
    SteamKey key = {"player", OWNER, TOKEN, 1234567}, back;
    CHECK(!steam_key_read(path, &back));
    CHECK(steam_key_write(path, &key) && steam_key_read(path, &back) && !strcmp(back.account, "player") && back.steamid == OWNER && !strcmp(back.token, TOKEN) && back.client == 1234567);
    struct stat st;
    CHECK(!stat(path, &st) && (st.st_mode & 0777) == 0600);
    CHECK(steam_key_write(path, &key)); // over the old one
    // a file cut off anywhere is no key; without its last line, the number of the sign-in, it still is one
    const size_t last = strlen("1234567\n");
    FILE *f = fopen(path, "r");
    const size_t n = fread(text, 1, sizeof text, f);
    fclose(f);
    for (size_t cut = 0; cut < n; cut++) {
        f = fopen(path, "w"), fwrite(text, 1, cut, f), fclose(f);
        if (cut >= n - last) CHECK(steam_key_read(path, &back) && !back.client);
        else CHECK(!steam_key_read(path, &back) && !back.token[0] && !back.account[0]);
    }
    f = fopen(path, "w"), fprintf(f, "player\n76561197960265730\n%s\n", TOKEN), fclose(f); // another's number
    CHECK(!steam_key_read(path, &back));
    snprintf(key.account, sizeof key.account, "two\nlines");
    CHECK(!steam_key_write(path, &key));
    CHECK(steam_key_forget(path) && steam_key_forget(path) && !steam_key_read(path, &back));
    CHECK(!rmdir(dir)); // nothing left behind

    SteamSignIn in = {.client = 7, .url = "https://s.team/q/1/7"};
    Bytes a = {0};
    CHECK(poll_read(&a, &in, &back) == 0 && in.client == 7);
    pb_u64(&a, 1, 8), pb_str(&a, 2, "https://s.team/q/1/8");
    CHECK(poll_read(&a, &in, &back) == 0 && in.client == 8 && !strcmp(in.url, "https://s.team/q/1/8"));
    a.len = 0, pb_str(&a, 2, "https://elsewhere.example/q");
    CHECK(poll_read(&a, &in, &back) == 0 && !strcmp(in.url, "https://s.team/q/1/8")); // nothing else becomes a QR code
    a.len = 0, pb_str(&a, 3, TOKEN), pb_str(&a, 6, "player");
    CHECK(poll_read(&a, &in, &back) == 1 && back.steamid == OWNER && !strcmp(back.account, "player"));
    a.len = 0, pb_str(&a, 3, "nonsense"), pb_str(&a, 6, "player");
    CHECK(poll_read(&a, &in, &back) == -1 && !back.token[0]);
    a.len = 0, pb_str(&a, 3, TOKEN); // without a name
    CHECK(poll_read(&a, &in, &back) == -1 && !back.token[0]);
    memset(text, 'a', sizeof text), a.len = 0, pb_bytes(&a, 3, text, sizeof text);
    CHECK(poll_read(&a, &in, &back) == -1);
    bytes_free(&a);
    printf("steam_login_test: ok\n");
    return 0;
}
