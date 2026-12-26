// The list of starts: the file that goes to the console, and an untidy one.
#include "../platform/os/starts.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    Start s[STARTS_MAX];
    assert(starts_read("platform/switch2/settings/starts.txt", s) == 16);
    assert(!strcmp(s[0].title, "1. Act 3") && !strcmp(s[15].title, "Main menu") && !*s[15].settings);
    starts_use(&s[15]);
    assert(!getenv("BG3_ARGS") && !getenv("BG3_FPS_CAP"));
    starts_use(&s[1]); // nothing may be cut off
    assert(!strcmp(getenv("BG3_USER"), "act3") && !strcmp(getenv("BG3_PROFILE"), "2000") && !strcmp(getenv("BG3_SETTINGS"), "TextureDetail=3 TerrainTextureDetail=3 DynamicCrowds=0"));
    starts_use(&s[6]);
    assert(!strcmp(getenv("BG3_AB"), "cloth/people/reach/boxes/mesh/empty/tree:3") && !strcmp(getenv("BG3_SUN_REACH"), "40") && !strcmp(getenv("BG3_CLOTH_RATE"), "6:2,15:4,25:10") && !strcmp(getenv("BG3_SHADOW_PARTS"), "5") && !strcmp(getenv("BG3_SETTINGS"), "TextureDetail=3 TerrainTextureDetail=3 DynamicCrowds=0"));
    unsetenv("BG3_PROFILE");
    starts_use(&s[10]);
    assert(!getenv("BG3_PROFILE") && !strcmp(getenv("BG3_TREE_RATE"), "4") && !strcmp(getenv("BG3_QUICK_BOXES"), "1") && !strcmp(getenv("BG3_QUICK_BIND"), "1") && !strcmp(getenv("BG3_SERVER_US"), "150000"));
    starts_use(&s[11]);
    assert(!strcmp(getenv("BG3_PREFER"), "GameThread,main,WT/High/WT_0,WT/High/WT_1,WT/High/WT_2,WT/High/WT_3") && !strcmp(getenv("BG3_AB"), "prefer:3") && !getenv("BG3_CPU_TEST"));
    starts_use(&s[12]);
    assert(!strcmp(getenv("BG3_PREFER_GUARD"), "0") && !strcmp(getenv("BG3_FPS_CAP"), "30"));
    starts_use(&s[13]);
    assert(!strcmp(getenv("BG3_QUICK_LOADS"), "1") && !strcmp(getenv("BG3_AB"), "nothing:3") && !strcmp(getenv("BG3_FPS_CAP"), "30") && // the end of the longest line
            !strcmp(getenv("BG3_TILE_CACHE_MB"), "128") && !strcmp(getenv("BG3_CLOTH_RATE"), "6:2,15:4,25:10"));
    starts_use(&s[14]);
    assert(!strcmp(getenv("BG3_TURNS"), "2") && !strcmp(getenv("BG3_SETTINGS"), "TextureDetail=3 TerrainTextureDetail=3 DynamicCrowds=0"));
    starts_use(&s[2]);
    assert(!strcmp(getenv("BG3_ARGS"), "-continueGame") && !strcmp(getenv("BG3_FPS_CAP"), "30"));

    char path[] = "/tmp/starts_test.XXXXXX";
    FILE *f = fdopen(mkstemp(path), "w");
    fputs("\r\n# no | X=1\r\n  One \t| A_1 = | =5 | A_2=x y=z \r\n|B=1\r\n", f);
    for (int i = 0; i < 40; i++) fprintf(f, "more %d\n", i);
    fclose(f);
    assert(starts_read(path, s) == STARTS_MAX);
    assert(!strcmp(s[0].title, "One") && !strcmp(s[1].title, "more 0"));
    starts_use(&s[0]);
    assert(!strcmp(getenv("A_2"), "x y=z"));
    unlink(path);
    assert(starts_read(path, s) == 0);
    puts("ok");
}
