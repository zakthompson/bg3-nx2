// The launcher's look at the card: nothing there, everything, a file cut short, one missing, another version of the program.
#include "../launcher/game_files.c"
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
static int g_marks;
static _Bool make(const char *path) { (void)path; return 0; }
static _Bool mark(const char *path) { // what the console makes of the folder: a file with all of its parts
    char aside[700], cmd[1500];
    unsigned long long all = 0;
    struct stat st;
    for (int n = 0; snprintf(aside, sizeof aside, "%s/%02d", path, n) && !stat(aside, &st); n++) all += (unsigned long long)st.st_size;
    snprintf(cmd, sizeof cmd, "rm -r '%s'", path);
    if (system(cmd)) return 0;
    const int f = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    g_marks++;
    return f >= 0 && !ftruncate(f, (off_t)all) && !close(f);
}
#define BIG_FILE_TEST
#include "../launcher/big_file.c"
#include "../launcher/language.c"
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
// made up, in the form of the game's file
#define SAYS(x) "<save>\n<attribute id=\"MapKey\" value=\"Language\" type=\"22\" />\n<attribute id=\"Type\" value=\"1\" type=\"5\" />\n<attribute id=\"Value\" value=\"" x "\" type=\"20\" />\n</save>\n"
static void text(const char *name, const char *s) {
    put(name, 0);
    FILE *f = fopen(at(name), "wb");
    CHECK(f && fputs(s, f) >= 0 && !fclose(f));
}
static bool reads(const char *name, const char *s) {
    char b[2000] = "";
    FILE *f = fopen(at(name), "rb");
    CHECK(f);
    fread(b, 1, sizeof b - 1, f), fclose(f);
    return !strcmp(b, s);
}
static void languages(void) {
    GameLook l;
    CHECK(bg3_language_count == 15 && language_now(dir) == 0 && game_look(dir, &l) && l.language == 0 && !l.no_language);
    CHECK(!language_set(dir, -1) && !language_set(dir, 15) && language_there(dir, 0) && !language_there(dir, 1) && !language_there(dir, 15));
    for (int i = 14; i >= 0; i--) { // each is found again by its name, also "Chinese" beside "ChineseTraditional"
        const Language *g = &bg3_languages[i];
        CHECK(language_set(dir, i) && language_now(dir) == i && access(at(LANGUAGE_FILE ".new"), F_OK));
        CHECK(game_look(dir, &l) == !i && l.language == i && l.no_language == !!i && !l.missing && !l.wrong);
        for (int f = 0; f < language_files(g); f++) {
            CHECK(!strncmp(g->files[f].path, "Data/Localization/", 18) && !language_there(dir, i));
            put(g->files[f].path, g->files[f].size);
        }
        CHECK(game_look(dir, &l) && language_there(dir, i) && !l.no_language);
        for (int k = 0; k < i; k++) CHECK(strcmp(g->in_game, bg3_languages[k].in_game) && g->depot != bg3_languages[k].depot);
    }
    CHECK(reads(LANGUAGE_FILE, SAYS("English"))); // nothing but the name has ever changed
    put(bg3_languages[7].files[1].path, 5);
    CHECK(language_set(dir, 7) && !game_look(dir, &l) && l.no_language && l.language == 7); // cut short
    text(LANGUAGE_FILE, SAYS("Klingon"));
    CHECK(language_now(dir) == -1 && !game_look(dir, &l) && l.wrong == 1 && !strcmp(l.first, LANGUAGE_FILE) && language_set(dir, 0) && game_look(dir, &l));
    text(LANGUAGE_FILE, "<attribute id=\"MapKey\" value=\"Language\" type=\"22\" /><attribute id=\"Value\" "); // cut off
    CHECK(language_now(dir) == -1 && !language_set(dir, 0));
    CHECK(!unlink(at(LANGUAGE_FILE)) && language_now(dir) == -1 && !language_set(dir, 0) && !game_look(dir, &l) && l.missing == 1);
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
    CHECK(!game_look(dir, &l) && l.wrong == 1 && !strcmp(l.first, LANGUAGE_FILE)); // the right size is not enough here
    text(LANGUAGE_FILE, SAYS("English"));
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
    put("bin/bg3", bg3_game_files[0].size);
    // large files in parts, as for a FAT32 card: only all of them, with the right sizes, become one
    for (int i = 0; i < bg3_game_file_count; i++) {
        const GameFile *f = &bg3_game_files[i];
        if (f->size <= 0xffffffff) continue;
        char p[600];
        const int last = (int)(f->size / BIG_PART), before = g_marks;
        CHECK(!unlink(at(f->path)));
        for (int n = 0; n < last; n++) snprintf(p, sizeof p, "%s/%02d", f->path, n), put(p, BIG_PART);
        CHECK(!game_look(dir, &l) && l.missing == 1 && l.too_large == 1 && l.first == f->path);
        snprintf(p, sizeof p, "%s/%02d", f->path, last), put(p, f->size % BIG_PART - 1);
        CHECK(!game_look(dir, &l) && l.missing == 1);
        put(p, f->size % BIG_PART);
        snprintf(p, sizeof p, "%s/%02d", f->path, last + 1), put(p, 1);
        CHECK(!game_look(dir, &l) && l.missing == 1 && g_marks == before);
        CHECK(!unlink(at(p)));
        CHECK(game_look(dir, &l) && g_marks == before + 1 && l.joined == 1);
        CHECK(game_look(dir, &l) && g_marks == before + 1 && !l.joined);
    }
    CHECK(g_marks == 4);
    languages();
    // clearing takes the parts and what a Mac adds, and nothing else
    put("x/00", 5), put("x/01", 5), put("x/._00", 5), put("x/.DS_Store", 5), put("y/00", 5), put("y/mine", 5), put("z", 5);
    char x[700];
    CHECK(big_file_clear(strcpy(x, at("x"))) && access(x, F_OK));
    CHECK(!big_file_clear(strcpy(x, at("y"))) && !access(at("y/mine"), F_OK));
    CHECK(!big_file_clear(strcpy(x, at("z"))) && !access(x, F_OK) && !big_file_clear(strcpy(x, at("none"))));
    char cmd[100];
    snprintf(cmd, sizeof cmd, "rm -r %s", dir);
    CHECK(!system(cmd));
    puts("game_files_test: ok");
    return 0;
}
