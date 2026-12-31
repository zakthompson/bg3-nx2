// See language.h. Depots, manifests and sizes are Steam's for Linux, game version 4.1.1.7854485.
#include "language.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define L "Data/Localization/"
const Language bg3_languages[] = {
    {"English", "", "English", 0, 0, {{0}}},
    {"Brazilian Portuguese", "Português, Brasil", "BrazilianPortuguese", 2378518, 7212152489944764740, {{L "BrazilianPortuguese/BrazilianPortuguese.pak", 14296642}}},
    {"Chinese, Simplified", "简体中文", "Chinese", 2378509, 5181006796769475075, {{L "Chinese/Chinese.pak", 14325525}, {L "Chinese/ChineseData.pak", 10159784}}},
    {"Chinese, Traditional", "繁體中文", "ChineseTraditional", 2378511, 5414521376271634252, {{L "ChineseTraditional/ChineseTraditional.pak", 14349409}, {L "ChineseTraditional/ChineseTraditionalData.pak", 18610794}}},
    {"French", "Français", "French", 2378504, 3132155349980417532, {{L "French/French.pak", 16028781}}},
    {"German", "Deutsch", "German", 2378505, 3447218534656765741, {{L "German/German.pak", 14500316}}},
    {"Italian", "Italiano", "Italian", 2378506, 7923601365835977537, {{L "Italian/Italian.pak", 15511016}}},
    {"Japanese", "日本語", "Japanese", 2378514, 8322345182061807751, {{L "Japanese/Japanese.pak", 15495505}, {L "Japanese/JapaneseData.pak", 5642152}}},
    {"Korean", "한국어", "Korean", 2378515, 595166872000450002, {{L "Korean/Korean.pak", 14374137}, {L "Korean/KoreanData.pak", 6078632}}},
    {"Polish", "Polski", "Polish", 2378507, 7628336154768400390, {{L "Polish/Polish.pak", 15734061}}},
    {"Russian", "Русский", "Russian", 2378508, 4467612452786687498, {{L "Russian/Russian.pak", 17066866}}},
    {"Spanish", "Español", "Spanish", 2378512, 8954343453077147435, {{L "Spanish/Spanish.pak", 14630111}}},
    {"Spanish, Latin America", "Español, Latinoamérica", "LatinSpanish", 2378517, 6648954009968723469, {{L "LatinSpanish/LatinSpanish.pak", 14578983}}},
    {"Turkish", "Türkçe", "Turkish", 2378513, 6484664793776716467, {{L "Turkish/Turkish.pak", 13752004}}},
    {"Ukrainian", "Українська", "Ukrainian", 2378516, 561864979097566442, {{L "Ukrainian/Ukrainian.pak", 16293215}}},
};
#undef L
const int bg3_language_count = sizeof bg3_languages / sizeof *bg3_languages;

int language_files(const Language *l) { return !l->files[0].path ? 0 : l->files[1].path ? 2 : 1; }
bool language_there(const char *game, int language) {
    if (language < 0 || language >= bg3_language_count) return false;
    const Language *l = &bg3_languages[language];
    for (int i = 0; i < language_files(l); i++) {
        char path[700];
        struct stat st;
        if (snprintf(path, sizeof path, "%s/%s", game, l->files[i].path) >= (int)sizeof path || stat(path, &st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size != l->files[i].size) return false;
    }
    return true;
}
enum { TEXT_MOST = 4096 };
// The file, and in it the name: value="…" in the attribute with id="Value", which comes after the one with "Language"
static size_t read_it(const char *path, char text[TEXT_MOST], char **name, size_t *length) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const size_t n = fread(text, 1, TEXT_MOST, f);
    if (fclose(f) || n == TEXT_MOST) return 0;
    text[n] = 0;
    char *s = strstr(text, "value=\"Language\""), *end;
    if (!s || !(s = strstr(s, "id=\"Value\"")) || !(end = strchr(s, '>')) || !(s = strstr(s, "value=\"")) || s > end) return 0;
    *name = s += strlen("value=\""), end = strchr(s, '"');
    return end ? *length = (size_t)(end - s), n : 0;
}
int language_now(const char *game) {
    char path[700], text[TEXT_MOST], *name;
    size_t length;
    if (snprintf(path, sizeof path, "%s/" LANGUAGE_FILE, game) >= (int)sizeof path || !read_it(path, text, &name, &length)) return -1;
    for (int i = 0; i < bg3_language_count; i++)
        if (strlen(bg3_languages[i].in_game) == length && !strncmp(name, bg3_languages[i].in_game, length)) return i;
    return -1;
}
bool language_set(const char *game, int language) {
    char path[700], aside[700], text[TEXT_MOST], *name;
    size_t length, n;
    if (language < 0 || language >= bg3_language_count || snprintf(path, sizeof path, "%s/" LANGUAGE_FILE, game) >= (int)sizeof path) return false;
    if (!(n = read_it(path, text, &name, &length)) || snprintf(aside, sizeof aside, "%s.new", path) >= (int)sizeof aside) return false;
    FILE *f = fopen(aside, "wb");
    if (!f) return false;
    const char *rest = name + length;
    fwrite(text, 1, (size_t)(name - text), f), fputs(bg3_languages[language].in_game, f), fwrite(rest, 1, n - (size_t)(rest - text), f);
    const int bad = ferror(f) | fflush(f) | fsync(fileno(f));
    if (fclose(f) || bad) return unlink(aside), false;
    if (!rename(aside, path) || (!unlink(path) && !rename(aside, path))) return true; // the console doesn't rename over a file that is there
    return false;
}
