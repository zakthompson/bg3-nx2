// See options.h.
#include "options.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// What each costs was measured on a walk through Act 3 (README.md, "What the options cost").
const Option bg3_options[] = {
    // After the / in the first is what main.c has for docked; BG3_RENDER_DOCKED replaces that part.
    {"Resolution in handheld mode", {{"480p", NULL, ""},
                                     {"360p to 480p", "BG3_RENDER_SIZE=2,1,0:28/0,4:27", "By the load: softer, more even"},
                                     {"600p", "BG3_RENDER_SIZE=4:28/0,4:27", "Sharpest, about 27 frames in cities instead of 30"}}},
    {"Resolution when docked", {{"480p to 600p", NULL, "By the load"},
                                {"480p", "BG3_RENDER_DOCKED=0:27", "Softer, always the same"},
                                {"600p", "BG3_RENDER_DOCKED=4:27", "Sharpest, less even in busy places"}}},
    // The two in the middle take the place of the game's FSR 2, so that has to be chosen in the game (runtime/src/upscale.c).
    {"Upscaling", {{"FSR 2", NULL, "Smooth edges, more detail"},
                   {"FSR 3.1", "BG3_UPSCALER=2|BG3_UPSCALE=fsr3", "Newer, about the same work. New here: please report what looks wrong"},
                   {"Arm ASR", "BG3_UPSCALER=2|BG3_UPSCALE=asr", "Like FSR 2, a little less work. New here: please report what looks wrong"},
                   {"FSR 1", "BG3_UPSCALER=1", "Rougher edges, less work for the graphics chip; 554p instead of 600p"}}},
    // 60 is what the pacer in vk_bridge.c allows at most; bg3_buffer_holds lets go of the screen's rate from there on.
    {"Frame rate", {{"Held at 30", NULL, "24 in conversations"}, {"Not held", "BG3_FPS_CAP=60", "Up to 60, but uneven"}}},
    {"Sun shadows", {{"Near", NULL, ""}, {"Far", "BG3_SUN_CASCADES=4", "Shadows into the distance, less even outdoors"}}},
    {"Shade in corners", {{"In conversations", NULL, ""}, {"Always", "BG3_CORNERS=1", "Softer shadows, less even in large battles"}}},
    {"Distant characters", {{"Move less often", NULL, ""}, {"Always move", "BG3_PEOPLE_RATE=0", "Slower in large battles"},
                            {"Hidden sooner", "BG3_PEOPLE_DISTANCE=20", "Beyond 20 m, not 30; steadier in cities"}}},
    // Normal is 1100 MHz. Docked it always runs at 1523 (BG3_DOCKED_MHZ). What the steps are: platform/os/clock_plan.h
    {"Processor speed (handheld only)", {{"Normal", NULL, ""}, {"Higher", "BG3_CPU_MHZ=1200", "Steadier in cities; warmer, shorter battery life"},
                                         {"Highest", "BG3_CPU_MHZ=1300", "Steadiest; warmest, shortest battery life"}}},
    // main.c shows it by itself as long as we measure; for a release its default has to go.
    {"Frame counter", {{"Off", NULL, ""}, {"On", "BG3_SHOW_FPS=1", ""}}},
};
const int bg3_option_count = sizeof bg3_options / sizeof *bg3_options;

enum { LONGEST = 1024 };
typedef struct { char name[64], value[LONGEST]; } Line;

int options_choices(const Option *o) {
    int n = 0;
    while (n < CHOICES_MAX && o->choice[n].label) n++;
    return n;
}
// One "NAME=value" out of a line or a list; returns where the next begins, NULL when there is none
static const char *one(const char *s, Line *l) {
    if (!s || !*s) return NULL;
    const size_t all = strcspn(s, "|\r\n"), name = strcspn(s, "=|\r\n");
    l->name[0] = l->value[0] = 0;
    if (name < all && name < sizeof l->name && all - name - 1 < sizeof l->value)
        snprintf(l->name, sizeof l->name, "%.*s", (int)name, s), snprintf(l->value, sizeof l->value, "%.*s", (int)(all - name - 1), s + name + 1);
    return s + all + (s[all] == '|');
}
static int sets(const Option *o, const char *name) { // whether any choice of this option sets it
    Line l;
    for (int c = 0; c < options_choices(o); c++)
        for (const char *s = o->choice[c].settings; (s = one(s, &l));)
            if (!strcmp(l.name, name)) return 1;
    return 0;
}
static int belongs(const char *name) {
    for (int i = 0; i < bg3_option_count; i++)
        if (sets(&bg3_options[i], name)) return 1;
    return 0;
}
static int has(const char *text, const char *name, const char *value) { // the last line with that name counts, as for the game
    Line l;
    int is = 0;
    for (const char *s = text; s && *s; s += strcspn(s, "\n"), s += *s == '\n') {
        one(s, &l);
        if (l.name[0] && !strcmp(l.name, name)) is = !strcmp(l.value, value);
    }
    return is;
}
static char *whole(const char *path) { // "" when there is none, NULL when it can't be read
    FILE *f = fopen(path, "rb");
    if (!f) return calloc(1, 1);
    char *text = NULL;
    long n = -1;
    if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) >= 0 && !fseek(f, 0, SEEK_SET) && (text = calloc(1, (size_t)n + 1)) && fread(text, 1, (size_t)n, f) != (size_t)n) free(text), text = NULL;
    fclose(f);
    return text;
}
void options_read(const char *path, int picked[OPTIONS_MAX]) {
    memset(picked, 0, OPTIONS_MAX * sizeof *picked);
    char aside[512];
    if (access(path, F_OK) && snprintf(aside, sizeof aside, "%s.new", path) < (int)sizeof aside) rename(aside, path); // the last writing broke off just before its end
    char *text = whole(path);
    for (int i = 0; text && i < bg3_option_count; i++)
        for (int c = 1; c < options_choices(&bg3_options[i]) && !picked[i]; c++) {
            Line l;
            int all = 1;
            for (const char *s = bg3_options[i].choice[c].settings; (s = one(s, &l));) all &= has(text, l.name, l.value);
            if (all) picked[i] = c;
        }
    free(text);
}
int options_write(const char *path, const int picked[OPTIONS_MAX]) {
    char *text = whole(path), aside[512];
    if (!text) return -1;
    if (snprintf(aside, sizeof aside, "%s.new", path) >= (int)sizeof aside) return free(text), -1;
    FILE *f = fopen(aside, "wb");
    if (!f) return free(text), -1;
    Line l;
    for (const char *s = text; *s;) {
        const size_t n = strcspn(s, "\n");
        one(s, &l);
        if (!l.name[0] || !belongs(l.name)) fprintf(f, "%.*s\n", (int)n, s);
        s += n + (s[n] == '\n');
    }
    for (int i = 0; i < bg3_option_count; i++) {
        const int c = picked[i] > 0 && picked[i] < options_choices(&bg3_options[i]) ? picked[i] : 0;
        for (const char *s = bg3_options[i].choice[c].settings; (s = one(s, &l));) fprintf(f, "%s=%s\n", l.name, l.value);
    }
    free(text);
    const int bad = ferror(f) | fflush(f) | fsync(fileno(f));
    if (fclose(f) || bad) return unlink(aside), -1;
    // The console's file system doesn't replace a file by renaming; then the old one goes first, and .new is whole by then.
    if (rename(aside, path) && (unlink(path), rename(aside, path))) return -1;
    return 0;
}
