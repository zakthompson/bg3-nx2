// "Generating shader cache" only when it is needed: what is written down, and when the game is told that it needn't.
#include "../runtime/src/shaders_once.c"
#include <assert.h>
#include <sys/stat.h>
#include <unistd.h>

char g_bg3_user_dir[512];
static void put(const char *path, const void *p, size_t n) {
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(p, 1, n, f) == n && !fclose(f));
}
static uint8_t start(uint8_t driver) { // the program anew; what the game then finds at the place where it notes that its cache was loaded
    uint8_t loaded = 0, uuid[VK_UUID_SIZE] = {driver, 7};
    g_once = -1, bg3_shaders_driver(uuid);
    bg3_shaders_frame(NULL, 0), bg3_shaders_frame(&loaded, 0);
    const uint8_t was = loaded;
    loaded = 0, bg3_shaders_frame(&loaded, 0), assert(!loaded); // only once: afterwards it is the game's
    return was;
}
int main(void) {
    char dir[] = "/tmp/built-XXXXXX", path[700];
    assert(mkdtemp(dir)), snprintf(g_bg3_user_dir, sizeof g_bg3_user_dir, "%s", dir);
    snprintf(path, sizeof path, "%s/Larian Studios", dir), assert(!mkdir(path, 0755)), strcat(path, "/Baldur's Gate 3"), assert(!mkdir(path, 0755));
    setenv("MESA_SHADER_CACHE_DIR", dir, 1);
    strcat(path, "/pipelineCacheTimestampVk.bin");
    const uint64_t list = 0x1234, other = 0x1235;
    uint8_t at = 0;
    assert(!start(1)), put(path, &list, 8), bg3_shaders_frame(&at, 1), assert(!start(1)); // not asked for: nothing is written either
    setenv("BG3_SHADERS_ONCE", "1", 1), remove(path);
    assert(!start(1)), bg3_shaders_frame(&at, 1);                    // played, but the game never went through its list
    put(path, &list, 8), assert(!start(1));                       // so now it still has to
    bg3_shaders_frame(&at, 1), assert(start(1) == 1 && !at);         // it did
    assert(!start(2)), assert(start(1) == 1);                     // another driver
    put(path, &other, 8), assert(!start(1)), bg3_shaders_frame(&at, 1), assert(start(1) == 1); // another list, as after an update of the game
    remove(path), assert(!start(1));
    snprintf(path, sizeof path, "rm -r '%s'", dir), assert(!system(path));
    puts("ok");
}
