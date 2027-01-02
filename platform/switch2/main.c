// The console program. Each start makes a new folder sdmc:/bg3-nx2/logs/<number>, with everything it prints in bg3.txt and
// a picture of the screen every 20 s.
//
//   sdmc:/bg3-nx2/game/bin, game/Data   the Linux version of the game
//   sdmc:/bg3-nx2/bg3.nxi               its translated code
//   sdmc:/bg3-nx2/models.bin            orders of models' triangles that were worked out earlier (order_cache.h)
//   sdmc:/bg3-nx2/user                  saves and settings; user-<name> with BG3_USER=<name>
#include "../os/log_folder.h"
#include "../os/version.h"
#include "../os/small_textures.h"
#include "../os/save_sender.h"
#include "../os/blocks.h"
#include "bg3_cpu.h"
#include "switch2.h"
#include "../os/pieces.h"
#include "../os/first_settings.h"
#include "../os/card_names.h"
#include "../os/temp_saves.h"
#include "../os/os.h"
#include "../os/starts.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include <switch.h>

#define ROOT "/bg3-nx2" // without "sdmc:", as the game expects paths to start with a slash
extern char g_bg3_nxi_path[512];
const char *bg3_thread_name(void);
void bg3_print_stack(const Bg3ThreadState *ts, uint64_t sp);
u32 __nx_applet_exit_mode = 0;
// The loader stays attached as a debugger, and by default a fault then ends the program without the handler below.
u32 __nx_exception_ignoredebug = 1;
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;

// After a crash: say where, in the game's own addresses. The log is synced, because nothing runs after this.
// The system hasn't called this once so far, and the FF7 port saw the same; what it noted itself is read at the next start (error_reports.c).
void __libnx_exception_handler(ThreadExceptionDump *d) {
    switch2_clock_end();
    size_t off = 0;
    uint64_t fn = w64_jit_lookup_host_pc(d->pc.x, &off);
    Bg3ThreadState *ts = bg3_current_thread();
    fprintf(stderr, "\n[crash] error 0x%x at address 0x%lx, thread %s\n", d->error_desc, d->far.x, bg3_thread_name());
    fprintf(stderr, "[crash] pc 0x%lx: game function 0x%lx + 0x%zx of translated code\n", d->pc.x, fn, off);
    static const char *const name[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
    for (int i = 0; i < 16; i++) fprintf(stderr, "  %-3s %016lx%s", name[i], fn ? d->cpu_gprs[i].x : ts ? ts->cpu.r[i] : 0, i % 4 == 3 ? "\n" : "");
    if (!fn && ts) {
        const char *import = bg3_tramp_name(ts->cpu.rip);
        fprintf(stderr, "[crash] in host code (lr 0x%lx); last import %s\n", d->lr.x, import ? import : "unknown");
    }
    switch2_log_flush(); // the next part reads a file, and could wait for ever if this thread was doing that
    if (ts) bg3_print_stack(ts, fn ? d->cpu_gprs[4].x : ts->cpu.r[R_RSP]);
    switch2_log_flush();
}
// For whoever reads the log of somebody else's console
static void about_this_console(void) {
    const u32 v = hosversionGet();
    char when[32] = "?";
    const time_t now = time(NULL);
    struct tm at;
    if (gmtime_r(&now, &at)) strftime(when, sizeof when, "%F %T", &at);
    struct statvfs card;
    const double free = statvfs("sdmc:/", &card) ? -1 : (double)card.f_bavail * (double)card.f_frsize / 1e9;
    fprintf(stderr, "[main] started %s UTC; system %u.%u.%u, %s, %.1f GB free on the card\n", when, HOSVER_MAJOR(v), HOSVER_MINOR(v), HOSVER_MICRO(v),
            appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld", free);
}
// The C library's would end the program without a word.
void abort(void) {
    __builtin_trap(); // to the above
}

// Lines like BG3_CPUS=8 in settings.txt become environment variables, for experiments without a new build. After it come
// the settings of the start that the player chose.
static void read_settings(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    fprintf(stderr, "[main] settings from %s\n", path);
    char line[256];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *value = strchr(line, '=');
        if (line[0] == '#' || !value || value == line) continue;
        *value++ = 0;
        setenv(line, value, 1);
        fprintf(stderr, "[main] setting %s=%s\n", line, value);
    }
    fclose(f);
}
// Text on the screen, through stdout, until the game draws. Afterwards stdout has to go back to where it was, as what is
// printed there would be drawn on a screen that is no longer ours.
const devoptab_t *__nx_get_console_dotab(void);
static const devoptab_t *g_stdout;
static void open_text(PadState *pad) {
    g_stdout = devoptab_list[STD_OUT]; // before consoleInit, which changes it the first time
    consoleInit(NULL);
    devoptab_list[STD_OUT] = __nx_get_console_dotab();
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeAny(pad);
    padUpdate(pad); // what is held already isn't a choice
}
static void close_text(void) {
    fflush(stdout);
    devoptab_list[STD_OUT] = g_stdout;
    consoleExit(NULL);
}
// Lets the player choose how to start. A button held while the program starts would be simpler, but the system doesn't
// report one that was down before the program asked for the controllers. Returns NULL to close the program.
static const Start *choose(const Start *starts, int n) {
    PadState pad;
    open_text(&pad);
    int at = 0;
    const Start *chosen = NULL;
    for (bool draw = true; appletMainLoop(); draw = false) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_A) {
            chosen = &starts[at];
            break;
        }
        if (down & HidNpadButton_Plus) break;
        if (down & HidNpadButton_AnyDown) at = (at + 1) % n, draw = true;
        if (down & HidNpadButton_AnyUp) at = (at + n - 1) % n, draw = true;
        if (draw) {
            consoleClear();
            printf("\n  Baldur's Gate 3\n\n\n");
            for (int i = 0; i < n; i++) printf("  %s %s\n\n", i == at ? ">" : " ", starts[i].title);
            printf("\n  Up and down: choose    A: start    +: close\n");
        }
        consoleUpdate(NULL);
        os_sleep_ns(10000000);
    }
    close_text();
    return chosen;
}
// The game didn't start, so nothing else draws on the screen: say so, or it looks as if nothing happened.
static void show_end(const char *log, const char *what) {
    PadState pad;
    open_text(&pad);
    printf("\n  %s\n\n", what);
    printf("  The end of %s:\n\n", log);
    FILE *f = fopen(log, "r");
    char line[256];
    long size = f && !fseek(f, 0, SEEK_END) ? ftell(f) : 0;
    if (f) fseek(f, size > 1500 ? size - 1500 : 0, SEEK_SET);
    while (f && fgets(line, sizeof line, f)) printf("  %s", line);
    if (f) fclose(f);
    printf("\n  Press + to close.\n");
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    close_text();
}
void switch2_big_from(size_t least);
// What a player gets who starts from the launcher (launcher/main_switch2.cpp): what all tests since log 158 have had from their entries in
// starts.txt, the three scenes of the story among them. settings.txt comes first, so the launcher's options win.
extern void (*lx_save_written)(void), (*lx_save_deleted)(const char *path), (*bg3_before_exit)(void);
static void finish_saves(void) { save_sender_finish(40); } // a save of 15 MB takes about 6 s
static void player_defaults(void) {
    static const char *const own[][2] = {
        {"BG3_FPS_CAP", "30"}, {"BG3_BUFFER", "1"}, // held at 30, with one finished picture in reserve
        {"BG3_SHADERS_ONCE", "1"},                   // the game builds all its shaders once, not at every start
        {"BG3_SCENE_FPS", "24"},                     // conversations, whose close-ups are too much for 30
        {"BG3_SERVER_HURRY", "3000"},                // what the player asks for isn't kept waiting by the rare ticks below
        {"BG3_PIECES", "1"},
        {"BG3_SETTINGS", "TextureDetail=3 TerrainTextureDetail=3 DynamicCrowds=0 FSR2Mode=0"}, // Act 3 doesn't fit into the memory with larger textures; mode 0 is 480p until render_size.c chooses
        {"BG3_TILE_CACHE_MB", "128"},
        {"BG3_CLOTH_RATE", "6:2,15:4,25:10"}, {"BG3_PEOPLE_DISTANCE", "30"},
        {"BG3_SUN_REACH", "40"}, {"BG3_SERVER_US", "150000"},
        {"BG3_DOCKED_MHZ", "1523"}, // the highest the console has for games; 40 minutes in Act 3 settle at 57 degrees in the chip (log 555)
        {"BG3_DOCKED_OUTPUT", "1080"}, // a walk through Act 3: 0 of 4259 pictures late, drawn at 540 to 720p (log 592)
        {"BG3_RENDER_SIZE", "480,540,600,660,720:28/480,540,600,660,720:27"}, // as large as the graphics chip has time for, never below 480p (Zak, 2026-12-30)
        {"BG3_BUTTONS", "xbox"}, // as the game's prompts show them (the same day)
        {"BG3_CLOUD", ROOT "/steam.txt"}, // saves go to the Steam cloud, if somebody has signed in
        {"BG3_SHOT_EVERY", "0"}, {"BG3_SHOW_FPS", "0"}, // no pictures for the log, no frame counter
    };
    for (size_t i = 0; i < sizeof own / sizeof *own; i++) setenv(own[i][0], own[i][1], 0);
}
static int whole_memory(void) { // not when the homebrew menu was opened as an applet
    const AppletType t = appletGetAppletType();
    return t == AppletType_Application || t == AppletType_SystemApplication;
}
int main(int argc, char **argv) {
    bool played = argc > 1 && !strcmp(argv[1], "--play"); // from the launcher: no list of starts
    if (!whole_memory()) {
        PadState pad;
        open_text(&pad);
        printf("\n  Baldur's Gate 3 needs the console's whole memory.\n\n  Close the homebrew menu, then hold R while you start any game.\n  The homebrew menu opens in its place, with the memory of a game.\n\n  Press + to close.\n");
        for (; appletMainLoop(); consoleUpdate(NULL)) {
            padUpdate(&pad);
            if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        }
        close_text();
        return 0;
    }
    card_names_start();
    chdir("sdmc:/");
    mkdir(ROOT, 0777);
    mkdir(ROOT "/logs", 0777);
    static Start starts[STARTS_MAX];
    int offered = played ? 0 : starts_read(ROOT "/starts.txt", starts);
    const Start *start = offered ? choose(starts, offered) : NULL;
    if (offered && !start) return 0;
    if (!offered) played = true; // a player without the launcher; the list of starts is for tests
    static char logs[64], text[80];
    if (!log_folder_new(ROOT "/logs", offered ? 0 : 20, logs, sizeof logs)) return 1;
    snprintf(text, sizeof text, "%s/bg3.txt", logs);
    if (!freopen(text, "w", stderr)) return 1;
    setvbuf(stderr, NULL, _IOLBF, 0);
    switch2_log_start();
    snprintf(text, sizeof text, "%s/stuck.txt", logs);
    switch2_stuck_file(text);
    fprintf(stderr, "[main] bg3-nx2 " BG3_VERSION ", build " BG3_BUILD "\n");
    about_this_console();
    read_settings(ROOT "/settings.txt");
    if (start) {
        fprintf(stderr, "[main] chosen: %s\n", start->title);
        starts_use(start);
    }
    if (played) {
        fprintf(stderr, "[main] a player's start, %s\n", argc > 1 ? "from the launcher" : "without the launcher");
        player_defaults();
    }
    if (getenv("BG3_LOG_SOON") && atoi(getenv("BG3_LOG_SOON"))) switch2_log_soon();
    // With memory in pieces (platform/os/pieces.h) it may reserve much and give back what it doesn't use.
    if (pieces_wanted()) {
        setenv("MIMALLOC_ARENA_EAGER_COMMIT", "0", 0), setenv("MIMALLOC_EAGER_COMMIT", "0", 0);
        setenv("MIMALLOC_PURGE_DELAY", "500", 0);
    }
    // The game's allocator. It asks for memory 1 GB at a time, which here is taken at once and in full; so 64 MB (in KB).
    // It also hands back what it doesn't use, which the system can't take in pieces; so not that (-1).
    setenv("MIMALLOC_ARENA_RESERVE", "65536", 0);
    setenv("MIMALLOC_PURGE_DELAY", "-1", 0);
    setenv("BG3_SHOT_DIR", logs, 0);
    setenv("BG3_ORDER_CACHE", ROOT "/models.bin", 0); // made by this program; can be deleted at any time
    setenv("BG3_VK_PROFILE", "2", 0); // for as long as the graphics chip is what holds it back
    setenv("BG3_SHOT_EVERY", "20", 0);
    setenv("BG3_SHOW_FPS", "1", 0); // while we measure
    setenv("BG3_SUN_CASCADES", "2", 0); // of four: the others cost 1.5 million triangles per frame; see tweaks.c
    setenv("BG3_JOINT_WORK", "2000", 0);  // large heaps of bodies with joints: fewer rounds of the solver, 18000 at the helm of the Nautiloid (log 444)
    setenv("BG3_CORNERS", "2", 0);      // shade in corners only close up, in conversations: 1.3 to 1.6 ms of the graphics chip (logs 431, 432)
    setenv("BG3_FAR_SHADOW", "2", 0);   // while that chip has too little time, the sun's far map only every second frame: 1.4 ms (432)
    setenv("BG3_EFFECTS_RATE", "2", 0); // and smoke and fire only for 2x2 pixels at once: 0.7 ms, 1.7 in heavy views (433); 4x4 shows as blocks (435)
    setenv("BG3_HIDE_WORLD", "1", 0);   // the inventory covers the world, which the game draws all the same; see vk_bridge.c
    // Above its budget the game's allocator gives every little thing memory of its own. The graphics chip may cache only large
    // blocks (gpu_cache.c), so a pass could take 28 ms instead of 2. The default is 2048, of which the budget is four fifths.
    setenv("BG3_VRAM_CAP_MB", "3840", 0);
    setenv("BG3_VK_CHIP_ONLY", "1", 0);
    // The cache for streamed textures: the game would take 640 MiB here, because it misjudges how much memory there is (tweaks.c).
    // 384 is what it takes for a graphics card of up to 4 GB.
    setenv("BG3_TILE_CACHE_MB", "384", 0);
    // Graphics memory in blocks of 64 instead of 256 MiB: the last block was often nearly empty (vk_bridge.c, too_large_a_block).
    setenv("BG3_VK_BLOCK_MB", "64", 0);
    // Without these four Act 3 ran out of memory after ten minutes of walking about (log 351); with them it lasted 40 (log 355). The first block for uploads 24 instead of 88 MiB; the game
    // gets no pipeline cache from us, the driver reads shaders from a store of our own on the card (its usual one is shared by all programs, and full); and what that frees outside goes into the game's region.
    setenv("BG3_STAGING_MB", "24", 0);
    struct stat small;
    if (!stat("/bg3-nx2/game/Data/TexturesSmall.pak", &small)) setenv("BG3_SLIM_TEXTURES", "0", 0); // they already come without it (small_textures.c)
    setenv("BG3_SLIM_TEXTURES", "1024", 0); // about 280 MiB more room in Act 3 at no cost in speed (logs 360 to 363)
    setenv("BG3_DRIVER_SHADERS", "1", 0), setenv("MESA_SHADER_CACHE_DIR", ROOT "/shaders", 0);
    setenv("BG3_HEAP_LEFT_MB", "448", 0);
    // What saves time without changing the picture; measured standing in Act 3 (docs/console-queue.md, logs 57, 62 and 64). 0 turns one off.
    setenv("BG3_SHADOW_PARTS", "5", 0), setenv("BG3_QUICK_BIND", "1", 0); // 4.9 ms per frame together
    setenv("BG3_TREE_RATE", "4", 0);                                      // 2.6 ms
    setenv("BG3_QUICK_BOXES", "1", 0);                                    // 1.2 ms
    setenv("BG3_QUICK_SPHERES", "1", 0);                                  // 0.25 ms over all threads
    setenv("BG3_SPEAKERS", "1", 0);                                       // a wait of up to 8 ms for the sound thread
    setenv("BG3_QUICK_LOADS", "1", 0);                                    // 1.1 ms (log 85 against 84)
    setenv("BG3_QUICK_CLOTH", "1", 0), setenv("BG3_UI_EMPTY", "1", 0);    // 0.8 and 0.6 ms (logs 83 and 84)
    setenv("BG3_TILES_AT_ONCE", "256", 0), setenv("BG3_TILES_A_FRAME", "256", 0), setenv("BG3_TILES_AHEAD", "2", 0); // clothes were flat for 2 s when a conversation began: tweaks.c (logs 453 to 471)
    setenv("BG3_SAVE_PICTURE", "1", 0), setenv("BG3_SAVE_METHOD", "0", 0); // the preview of a save: save_picture.c, tweaks.c (log 377)
    // Three of the game's systems every third frame unless there is news for them: 0.9 ms walking (log 112).
    setenv("BG3_SLOW_SYSTEMS", "3", 0);
    setenv("BG3_CLOTH_BESIDE", "2", 0); // 0.8 ms walking (log 143)
    setenv("BG3_QUICK_RANGES", "1", 0); // 0.7 ms walking, 0.5 standing (log 146)
    setenv("BG3_PHYSICS_STEP", "2", 0); // 2.2 ms in a battle (logs 261 and 262)
    // Figures that no view has, and those beyond 40 m, move every sixth frame: 0.9% late pictures in the end battle instead of 2.6 to 3.5% (logs 321
    // and 330 to 342), 2.0 and 2.2% walking in Act 3 instead of 3.5 to 6.6% (logs 320 and 343 to 347). Those who play in a scene only 300 frames after they have begun to: scenes wait for them, and one of them never began (log 318).
    // What touches figures has to pass the scenes of logs 339 to 341, and the number of figures must stay the same.
    setenv("BG3_PEOPLE_RATE", "40:6", 0), setenv("BG3_PEOPLE_CAST", "300", 0);
    // Uploads of groups of repeated things go along with the picture: 1.6 instead of 2.0% late pictures in the end battle, frames over 45 ms 0.96 instead of 1.74% (logs 296 to 299).
    setenv("BG3_UPLOADS_ALONG", "1", 0);
    setenv("BG3_CLOTH_STEPS", "1", 0); // GameThread waits 0.95 instead of 2.0 ms for clothes in a battle (logs 266, 269, 284)
    setenv("BG3_NO_RECORDS", "1", 0); // up to 28 ms when somebody goes down in a battle (log 260)
    setenv("BG3_LUA_LAZY", "1", 0); // 0.7 ms standing, 0.3 +- 0.25 walking (log 147)
    // The size at which the world is drawn follows the graphics chip's time per frame, with FSR 2: always 480p in handheld mode (360p is too soft there: Zak, 2026-12-29), 480p or
    // 600p docked (logs 158 to 164). Not in comparisons (BG3_AB) that don't ask for it: their two halves are to have the same size.
    if (!getenv("BG3_AB") && !getenv("BG3_RENDER_TURNS")) setenv("BG3_RENDER_SIZE", "0:28/0,4:27", 0);
    // Large things without a pixel in the picture aren't drawn, where the graphics chip is what the game waits for: 1.4 ms walking on the
    // Nautiloid with handheld clocks (logs 180 and 184), nothing in Act 3 (logs 178 and 182), where it is off most of the time.
    setenv("BG3_UNSEEN", "3000", 0);
    // And what is hidden from the sun isn't drawn into its shadow maps: 0.5 ms standing, 0.2 +- 0.3 walking on the Nautiloid (log 189).
    setenv("BG3_UNSEEN_SUN", "1", 0);
    setenv("BG3_SKIP_LOGOS", "1", 0); // 7 s before the title
    setenv("BG3_QUICK_NAMES", "1", 0); // 7.5 of 31 s of loading the Druid Grove (logs 624, 626)
    setenv("BG3_STILL_PLANTS", "1", 0); // 2.5 ms of the chip at the sacred pool, docked (the same logs)
    setenv("BG3_QUICK_CELLS", "1", 0); // 1.7 s of loading Act 3 (log 582)
    setenv("BG3_QUICK_WORDS", "1", 0); // most of 5.7 s when the game loads its module (log 580)
    setenv("BG3_KEEP_ICONS", "600", 0);
    setenv("BG3_GAME_LEAKS", "3", 0); // memory that the game forgets while one walks: 11 MB a minute (log 613)
    setenv("BG3_TITLE_WAIT", "1", 0); // the first picture of the title is as sharp as one 10 s later (log 586, with 3)
    setenv("BG3_LOAD_FPS", "60", 0); // the wait at the end of a loading screen is counted in pictures: load_state.c
    setenv("BG3_LOAD_CLOCKS", "1", 0); // while loading docked: memory and graphics chip not slower than usual; in handheld mode only the system's loading mode
    setenv("BG3_LOCK_TRY_US", "10", 0); // our mutexes are tried for before a thread sleeps: 0.42 +- 0.26 ms, 4 to 5% less per draw (logs 488, 489)
    setenv("BG3_BIND_STAGES", "1", 0); // sets are bound for vertices and pixels only: 2.5% less per draw (log 485)
    setenv("BG3_QUICK_FSR", "1", 0); // FSR 2's largest step with fewer reads: 0.2 ms standing, 0.35 +- 0.4 walking (log 194)
    // The pass that draws depth only leaves out what the picture's pass can draw with its own depth. The chip's time, handheld clocks: 0.5 ms
    // standing, 1.3 +- 0.4 walking in Act 3 (log 212), 1.2 and 0.65 +- 0.15 on the Nautiloid (log 217).
    setenv("BG3_NO_ZPRE", "3", 0);
    // A loading thread that waits for its upload doesn't keep the thread that draws out of the driver (vk_wait.c). Act 3 held at 30, walking:
    // 2.1% of the frames over 45 ms instead of 3.9 (logs 222, 224, 225).
    setenv("BG3_ASK_FENCES", "1", 0);
    setenv("BG3_EVEN_TIME", "1", 0); // only while the screen holds the rate (BG3_BUFFER)
    // The threads that make the frame go before those that load and the game's server, as the game itself wants it: 2.9 ms walking, and
    // half as many frames over 35 ms (log 114). Six threads for six cores, so they don't take turns among themselves.
    // A guard lets the others run when they get no core at all (prefer.c).
    setenv("BG3_PREFER", "GameThread,main,WT/High/WT_0,WT/High/WT_1,WT/High/WT_2,WT/High/WT_3", 0);
    const char *reports = getenv("BG3_REPORTS"); // only these, and more of them than usual
    switch2_error_reports(reports ? atoi(reports) : 8, reports != NULL);
    if (reports) {
        switch2_log_flush();
        show_end(text, "The system's notes about crashes are in the log. Nothing else runs in this start.");
        os_exit(0);
    }
    if (getenv("BG3_NET_TEST")) switch2_net_test();
    if (getenv("BG3_STACK_TEST")) switch2_stack_test("sdmc:/switch/bg3-nx2/bg3-game.nro");
    if (getenv("BG3_CARD_TEST")) {
        switch2_card_test("/bg3-nx2/game/Data/Models.pak");
        switch2_log_flush();
        show_end(text, "The card test is done. Nothing else runs in this start.");
        os_exit(0);
    }
    if (getenv("BG3_MAKE_SMALL_TEXTURES")) { // =<threads>
        const uint64_t from = os_monotonic_ns();
        const int ok = small_textures_make("/bg3-nx2/game/Data", "/bg3-nx2/game/Data/TexturesSmall.pak", atoi(getenv("BG3_MAKE_SMALL_TEXTURES")), NULL, NULL);
        fprintf(stderr, "[textures] %s after %.1f s\n", ok ? "made" : "not made", (double)(os_monotonic_ns() - from) / 1e9);
        switch2_log_flush();
        show_end(text, ok ? "The small textures are made. Nothing else runs in this start." : "The small textures could not be made; see the log.");
        os_exit(0);
    }
    if (getenv("BG3_MEMORY_TEST")) {
        switch2_memory_test(ROOT "/bg3.nxi");
        switch2_log_flush();
        show_end(text, "The memory test is done. Nothing else runs in this start.");
        os_exit(0);
    }
    if (getenv("BG3_TRANSLATE_TEST")) {
        switch2_translate_test(getenv("BG3_TRANSLATE_TEST"), ROOT "/game/bin", ROOT "/translated.nxi");
        switch2_log_flush();
        show_end(text, "The translation test is done. Nothing else runs in this start.");
        os_exit(0);
    }
    // Nearly all memory in one region, before anything else is in the way (platform/os/blocks.h). What stays outside is for all
    // requests below 128 KiB of our own and the driver's. BG3_HEAP_LEFT_MB=0: many regions of 800 MiB, as it was before.
    if (getenv("BG3_BIG_LEAST")) switch2_big_from(strtoull(getenv("BG3_BIG_LEAST"), NULL, 10) << 10); // KiB; big_malloc.c
    const uint64_t left = (getenv("BG3_HEAP_LEFT_MB") ? strtoull(getenv("BG3_HEAP_LEFT_MB"), NULL, 10) : BLOCKS_LEFT_MB) << 20, chunk = 32 << 20, all = os_free_memory();
    if (left && all > left + chunk) {
        const uint64_t size = (all - left) / chunk * chunk - 0x20000;
        fprintf(stderr, "[mem] one region of %llu MiB: %s\n", (unsigned long long)size >> 20, blocks_reserve(size) ? "refused" : "taken");
    }
    if (getenv("BG3_PAGE_TEST")) {
        switch2_page_test();
        switch2_log_flush();
        show_end(text, "The page test is done. Nothing else runs in this start.");
        os_exit(0);
    }
    switch2_start_monitor();
    snprintf(g_bg3_nxi_path, 512, ROOT "/bg3.nxi");
    // BG3_IMAGE=<name>.nxi: another translation beside it, to compare two on the console
    const char *image = getenv("BG3_IMAGE");
    if (image && *image && strlen(image) < 64 && !strpbrk(image, "/\\:")) snprintf(g_bg3_nxi_path, 512, ROOT "/%s", image);
    fprintf(stderr, "[main] applet type %d, %llu MiB in all, %llu MiB free, %d cores\n", appletGetAppletType(),
            (unsigned long long)os_total_memory() >> 20, (unsigned long long)os_free_memory() >> 20, os_cpu_count());
    // BG3_USER=<name>: a folder of its own for saves and settings, sdmc:/bg3-nx2/user-<name>
    static char user[64] = ROOT "/user";
    const char *own = getenv("BG3_USER");
    if (own && *own && strlen(own) < 32 && !strpbrk(own, "/\\.:")) snprintf(user, sizeof user, ROOT "/user-%s", own);
    mkdir(user, 0777);
    fprintf(stderr, "[main] saves and settings in %s\n", user);
    bg3_first_settings(user);
    bg3_temp_saves(user);
    if (getenv("BG3_CLOUD") && !(own && *own)) { // the launcher syncs the usual folder only
        save_sender_start(getenv("BG3_CLOUD"), user, ROOT "/sync.txt");
        lx_save_written = save_sender_written, lx_save_deleted = save_sender_deleted, bg3_before_exit = finish_saves;
    }
    static char exe[] = ROOT "/game/bin/bg3";
    static char no_reporter[] = "--no-crash-reporter"; // a second process, which there can't be
    static char pad[] = "-startInControllerMode"; // else it ignores the sticks until the first button, when it goes straight into a save
    char *args[8] = {exe, no_reporter, pad};
    int count = 3;
    char *more = getenv("BG3_ARGS"); // for the game, with spaces between them
    for (char *a = more ? strtok(more, " ") : NULL; a && count < 7; a = strtok(NULL, " ")) args[count++] = a;
    int failed = bg3_elf_load_all(ROOT "/game/bin", "");
    int r = failed ? 1 : bg3_elf_run_main(ROOT "/game", user, count, args);
    fprintf(stderr, "[main] ended with %d\n", r);
    switch2_log_flush();
    if (failed) show_end(text, "Baldur's Gate 3 couldn't start.");
    os_exit(r);
}

// Rust's precompiled `alloc` names this, though nothing unwinds.
void rust_eh_personality(void) {}

// ---- What the runtime expects from its platform
void *bg3_get_window(void) { return NULL; }
void bg3_get_surface_size(int *w, int *h) { // plat_vk_create_surface sets it for both modes; appletMainLoop changes it with the mode
    u32 a = 0, b = 0;
    if (R_FAILED(nwindowGetDimensions(nwindowGetDefault(), &a, &b)) || !a || !b || a > 1920) a = 1280, b = 720;
    *w = (int)a, *h = (int)b;
}
