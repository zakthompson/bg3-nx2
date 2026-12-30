// Before it takes a file from its archives, the game looks whether it lies in the game's folder by itself, as it does for those who make the game. While it
// loads its module that are 69,000 files, nearly all in folders that an installed game doesn't have, such as Data/Public. Linux knows by heart that
// they aren't there; on the console each question goes to the service for the card: 11.4 s of its threads' time, of 23 until the module is loaded
// (log 580). So the folders that are missing are remembered. There are eight of them.
//
//   BG3_MISSING=0  asks every time.
//
// Only for the game's own folder, to which it doesn't write, and only if the answer is "no such file": any other failure may pass.
#include "missing.h"
#include "sync.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

enum { MOST = 64, LONGEST = 512 };
typedef struct { char *path[MOST]; int n; } List; // the paths are never freed: somebody may be comparing
static List g_gone, g_there; // there: folders that exist but lacked a file, so that they aren't looked for each time
static char g_root[LONGEST];
static size_t g_root_size;
static GuestMutex g_lock;
static void forget(void);

void missing_root(const char *folder) {
    const char *e = getenv("BG3_MISSING");
    size_t n = folder && (!e || atoi(e)) ? strlen(folder) : 0;
    while (n && folder[n - 1] == '/') n--;
    if (n >= sizeof g_root) n = 0;
    if (n) memcpy(g_root, folder, n), g_root[n] = 0;
    __atomic_store_n(&g_root_size, n, __ATOMIC_RELEASE);
    forget();
}
static int ours(const char *path) {
    const size_t n = __atomic_load_n(&g_root_size, __ATOMIC_ACQUIRE);
    return n && !strncmp(path, g_root, n) && path[n] == '/' && !strstr(path, "/..");
}
static int within(const List *l, const char *path, int itself) { // in one of these folders, or only the folder itself
    const int n = __atomic_load_n(&l->n, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) {
        const char *const p = __atomic_load_n(&l->path[i], __ATOMIC_RELAXED);
        const size_t size = strlen(p);
        if (!strncmp(path, p, size) && (!path[size] || (!itself && path[size] == '/'))) return 1;
    }
    return 0;
}
static int add(List *l, const char *path) { // with the lock
    char *const p = l->n < MOST ? strdup(path) : NULL;
    if (!p) return 0;
    __atomic_store_n(&l->path[l->n], p, __ATOMIC_RELAXED);
    __atomic_store_n(&l->n, l->n + 1, __ATOMIC_RELEASE);
    return 1;
}
int missing_has(const char *path) { return ours(path) && within(&g_gone, path, 0); }
static void forget(void) {
    gm_lock(&g_lock);
    __atomic_store_n(&g_gone.n, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_there.n, 0, __ATOMIC_RELEASE);
    gm_unlock(&g_lock);
}
void missing_made(const char *path) {
    if (ours(path)) forget();
}
void missing_note(const char *path) {
    char at[LONGEST], gone[LONGEST] = "";
    const int e = errno;
    if (!ours(path) || strlen(path) >= sizeof at) return;
    strcpy(at, path);
    for (char *cut; (cut = strrchr(at, '/')) && (size_t)(cut - at) >= g_root_size;) { // upwards, to the first folder that is there
        *cut = 0;
        if (within(&g_there, at, 1)) break;
        struct stat st;
        if (!stat(at, &st)) {
            gm_lock(&g_lock);
            if (!within(&g_there, at, 1)) add(&g_there, at);
            gm_unlock(&g_lock);
            break;
        }
        if (errno != ENOENT || (size_t)(cut - at) == g_root_size) { gone[0] = 0; break; } // not a clear answer, or the game's folder itself: nothing is certain
        strcpy(gone, at);
    }
    if (gone[0]) {
        gm_lock(&g_lock);
        const int news = !within(&g_gone, gone, 0) && add(&g_gone, gone);
        gm_unlock(&g_lock);
        if (news) fprintf(stderr, "[files] there is no %s: not asked for again\n", gone + g_root_size + 1);
    }
    errno = e;
}
