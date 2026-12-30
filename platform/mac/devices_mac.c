// A controller that types what it reads from a file, and sound that no one hears.
//
// BG3_PAD_FILE: each line added to it is a tap of that button ("a", "start", "down"), or holds an axis for half a
// second ("lx+", "ry-"), or taps two buttons at once ("l3+r3"). A number behind it says for how many milliseconds: "y 2000". "ly- keep" holds it
// during the next line as well. "film" films what comes next (vk_shot.c). tools/pad.sh adds them.
#include "../os/devices.h"
#include "../os/events.h"
#include "../os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void bg3_shot_film(void); // vk_shot.c

// BG3_TYPE=<text>  is typed into every field that waits for text
void plat_ask_text(void) {
    const char *text = getenv("BG3_TYPE");
    fprintf(stderr, "[text] a field waits for text%s%s\n", text ? ", typed: " : "", text ? text : "");
    if (text) events_text(text);
}
void plat_poll(void) {
    static const char *const button[] = {"a", "b", "x", "y", "back", "guide", "start", "l3", "r3", "l", "r", "up", "down", "left", "right"};
    static const char *const axis[] = {"lx", "ly", "rx", "ry", "lt", "rt"};
    static FILE *f;
    static uint64_t next, until;
    static Pad pad;
    uint64_t now = os_monotonic_ns();
    if (now < next) return;
    next = now + 10000000;
    if (until) {
        if (now < until) {
            pad_update(&pad);
            return;
        }
        until = 0;
        memset(&pad, 0, sizeof pad);
        pad_update(&pad);
        next = now + 150000000; // let go for a while, so that two taps are two taps
        return;
    }
    const char *path = getenv("BG3_PAD_FILE");
    if (!path || (!f && !(f = fopen(path, "r")))) return;
    clearerr(f);
    char line[32];
    if (!fgets(line, sizeof line, f)) return;
    line[strcspn(line, "\r\n")] = 0;
    if (!strcmp(line, "film")) {
        bg3_shot_film();
        return;
    }
    char *hold = strchr(line, ' ');
    if (hold) *hold++ = 0;
    uint64_t ms = hold ? strtoull(hold, NULL, 10) : 0;
    char *second = strchr(line, '+'); // "l3+r3": both at once
    if (second && second[1]) *second++ = 0;
    else second = NULL;
    for (int i = 0; i < PAD_BUTTONS; i++)
        if (!strcmp(line, button[i]) || (second && !strcmp(second, button[i]))) pad.buttons |= 1u << i, until = now + (ms ? ms : 100) * 1000000;
    for (int i = 0; i < PAD_AXES; i++)
        if (!strncmp(line, axis[i], 2) && line[2]) pad.axis[i] = line[2] == '-' ? -32767 : 32767, until = now + (ms ? ms : 500) * 1000000;
    fprintf(stderr, "[pad] %s%s\n", line, until ? "" : ": no such button");
    if (!until) return;
    pad_update(&pad);
    if (hold && !strcmp(hold, "keep")) until = 0, next = now + 300000000;
}

// ---- Sound: taken at the speed at which it would play
enum { AHEAD = 4096 };
static uint64_t g_start, g_written;
static int g_rate = 48000;
static uint32_t g_gaps;
static float g_loudest;

static uint64_t played(void) { return (os_monotonic_ns() - g_start) / 1000 * (uint64_t)g_rate / 1000000; }
void bg3_android_audio_init(int rate, int channels) {
    fprintf(stderr, "[audio] %d Hz, %d channels\n", rate, channels);
    g_rate = rate, g_start = os_monotonic_ns(), g_written = 0;
}
uint32_t bg3_android_audio_writable_frames(void) {
    uint64_t p = played();
    if (p > g_written) {
        g_gaps++;
        g_written = p;
    }
    return (uint32_t)(AHEAD - (g_written - p > AHEAD ? AHEAD : g_written - p));
}
void bg3_android_audio_write(const float *samples, int frames) {
    static uint64_t next_report;
    for (int i = 0; i < frames * 2; i++) {
        float v = samples[i] < 0 ? -samples[i] : samples[i];
        if (v > g_loudest) g_loudest = v;
    }
    g_written += (uint64_t)frames;
    if (g_written >= next_report) {
        fprintf(stderr, "[audio] %llu s, loudest sample %.3f, %u gaps\n", (unsigned long long)(g_written / (uint64_t)g_rate), g_loudest, g_gaps);
        next_report = g_written + 10 * (uint64_t)g_rate, g_loudest = 0;
    }
}
uint32_t bg3_android_audio_underruns(void) { return g_gaps; }
void bg3_android_audio_shutdown(void) {}
