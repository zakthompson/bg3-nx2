// Tries the Steam cloud on a computer with a sign-in that is there already. Only "both" changes anything in the cloud.
//   cloud_try <key file>                       lists the saves
//   cloud_try <key file> <folder> <most>       fetches the newest files into the folder
//   cloud_try <key file> <folder> <most> sync  as the launcher does it: <folder>/Public is the card's, with sync.txt and copies beside it
//   cloud_try <key file> <folder> <most> both  the same, and sends what is new in the folder
#include "steam_cloud.h"
#include "steam_login.h"
#include "steam_run.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
static int newest(const void *a, const void *b) {
    const uint64_t x = ((const CloudFile *)a)->time, y = ((const CloudFile *)b)->time;
    return x < y ? 1 : x > y ? -1 : 0;
}
static bool save(const char *folder, const char *name, const Bytes *b) { // the name has been checked by cloud_list_read
    char path[1024];
    if (snprintf(path, sizeof path, "%s/%s", folder, name) >= (int)sizeof path) return false;
    for (char *p = path + strlen(folder) + 1; (p = strchr(p, '/')); *p++ = '/') {
        *p = 0;
        if (mkdir(path, 0700) && errno != EEXIST) return false;
    }
    FILE *f = fopen(path, "wbx"); // never over something that is there
    if (!f) return false;
    const bool ok = !b->len || fwrite(b->p, 1, b->len, f) == b->len;
    return !fclose(f) && ok;
}
static void told(void *u, SyncStage g, const char *name, int at, int of) { (void)u; if (g != SYNC_COMPARING) printf("%s %d of %d: %s\n", g == SYNC_SENDING ? "sending" : "fetching", at, of, name); }
int main(int argc, char **argv) {
    char error[200] = "";
    SteamKey key;
    CloudList l;
    if (argc != 2 && argc != 4 && argc != 5) return 2;
    if (!steam_key_read(argv[1], &key)) { printf("no sign-in in %s\n", argv[1]); return 1; }
    SteamLine *s = steam_open(NULL, error, sizeof error);
    if (!s) { printf("%s\n", error); return 1; }
    const int result = steam_logon(s, key.account, key.steamid, key.token);
    const uint64_t client = key.client;
    steam_key_wipe(&key);
    printf("sign-in: result %d %s\n", result, result == 1 ? "" : steam_error(s));
    if (result != 1) { steam_close(s); return 1; }
    if (argc == 5) {
        char root[1000], copies[1000], state[1000];
        snprintf(root, sizeof root, "%s/Public", argv[2]), snprintf(copies, sizeof copies, "%s/copies", argv[2]), snprintf(state, sizeof state, "%s/sync.txt", argv[2]);
        SyncDone d;
        const bool ok = sync_run(s, &(SyncPlace){root, copies, state, !strcmp(argv[4], "both"), client, .only_send = false}, atoi(argv[3]), NULL, told, NULL, &d);
        printf("%s: %d fetched, %d sent, %d same, %d only here, %d changed on both sides, %d left, %d failed, %d not yet, %d without room\n", ok ? "done" : d.why, d.fetched, d.sent, d.same, d.send, d.ask, d.leave, d.failed, d.later, d.full);
        steam_close(s);
        return !ok;
    }
    if (!cloud_list(s, BG3_APP, &l)) { printf("no list: %s\n", steam_error(s)); steam_close(s); return 1; }
    size_t saves = 0, gone = 0;
    uint64_t all = 0;
    for (size_t i = 0; i < l.n; i++) {
        const size_t n = strlen(l.files[i].name);
        gone += l.files[i].deleted;
        if (l.files[i].deleted) continue;
        all += l.files[i].size, saves += n > 4 && !strcmp(l.files[i].name + n - 4, ".lsv");
    }
    printf("change %llu: %zu entries, %zu of them deleted; %zu saves, %.1f MiB in all\n", (unsigned long long)l.change, l.n, gone, saves, (double)all / 1048576);
    int bad = 0;
    if (argc == 4) {
        qsort(l.files, l.n, sizeof *l.files, newest);
        int left = atoi(argv[3]);
        for (size_t i = 0; i < l.n && left > 0; i++) {
            if (l.files[i].deleted) continue;
            left--;
            Bytes b = {0};
            const bool got = cloud_get(s, BG3_APP, &l.files[i], &b), kept = got && save(argv[2], l.files[i].name, &b);
            printf("%s %9u %s%s%s\n", kept ? "ok    " : got ? "UNSAVED" : "FAILED", l.files[i].size, l.files[i].name, got ? "" : ": ", got ? "" : steam_error(s));
            bad += !kept;
            bytes_free(&b);
        }
    }
    cloud_list_free(&l), steam_close(s);
    return bad != 0;
}
