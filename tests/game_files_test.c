// The launcher's look at the card: nothing there, everything, a file cut short, one missing, another version of the program.
#include "../launcher/game_files.c"
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { printf("game_files_test: line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static char dir[] = "/tmp/bg3-game-XXXXXX";
static const char *at(const char *name) { static char p[700]; return snprintf(p, sizeof p, "%s/%s", dir, name), p; }
static void put(const char *name, uint64_t size) { // takes no room: the file is empty but has its size
    char p[700];
    snprintf(p, sizeof p, "%s", at(name));
    for (char *s = p + strlen(dir) + 1; (s = strchr(s, '/')); s++) *s = 0, mkdir(p, 0755), *s = '/';
    const int f = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(f >= 0 && !ftruncate(f, (off_t)size) && !close(f));
}
int main(void) {
    CHECK(mkdtemp(dir));
    GameLook l;
    uint64_t all = 0;
    int large = 0;
    for (int i = 0; i < bg3_game_file_count; i++) all += bg3_game_files[i].size, large += bg3_game_files[i].size > 0xffffffff;
    CHECK(bg3_game_file_count == 59 && !strcmp(bg3_game_files[0].path, "bin/bg3") && large == 4);
    CHECK(!game_look(dir, &l) && !l.there && l.missing == bg3_game_file_count && !l.wrong && l.bytes == all && l.too_large == large && !l.other_version);
    for (int i = 0; i < bg3_game_file_count; i++) put(bg3_game_files[i].path, bg3_game_files[i].size);
    CHECK(game_look(dir, &l) && l.there == bg3_game_file_count && !l.bytes && !l.first && !l.too_large);
    put("Data/Extra.pak", 5);
    CHECK(game_look(dir, &l)); // more than needed is no fault
    put(bg3_game_files[7].path, bg3_game_files[7].size - 1);
    CHECK(!game_look(dir, &l) && l.wrong == 1 && !l.missing && l.bytes == bg3_game_files[7].size && l.first == bg3_game_files[7].path && !l.other_version);
    put(bg3_game_files[7].path, bg3_game_files[7].size);
    CHECK(!unlink(at(bg3_game_files[9].path)) && !mkdir(at(bg3_game_files[9].path), 0755));
    CHECK(!game_look(dir, &l) && l.missing == 1 && !l.wrong && l.first == bg3_game_files[9].path); // a folder isn't the file
    CHECK(!rmdir(at(bg3_game_files[9].path)));
    put(bg3_game_files[9].path, bg3_game_files[9].size);
    put("bin/bg3", bg3_game_files[0].size + 4096);
    CHECK(!game_look(dir, &l) && l.wrong == 1 && l.other_version);
    put("bin/bg3", 1 << 20); // cut short is no other version
    CHECK(!game_look(dir, &l) && l.wrong == 1 && !l.other_version);
    char cmd[100];
    snprintf(cmd, sizeof cmd, "rm -r %s", dir);
    CHECK(!system(cmd));
    puts("game_files_test: ok");
    return 0;
}
