// The list of starts: the file that goes to the console, and an untidy one.
#include "../platform/os/starts.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    Start s[STARTS_MAX];
    assert(starts_read("platform/switch2/settings/starts.txt", s) == 3);
    assert(!strcmp(s[0].title, "Last save (FSR 2)") && !strcmp(s[2].title, "Main menu") && !*s[2].settings);
    starts_use(&s[2]);
    assert(!getenv("BG3_ARGS") && !getenv("BG3_SETTINGS"));
    starts_use(&s[1]);
    assert(!strcmp(getenv("BG3_ARGS"), "-continueGame") && !strcmp(getenv("BG3_SETTINGS"), "ResolutionUpscaleType=0"));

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
