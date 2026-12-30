// What is cleared of saves that were cut off, and what isn't: the game's other folder, and a whole save that is nowhere else.
#include "../platform/os/temp_saves.c"
#include <assert.h>
#include <stdlib.h>

static char g_user[] = "/tmp/bg3-temp-saves-XXXXXX";
static const char *in(const char *path) {
    static char full[4][PATH];
    static int i;
    snprintf(full[i = (i + 1) % 4], PATH, "%s/" GAME "%s", g_user, path);
    return full[i];
}
static void put(const char *path, int bytes) {
    char part[PATH];
    snprintf(part, sizeof part, "%s", in(path));
    for (char *c = part + 1; *c; c++) if (*c == '/') *c = 0, mkdir(part, 0755), *c = '/';
    FILE *f = fopen(part, "wb");
    assert(f);
    for (int i = 0; i < bytes; i++) fputc('x', f);
    fclose(f);
}
static int there(const char *path) { return !access(in(path), F_OK); }

int main(void) {
    assert(mkdtemp(g_user) && !bg3_temp_saves(g_user) && !bg3_temp_saves("/nowhere"));
    put("Temp/Story/story_merge_f.dat", 10);
    assert(!bg3_temp_saves(g_user) && there("Temp/Story/story_merge_f.dat"));
    put("Temp/A-1__QuickSave_1/Globals.lsf", 100), put("Temp/A-1__QuickSave_1/LevelCache/x.lsf", 100);
    put("Temp/A-1__QuickSave_2/meta.lsf", 5), put("Temp/A-1__QuickSave_2/QuickSave_2.lsv", 50); // copied already
    put("PlayerProfiles/Public/Savegames/Story/A-1__QuickSave_2/QuickSave_2.lsv", 50);
    put("Temp/A-1__QuickSave_3/QuickSave_3.lsv", 50);                                           // nowhere else
    put("Temp/A-1__QuickSave_4/QuickSave_4.lsv", 50);                                           // half copied
    put("PlayerProfiles/Public/Savegames/Story/A-1__QuickSave_4/QuickSave_4.lsv", 20);
    put("Temp/A-1__QuickSave_5/QuickSave_5.lsv", 0);                                            // just begun
    mkdir(in("Temp/A-1__QuickSave_6"), 0755);
    assert(!symlink(in("PlayerProfiles"), in("Temp/A-1__QuickSave_6/link")));                   // what a link shows isn't touched
    assert(bg3_temp_saves(g_user) == 4);
    assert(!there("Temp/A-1__QuickSave_1") && !there("Temp/A-1__QuickSave_2") && !there("Temp/A-1__QuickSave_5") && !there("Temp/A-1__QuickSave_6"));
    assert(there("Temp/A-1__QuickSave_3/QuickSave_3.lsv") && there("Temp/A-1__QuickSave_4/QuickSave_4.lsv") && there("Temp/Story/story_merge_f.dat"));
    assert(there("PlayerProfiles/Public/Savegames/Story/A-1__QuickSave_2/QuickSave_2.lsv") && there("PlayerProfiles/Public/Savegames/Story/A-1__QuickSave_4/QuickSave_4.lsv"));
    assert(!bg3_temp_saves(g_user));
    char clear[PATH];
    snprintf(clear, sizeof clear, "rm -r '%s'", g_user);
    assert(!system(clear));
    puts("ok");
}
