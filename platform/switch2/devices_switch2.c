// The console's controllers, sound and system events.
#include "../os/devices.h"
#include "../os/events.h"
#include "../os/os.h"
#include "../os/save_sender.h"
#include "switch2.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

int bg3_load_state(void); // runtime/src/load_state.c
int lx_saving(void);      // platform/os/fds.c

// ---- Controllers and the system. Every controller is the same player. The game shows an Xbox controller's buttons.
//   BG3_BUTTONS=xbox  they go by their places, as on that controller: A is the lowest (marked B here), X the left one (marked Y)
//              =switch, or unset: by their names, so that A in the game's prompts is the button marked A
//
// They are read by a thread of their own, as the game asks only once per frame: a tap can be shorter than that.
static void read_pad(PadState *state) {
    padUpdate(state);
    static const struct { u64 from; int to; } map[] = {
        {HidNpadButton_A, PAD_A}, {HidNpadButton_B, PAD_B}, {HidNpadButton_X, PAD_X}, {HidNpadButton_Y, PAD_Y},
        {HidNpadButton_Minus, PAD_BACK}, {HidNpadButton_Plus, PAD_START}, {HidNpadButton_StickL, PAD_L3}, {HidNpadButton_StickR, PAD_R3},
        {HidNpadButton_L, PAD_L}, {HidNpadButton_R, PAD_R}, {HidNpadButton_Up, PAD_UP}, {HidNpadButton_Down, PAD_DOWN},
        {HidNpadButton_Left, PAD_LEFT}, {HidNpadButton_Right, PAD_RIGHT}};
    static int places = -1;
    if (places < 0) { const char *e = getenv("BG3_BUTTONS"); places = e && !strcmp(e, "xbox"); }
    u64 held = padGetButtons(state);
    if (places) {
        const u64 four = HidNpadButton_A | HidNpadButton_B | HidNpadButton_X | HidNpadButton_Y;
        held = (held & ~four) | (held & HidNpadButton_A ? HidNpadButton_B : 0) | (held & HidNpadButton_B ? HidNpadButton_A : 0) | (held & HidNpadButton_X ? HidNpadButton_Y : 0) | (held & HidNpadButton_Y ? HidNpadButton_X : 0);
    }
    HidAnalogStickState l = padGetStickPos(state, 0), r = padGetStickPos(state, 1);
    Pad pad = {.axis = {(int16_t)l.x, (int16_t)-l.y, (int16_t)r.x, (int16_t)-r.y,
                        held & HidNpadButton_ZL ? 32767 : 0, held & HidNpadButton_ZR ? 32767 : 0}};
    for (size_t i = 0; i < sizeof map / sizeof *map; i++)
        if (held & map[i].from) pad.buttons |= 1u << map[i].to;
    pad_update(&pad);
}

// ---- The player closes the program from the HOME menu. If we don't ask for time, the system ends it in the middle of whatever it does, a save
// included; and the game, told to quit, may be quicker once in a while: ending by itself then is shown as a crash (log 600). There are 15 s. The game isn't told.
volatile int g_switch2_closing;
static int saving(void) { return bg3_load_state() == 21 || lx_saving(); }
static void close_in_order(void *unused) {
    (void)unused;
    enum { LOOKS = 15 };
    const uint64_t start = os_monotonic_ns();
    int quiet = 0; // looks in a row at which nothing was being saved
    for (; quiet < LOOKS && os_monotonic_ns() - start < 14000000000; os_sleep_ns(20000000)) quiet = saving() ? 0 : quiet + 1;
    fprintf(stderr, "[main] closed from the HOME menu; %s %.1f s\n", quiet < LOOKS ? "still saving after" : "nothing being saved since", (double)(os_monotonic_ns() - start) / 1e9);
    if (os_monotonic_ns() - start < 4000000000) save_sender_finish(3); // and up to 6 more to stop it; else the launcher goes on with it
    os_exit(0);
}
static void read_pads(void *unused) {
    (void)unused;
    PadState state;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeAny(&state);
    appletLockExit();
    int was = 0;
    for (unsigned i = 0;; i++) {
        read_pad(&state);
        // Behind the HOME menu the game stands still, but a save goes on until it is whole (about 60 MB to write): the player may be about to close the game.
        const int now = i % 4 == 0 ? saving() : was;
        if (now != was) appletSetFocusHandlingMode(now ? AppletFocusHandlingMode_NoSuspend : AppletFocusHandlingMode_SuspendHomeSleep), was = now;
        if (i % 4 == 0 && !g_switch2_closing && !appletMainLoop()) { // here, not on the game's thread, which may be loading or stand still
            g_switch2_closing = 1;
            if (os_thread_start(close_in_order, NULL, 0x10000)) os_exit(0);
        }
        os_sleep_ns(4000000);
    }
}
void plat_poll(void) {
    static Thread reader;
    static bool started;
    if (!started) {
        started = true;
        // Above the game's threads, like the sound's: it has little to do.
        Result rc = threadCreate(&reader, read_pads, NULL, NULL, 0x8000, 0x2B, -2);
        if (R_SUCCEEDED(rc)) rc = threadStart(&reader);
        if (R_FAILED(rc)) fprintf(stderr, "[pad] no thread to read it: 0x%x\n", rc);
    }
}

// ---- Text: the system's keyboard, on a thread of its own, so that the game goes on behind it. The game selects what a field holds, so what is typed replaces it.
static int g_asking;
static void ask_text(void *unused) {
    (void)unused;
    SwkbdConfig keyboard;
    char text[256] = "";
    Result rc = swkbdCreate(&keyboard, 0);
    if (R_SUCCEEDED(rc)) {
        swkbdConfigMakePresetDefault(&keyboard);
        swkbdConfigSetType(&keyboard, SwkbdType_All); // the preset has only Latin letters
        swkbdConfigSetReturnButtonFlag(&keyboard, 0);
        swkbdConfigSetTextDrawType(&keyboard, SwkbdTextDrawType_Line); // which it only does for up to 32 characters
        swkbdConfigSetStringLenMax(&keyboard, 32);
        rc = swkbdShow(&keyboard, text, sizeof text);
        swkbdClose(&keyboard);
    }
    fprintf(stderr, "[text] the keyboard: 0x%x, %zu bytes typed\n", rc, strlen(text)); // also when the player gives up
    if (R_SUCCEEDED(rc)) events_text(text);
    __atomic_store_n(&g_asking, 0, __ATOMIC_RELEASE);
}
void plat_ask_text(void) {
    if (__atomic_exchange_n(&g_asking, 1, __ATOMIC_ACQ_REL)) return;
    if (os_thread_start(ask_text, NULL, 0x10000)) __atomic_store_n(&g_asking, 0, __ATOMIC_RELEASE);
}

// ---- Sound. The game writes into a ring; a thread of its own hands that to the system in small pieces.
enum { RING = 4096, PIECE = 1024, PIECES = 3 }; // in frames; a piece is one page
static int16_t g_ring[RING][2];
static uint32_t g_in, g_out; // frames ever written and taken
static uint32_t g_gaps;
static volatile bool g_running;
static Thread g_thread;
alignas(0x1000) static int16_t g_piece[PIECES][PIECE][2];

static void play(void *unused) {
    (void)unused;
    AudioOutBuffer buf[PIECES] = {0};
    for (int i = 0; i < PIECES; i++) {
        buf[i] = (AudioOutBuffer){.buffer = g_piece[i], .buffer_size = sizeof g_piece[i], .data_size = sizeof g_piece[i]};
        audoutAppendAudioOutBuffer(&buf[i]);
    }
    while (g_running) {
        AudioOutBuffer *done = NULL;
        u32 n = 0;
        if (R_FAILED(audoutWaitPlayFinish(&done, &n, 100000000)) || !done) continue;
        int16_t (*to)[2] = done->buffer;
        uint32_t out = g_out, have = __atomic_load_n(&g_in, __ATOMIC_ACQUIRE) - out;
        if (have > PIECE) have = PIECE;
        if (have < PIECE) __atomic_fetch_add(&g_gaps, 1, __ATOMIC_RELAXED);
        for (uint32_t i = 0; i < have; i++) memcpy(to[i], g_ring[(out + i) % RING], 4);
        memset(to[have], 0, (PIECE - have) * 4);
        __atomic_store_n(&g_out, out + have, __ATOMIC_RELEASE);
        armDCacheFlush(to, sizeof g_piece[0]);
        audoutAppendAudioOutBuffer(done);
    }
}
void bg3_audio_init(int rate, int channels) {
    fprintf(stderr, "[audio] %d Hz, %d channels\n", rate, channels);
    if (g_running) return;
    if (rate != 48000) {
        fprintf(stderr, "[audio] the system plays 48000 Hz only\n");
        return;
    }
    Result rc = audoutInitialize();
    if (R_SUCCEEDED(rc)) rc = audoutStartAudioOut();
    g_running = true;
    // Above the game's threads: it has little to do, and a late piece is heard.
    if (R_SUCCEEDED(rc)) rc = threadCreate(&g_thread, play, NULL, NULL, 0x8000, 0x2B, -2);
    if (R_SUCCEEDED(rc)) rc = threadStart(&g_thread);
    if (R_FAILED(rc)) {
        g_running = false;
        fprintf(stderr, "[audio] no sound: 0x%x\n", rc);
    }
}
uint32_t bg3_audio_writable_frames(void) {
    return g_running ? RING - (g_in - __atomic_load_n(&g_out, __ATOMIC_ACQUIRE)) : 0;
}
void bg3_audio_write(const float *samples, int frames) {
    uint32_t in = g_in, space = bg3_audio_writable_frames();
    if ((uint32_t)frames > space) frames = (int)space;
    for (int i = 0; i < frames * 2; i++) {
        float v = samples[i] * 32767.0f;
        g_ring[(in + (uint32_t)i / 2) % RING][i & 1] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    __atomic_store_n(&g_in, in + (uint32_t)frames, __ATOMIC_RELEASE);
}
uint32_t bg3_audio_underruns(void) { return __atomic_load_n(&g_gaps, __ATOMIC_RELAXED); }
void bg3_audio_shutdown(void) {
    if (!g_running) return;
    g_running = false;
    threadWaitForExit(&g_thread);
    threadClose(&g_thread);
    audoutStopAudioOut();
    audoutExit();
}
