// Names with letters outside ASCII lie on the card in plain letters and come back just as they were; all others stay untouched.
#include "../platform/os/card_names.c"
#include <stdio.h>
static int bad;
#define CHECK(x) do { if (!(x)) printf("card_names_test: line %d: %s\n", __LINE__, #x), bad++; } while (0)
static const char *to(const char *s) { static char o[4][1024]; static int i; return card_path(s, o[i = (i + 1) % 4], 1024); }
static bool there_and_back(const char *name) {
    char card[1024], back[1024];
    const char *c = card_path(name, card, sizeof card);
    if (!c || strlen(c) >= NAME || !plain(c, strlen(c)) || strpbrk(c, "\\:*?\"<>|")) return false;
    strcpy(back, c), card_name_read(back, NULL);
    return !strcmp(back, name);
}
int main(void) {
    const char *own = "sdmc:/bg3-nx2/user/Larian Studios/Baldur's Gate 3/PlayerProfiles/Public/Savegames/Story/Astarion-32512691156__A Nautiloid in Hell - 0h 05m/A Nautiloid in Hell - 0h 05m.lsv";
    CHECK(to(own) == own && !to(NULL)); // nothing to do: not even copied
    CHECK(!strcmp(to("Zoë-1"), "Zo%bv%-1") && !strcmp(to("sdmc:/a/Zoë-1__é/é.lsv"), "sdmc:/a/Zo%bv%-1__%bt%/%=%.lsv"));
    static const char *const same[] = {"", "a", "100%", "50% of 100%", "%", "%%", "%%%", "%ab", "%AN%", "%Az%", "%a%", "%=%.lsv", "a%%b", "Zoë-1__QuickSave_3", "Éa-1__ß", "아스타리온-1", "阿斯代伦-1__地狱中的鹦鹉螺 - 0小时06分",
        "アスタリオン-4831126181121__地獄のノーチロイド - 0時間06分.lsv", "Астаріон-1__Ґанок, 100% – «так»", "%ë%", "ë%an%", "😀", "%%an%%", "%an%", "%%%%an%%%%", "Zo%an%-1", "Zo%%an%%-1"};
    for (size_t i = 0; i < sizeof same / sizeof *same; i++) if (!there_and_back(same[i])) printf("%s -> %s\n", same[i], to(same[i])), bad++;
    for (size_t i = 0; i < sizeof same / sizeof *same; i++) for (size_t k = 0; k < i; k++) CHECK(strcmp(to(same[i]), to(same[k]))); // no two become one
    for (size_t i = 0; i < 10; i++) CHECK(to(same[i]) == same[i] || !strcmp(to(same[i]), same[i])); // what somebody has called so stays so
    for (uint32_t c = 0x80; c < 0x110000; c++) { // every letter, by itself and between others
        char t[16] = "x"; size_t n = 1;
        if (c >= 0xd800 && c < 0xe000) continue;
        n += put_letter(t + n, c), t[n++] = 'y', n += put_letter(t + n, c), n += put_letter(t + n, c), t[n] = 0;
        if (n < sizeof t && !there_and_back(t)) { printf("letter %x\n", c), bad++; break; }
    }
    uint32_t r = 1; // and names that look as if they were ours
    for (int i = 0; i < 2000000; i++) {
        char t[12]; int n = 0;
        for (int w = (r = r * 1103515245 + 12345) >> 16 & 7; n <= w; n++) t[n] = "%%%a=n%."[(r = r * 1103515245 + 12345) >> 16 & 7];
        t[n] = 0;
        if (!there_and_back(t)) { printf("%s -> %s\n", t, to(t)), bad++; break; }
    }
    // the file in a save's folder
    static const char *const in[][3] = {{"Zoë-1__Höhle", "Höhle.lsv", "%=%.lsv"}, {"Zoë-1__Höhle", "Höhle.WebP.part", "%=%.WebP.part"}, {"Zoë-1__Höhle", "Höhl.lsv", NULL}, {"Zoë-1__Höhle", "Höhle", NULL}, {"Zoë-1__Höhle", "%=%.lsv", "%%=%%.lsv"},
        {"Zoë-1__Hohle", "%=%.lsv", "%=%.lsv"}, {"Zoë-1__Hohle", "Hohle.lsv", "Hohle.lsv"}, {"Zoë-1__a__ö", "ö.lsv", "%=%.lsv"}, {"Zoë-1__a__ö", "a__ö.lsv", NULL}, {"Zoë-1__Höhle", "Höhle.é", NULL}, {"Höhle", "Höhle.lsv", NULL}, {"__ö", "ö.%", NULL}};
    for (size_t i = 0; i < sizeof in / sizeof *in; i++) {
        char p[600], back[300];
        snprintf(p, sizeof p, "x/%s/%s", in[i][0], in[i][1]);
        const char *c = strrchr(to(p), '/') + 1;
        CHECK(!in[i][2] || !strcmp(c, in[i][2])); CHECK(in[i][2] || strncmp(c, "%=%", 3));
        strcpy(back, c), card_name_read(back, in[i][0]); CHECK(!strcmp(back, in[i][1]));
    }
    // the longest that a save may be called, with the console's longest path
    const char *jp = "sdmc:/bg3-nx2/user/Larian Studios/Baldur's Gate 3/PlayerProfiles/Public/Savegames/Story/アスタリオン-4831126181121__地獄のノーチロイド - 0時間06分/地獄のノーチロイド - 0時間06分.lsv";
    CHECK(strlen(to(jp)) - 5 == 175);
    char t[600]; // a card's name has 255 characters
    for (int i = 0; i < 120; i++) memcpy(t + 2 * i, "я", 2);
    t[240] = 0; CHECK(there_and_back(t));
    for (int i = 0; i < 130; i++) memcpy(t + 2 * i, "я", 2);
    t[260] = 0; CHECK(!to(t) && errno == ENAMETOOLONG);
    memset(t, 'a', 255), t[255] = 0; CHECK(to(t) == t);
    char small[8]; CHECK(!card_path("яя/яя", small, sizeof small));
    CHECK(!to("a/\xff\xfe"));
    // names that nobody would give: a card's that means more than it may, and a file's that is too long
    t[0] = '%'; for (int i = 0; i < 84; i++) memcpy(t + 1 + 3 * i, "@zz", 3);
    strcpy(t + 253, "%"); CHECK(to(t) == t || !strcmp(to(t), t)); char crafted[NAME]; strcpy(crafted, t), card_name_read(crafted, NULL); CHECK(!strcmp(crafted, t));
    strcpy(t, "x/Zoë-1__Höhle/Höhle."); size_t e = strlen(t); memset(t + e, 'a', 300), t[e + 300] = 0; CHECK(!to(t) && errno == ENAMETOOLONG);
    // one file is one file, however its path is written
    CHECK(!strcmp(to("x/Zoë-1__é//é.lsv"), "x/Zo%bv%-1__%bt%//%=%.lsv") && !strcmp(to("x/Zoë-1__é/./é.lsv"), "x/Zo%bv%-1__%bt%/./%=%.lsv"));
    puts(bad ? "failed" : "ok"); return bad != 0;
}
