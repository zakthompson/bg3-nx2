// BG3_SHADERS_ONCE=1: "Generating shader cache" only comes when it is needed. The game builds all its shaders at every start unless it could load its own cache
// file, which it never has here: 10 s on the console. Whether that was done is written into a file with the driver's own number and the game's time
// stamp of its list of shaders; if both are still the same, the game is told that its cache was loaded. It then builds each one when it needs it.
#include "../../platform/os/vulkan.h"
#include "shaders_once.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOG(...) (fprintf(stderr, "[shader cache] " __VA_ARGS__), fputc('\n', stderr))
extern char g_bg3_user_dir[512];

// What was built: by which driver, from which list. The game keeps the list's time stamp itself, once it has gone through all of it.
typedef struct { char magic[8]; uint8_t driver[VK_UUID_SIZE]; uint64_t list; } Built;
static uint8_t g_driver[VK_UUID_SIZE];
static int g_once = -1; // 0: nothing to do, 1: to be looked at, 2: the game builds them, to be written down
void bg3_shaders_driver(const uint8_t *uuid) { memcpy(g_driver, uuid, sizeof g_driver); }
static int read_all(const char *path, void *to, size_t n) {
    FILE *f = fopen(path, "rb");
    const int ok = f && fread(to, 1, n, f) == n;
    if (f) fclose(f);
    return ok;
}
static int built_now(Built *b, char *path, size_t n) { // what the file ought to say; 0: the game hasn't gone through its list yet
    const char *dir = getenv("MESA_SHADER_CACHE_DIR"); // beside the driver's store, so that both go together
    char list[700];
    snprintf(path, n, "%s/built.bin", dir && *dir ? dir : g_bg3_user_dir);
    snprintf(list, sizeof list, "%s/Larian Studios/Baldur's Gate 3/pipelineCacheTimestampVk.bin", g_bg3_user_dir);
    memset(b, 0, sizeof *b), memcpy(b->magic, "BG3BUILT", 8), memcpy(b->driver, g_driver, sizeof g_driver);
    return read_all(list, &b->list, sizeof b->list);
}
// With each picture. `loaded`: where the game notes that it has loaded its cache, NULL as long as there is no such place. `played`: the world is played, so
// that all of the start is over.
void bg3_shaders_frame(uint8_t *loaded, int played) {
    if (g_once < 0) { const char *e = getenv("BG3_SHADERS_ONCE"); g_once = e && *e == '1'; }
    if (!g_once || (!loaded && !played)) return;
    Built now, was;
    char path[600];
    if (g_once == 1 && loaded) {
        g_once = 2;
        if (built_now(&now, path, sizeof path) && read_all(path, &was, sizeof was) && !memcmp(&now, &was, sizeof now)) {
            *loaded = 1, g_once = 0;
            LOG("all of them were built before, the game needn't do it again");
        } else LOG("the game builds all of them");
    } else if (played) {
        g_once = 0;
        if (!built_now(&now, path, sizeof path)) return;
        FILE *f = fopen(path, "wb");
        const int ok = f && fwrite(&now, sizeof now, 1, f) == 1;
        if (f) fclose(f);
        LOG("%s", ok ? "all of them are built, which is written down for the next start" : "couldn't write down that they are built");
    }
}
