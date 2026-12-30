// Folders that aren't there: only those below the game's folder are remembered, only for a clear "no", and until one is made.
#include "../platform/os/linux_api.h"
#include "../platform/os/missing.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_dir[256], g_path[4][600];
static const char *in(const char *name) {
    static int k;
    snprintf(g_path[k = (k + 1) % 4], sizeof g_path[0], "%s/%s", g_dir, name);
    return g_path[k];
}
static int look(const char *name) { // 0, or what errno says
    struct lx_stat st;
    errno = 0;
    return lx_stat(in(name), &st) ? errno : 0;
}
static void file(const char *name) {
    const int fd = open(in(name), O_CREAT | O_WRONLY, 0644);
    assert(fd >= 0 && !close(fd));
}
int main(void) {
    strcpy(g_dir, "/tmp/missing-XXXXXX");
    assert(mkdtemp(g_dir) && !mkdir(in("game"), 0755) && !mkdir(in("game/Data"), 0755) && !mkdir(in("user"), 0755));
    file("game/Data/a.pak");
    char root[600];
    snprintf(root, sizeof root, "%s/", in("game")); // with a slash at the end
    assert(look("game/Data/Public/x/y.lsf") == ENOENT && !missing_has(in("game/Data/Public/x/y.lsf"))); // before the folder is known nothing is remembered
    missing_root(root);
    assert(!look("game/Data/a.pak") && look("game/Data/Public/x/y.lsf") == ENOENT);
    assert(missing_has(in("game/Data/Public/x/y.lsf")) && missing_has(in("game/Data/Public/z")) && missing_has(in("game/Data/Public"))); // the highest one that is missing
    assert(!missing_has(in("game/Data/Public2/z")) && !missing_has(in("game/Data/a.pak")) && !missing_has(in("game/Data/Public/../a.pak")));
    assert(look("game/Data/Public/z") == ENOENT && !look("game/Data/a.pak"));
    // A file that is missing in a folder that is there: looked for each time, and found once it is there.
    assert(look("game/Data/b.pak") == ENOENT && look("game/Data/b.pak") == ENOENT && !missing_has(in("game/Data/b.pak")));
    file("game/Data/b.pak"), assert(!look("game/Data/b.pak"));
    // Elsewhere nothing is remembered.
    assert(look("user/none/x") == ENOENT && !missing_has(in("user/none/x")));
    // Not a clear answer: a file where a folder should be.
    assert(look("game/Data/a.pak/x") == ENOTDIR && !missing_has(in("game/Data/a.pak/x")));
    // Made after all. A folder elsewhere changes nothing.
    missing_made(in("user/new")), assert(missing_has(in("game/Data/Public/z")));
    assert(!mkdir(in("game/Data/Public"), 0755)), missing_made(in("game/Data/Public")), file("game/Data/Public/z");
    assert(!look("game/Data/Public/z") && look("game/Data/Public/x/y.lsf") == ENOENT && missing_has(in("game/Data/Public/x/y.lsf")) && !missing_has(in("game/Data/Public/z")));
    // The game's folder itself is gone (the card was taken out): nothing is certain then.
    missing_made(in("game/Data")), assert(!rename(in("game"), in("away")));
    assert(look("game/Data/Mods/x") == ENOENT && !missing_has(in("game/Data/Mods/x")) && !rename(in("away"), in("game")));
    // Many of them: those beyond the room are asked for each time.
    for (int i = 0; i < 100; i++) { char n[64]; snprintf(n, sizeof n, "game/none%d/x", i); assert(look(n) == ENOENT); }
    assert(missing_has(in("game/none5/x")) && !missing_has(in("game/none99/x")) && look("game/none99/x") == ENOENT);
    setenv("BG3_MISSING", "0", 1), missing_root(root), assert(look("game/none5/x") == ENOENT && !missing_has(in("game/none5/x")));
    char all[300];
    snprintf(all, sizeof all, "rm -r %s", g_dir);
    assert(!system(all));
    puts("ok");
}
