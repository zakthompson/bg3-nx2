// The folders for logs: numbered on, the oldest go, nothing else does.
#include "../platform/os/log_folder.c"
#define CHECK(x) do { if (!(x)) { printf("log_folder_test: line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static char root[] = "/tmp/bg3-logs-XXXXXX", path[600];
static const char *in(const char *name) { return snprintf(path, sizeof path, "%s/%s", root, name), path; }
static void put(const char *name) { FILE *f = fopen(in(name), "w"); CHECK(f); fclose(f); }
static int there(const char *name) { return !access(in(name), F_OK); }
int main(void) {
    CHECK(mkdtemp(root));
    char out[300], tiny[8];
    CHECK(log_folder_new(root, 0, out, sizeof out) == 1 && log_folder_new(root, 0, out, sizeof out) == 2 && !strcmp(out, in("2")));
    CHECK(!log_folder_new(root, 0, tiny, sizeof tiny) && !log_folder_new("/nowhere/logs", 3, out, sizeof out));
    // A gap isn't filled: the highest number is the newest
    mkdir(in("40"), 0777), put("1/bg3.txt"), put("1/stuck.txt"), put("2/bg3.txt"), put("40/bg3.txt");
    // Not ours: other names, a file with a number, a folder with another one in it
    mkdir(in("mine"), 0777), mkdir(in("007"), 0777), mkdir(in("3 copy"), 0777), put("5"), mkdir(in("6"), 0777), mkdir(in("6/kept"), 0777), put("6/kept/file");
    CHECK(log_folder_new(root, 0, out, sizeof out) == 41 && there("1/bg3.txt")); // all stay
    CHECK(log_folder_new(root, 3, out, sizeof out) == 42 && !there("1") && !there("2") && there("40/bg3.txt") && there("41") && there("42"));
    CHECK(there("mine") && there("007") && there("3 copy") && there("5") && there("6/kept/file"));
    CHECK(log_folder_new(root, 3, out, sizeof out) == 43 && !there("40") && there("41"));
    CHECK(log_folder_new(root, 1, out, sizeof out) == 44 && !there("43") && there("44"));
    // Many old ones: some at each start, all in the end
    char name[16];
    for (int i = 100; i < 135; i++) snprintf(name, sizeof name, "%d", i), mkdir(in(name), 0777);
    for (int i = 0; i < 6; i++) CHECK(log_folder_new(root, 2, out, sizeof out) == 135 + i && there("139") == (i >= 4));
    for (int i = 100; i < 139; i++) {
        snprintf(name, sizeof name, "%d", i);
        CHECK(!there(name));
    }
    char command[400];
    snprintf(command, sizeof command, "rm -r '%s'", root);
    CHECK(!system(command));
    puts("log_folder_test: ok");
}
