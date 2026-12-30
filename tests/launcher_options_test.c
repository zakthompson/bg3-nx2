// The launcher's options and settings.txt: what is written is read back, foreign lines stay, defaults write nothing.
#include "../launcher/options.c"

#define CHECK(x) do { if (!(x)) { printf("launcher_options_test: line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static char path[] = "/tmp/bg3-options-XXXXXX";
static void put(const char *s) { FILE *f = fopen(path, "wb"); fputs(s, f), fclose(f); }
static int is(const char *s) { char *t = whole(path); const int same = !strcmp(t, s); return free(t), same; }

int main(void) {
    CHECK(mkstemp(path) >= 0 && bg3_option_count <= OPTIONS_MAX);
    int p[OPTIONS_MAX], q[OPTIONS_MAX];
    unlink(path);
    options_read(path, p); // no file
    for (int i = 0; i < OPTIONS_MAX; i++) CHECK(!p[i]);
    CHECK(!options_write(path, p) && is(""));
    // The table itself: the first choice sets nothing, the others do; no two options share a name
    for (int i = 0; i < bg3_option_count; i++) {
        CHECK(options_choices(&bg3_options[i]) >= 2 && !bg3_options[i].choice[0].settings);
        for (int c = 1; c < options_choices(&bg3_options[i]); c++) {
            Line l;
            CHECK(bg3_options[i].choice[c].settings && bg3_options[i].choice[c].cost);
            for (const char *s = bg3_options[i].choice[c].settings; (s = one(s, &l));) {
                CHECK(!strncmp(l.name, "BG3_", 4) && l.value[0]);
                for (int k = 0; k < bg3_option_count; k++) CHECK((k == i) == sets(&bg3_options[k], l.name));
            }
        }
    }
    // Every combination comes back, with foreign lines before, between and without a line's end
    put("# mine\nBG3_ARGS=-continueGame\r\n\nBG3_RENDER_SIZE=2:28\nMY=a|b");
    int combinations = 1;
    for (int i = 0; i < bg3_option_count; i++) combinations *= options_choices(&bg3_options[i]);
    for (int n = 0; n < combinations; n++) {
        memset(p, 0, sizeof p);
        for (int i = 0, k = n; i < bg3_option_count; k /= options_choices(&bg3_options[i]), i++) p[i] = k % options_choices(&bg3_options[i]);
        CHECK(!options_write(path, p));
        options_read(path, q);
        CHECK(!memcmp(p, q, sizeof p));
    }
    memset(p, 0, sizeof p);
    CHECK(!options_write(path, p));
    CHECK(is("# mine\nBG3_ARGS=-continueGame\r\n\nMY=a|b\n"));
    // A value of the player's own is no choice of ours; the last line counts; choices that don't exist are the default
    put("BG3_RENDER_SIZE=1:20\n"), options_read(path, q);
    CHECK(!q[0]);
    put("BG3_RENDER_SIZE=2,1,0:28/0,4:27\n"), options_read(path, q); // what an older launcher wrote for a choice that is gone
    CHECK(!q[0]);
    put("BG3_RENDER_SIZE=0:28\nBG3_RENDER_SIZE=600:28/480,540,600,660,720:27\n"), options_read(path, q);
    CHECK(q[0] == 3);
    p[0] = 99;
    CHECK(!options_write(path, p) && is(""));
    // It broke off between taking the old file away and putting the new one in its place
    char aside[64];
    snprintf(aside, sizeof aside, "%s.new", path);
    put("BG3_RENDER_SIZE=600:28/480,540,600,660,720:27\n");
    CHECK(!rename(path, aside));
    options_read(path, q);
    CHECK(q[0] == 3 && is("BG3_RENDER_SIZE=600:28/480,540,600,660,720:27\n") && access(aside, F_OK));
    // Choices that are gone are taken out at the start; the player's others, foreign lines and values of the player's own stay
    put("BG3_CPU_MHZ=1300\nBG3_RENDER_DOCKED=4:27\r\nMY=a\nBG3_PEOPLE_DISTANCE=20\nBG3_RENDER_SIZE=4:28/0,4:27\nBG3_SHOW_FPS=1"), options_read(path, q);
    CHECK(!options_tidy(path) && is("MY=a\nBG3_CPU_MHZ=1300\nBG3_SHOW_FPS=1\n"));
    options_read(path, p);
    CHECK(!memcmp(p, q, sizeof p));
    const char *own = "BG3_RENDER_SIZE=4:28/0,4:270\nBG3_PEOPLE_DISTANCE=25\nBG3_SHOW_FPS=1";
    put(own);
    CHECK(!options_tidy(path) && is(own));
    unlink(path);
    CHECK(!options_tidy(path) && access(path, F_OK)); // no file, and none made
    // Where nothing can be written the old file stays
    put("A=1\n");
    CHECK(options_write("/nowhere/settings.txt", p) == -1 && is("A=1\n"));
    unlink(path);
    printf("launcher_options_test: ok, %d combinations\n", combinations);
}
