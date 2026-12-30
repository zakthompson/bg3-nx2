// The console's own driver, linked into the program, drawing to the whole screen.
#define VK_USE_PLATFORM_VI_NN
#include "../os/vulkan.h"
#include <stdio.h>
#include <stdlib.h>
#include <switch.h>

const char *const plat_vk_surface_ext = VK_NN_VI_SURFACE_EXTENSION_NAME;

int plat_vk_open(PFN_vkGetInstanceProcAddr *gipa, PFN_vkGetDeviceProcAddr *gdpa) {
    *gipa = vkGetInstanceProcAddr;
    *gdpa = vkGetDeviceProcAddr;
    return 1;
}
// The console's own screen goes up to 120 Hz and can wait for a picture (VRR). At 60 Hz a picture that is 2 ms late is seen 17 ms late. A window that asks
// for 30 per second is left at 60, so in handheld mode this asks for the faster screen itself. Then 24 are even, too: 5 refreshes each. Docked it stays as
// it was: a television is black for 2.5 s when the rate changes (log 416). BG3_SCREEN_120=0 leaves that out.
static volatile int g_hz = 60, g_vrr, g_changed;
static int hand_screen(void) {
    static int may = -1;
    if (may < 0) { const char *e = getenv("BG3_SCREEN_120"); may = !e || atoi(e); }
    return may && appletGetOperationMode() == AppletOperationMode_Handheld;
}
void switch2_screen_check(void) { // every second, by the monitor
    static int docked = -1, hz, vrr;
    Vi2Display *display;
    u32 now = 60;
    bool waits = false;
    const int dock = appletGetOperationMode() != AppletOperationMode_Handheld;
    if (R_FAILED(nwindowGetVi2Display(nwindowGetDefault(), &display)) || R_FAILED(vi2QueryDisplayRefreshRate(display, &now, &waits))) return;
    if (dock == docked && (int)now == hz && waits == vrr) return;
    docked = dock, hz = (int)now, vrr = waits;
    fprintf(stderr, "[screen] %s, %d Hz, variable refresh rate: %s\n", dock ? "docked" : "handheld mode", hz, vrr ? "on" : "off");
    g_hz = hz, g_vrr = vrr, __atomic_store_n(&g_changed, 1, __ATOMIC_RELEASE);
}
int plat_vk_screen_changed(void) { return __atomic_exchange_n(&g_changed, 0, __ATOMIC_ACQUIRE); }
int plat_vk_refreshes(int n) { return hand_screen() && g_hz == 120 ? 0 : nwindowSetSwapInterval(nwindowGetDefault(), (u32)n) ? -1 : 0; }
int plat_vk_frame_rate(int fps) {
    NWindow *w = nwindowGetDefault();
    if (hand_screen()) {
        Vi2Display *display;
        const u32 rate = fps >= 60 ? 0 : (u32)fps; // 0: as soon as a picture is there
        const Result set = nwindowSetFrameRates(w, rate, rate, true), get = nwindowGetVi2Display(w, &display);
        Result fast = get, waits = get;
        if (R_SUCCEEDED(get)) fast = vi2SetDisplay120HzCapability(display, true), waits = vi2SetDisplayVrrCapability(display, true);
        static u32 told = 1000;
        if (told != rate) told = rate, fprintf(stderr, "[screen] %u per second in handheld mode: 0x%x, 120 Hz 0x%x, variable 0x%x\n", rate, set, fast, waits);
        if (R_SUCCEEDED(set) && (!rate || 60 % rate == 0 || g_hz == 120)) return 0;
    }
    // A rate that doesn't divide 60 makes the system change the screen to 120 Hz: a television is black for 2.5 s then (log 416, 24 for conversations).
    // Without that the system rounds 24 to 20 (log 417). So for such a rate vk_buffer.c says for each picture how many refreshes it stays.
    if (60 % fps) return plat_vk_refreshes(60 / fps);
    return nwindowSetFrameRates(w, (u32)fps, (u32)fps, true) ? -1 : 0;
}
int plat_vk_free_images(uint64_t *set) { // only looks; the notification that something has changed belongs to the driver
    Vi2Layer *layer;
    u64 slots = 0;
    if (R_FAILED(nwindowGetVi2Layer(nwindowGetDefault(), &layer)) || R_FAILED(vi2GetLayerAvailability(layer, &slots))) return -1;
    return *set = slots, 0;
}
VkResult plat_vk_create_surface(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkSurfaceKHR *out) {
    (void)gipa;
    NWindow *w = nwindowGetDefault();
    // BG3_DOCKED_OUTPUT=1080: 1920x1080 on a television. Not with the clocks of handheld mode, which are there to measure that
    const char *e = getenv("BG3_DOCKED_OUTPUT"), *hand = getenv("BG3_HANDHELD_CLOCKS");
    const int large = e && atoi(e) == 1080 && !(hand && atoi(hand));
    Result size = nwindowSetModeDimensions(w, 1280, 720, large ? 1920 : 1280, large ? 1080 : 720), rate = nwindowSetFrameRates(w, 60, 60, true);
    VkResult r = vkCreateViSurfaceNN(instance, &(VkViSurfaceCreateInfoNN){.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN, .window = w}, NULL, out);
    fprintf(stderr, "[vk] window: size 0x%x, frame rates 0x%x, surface %d\n", size, rate, r);
    return r;
}
