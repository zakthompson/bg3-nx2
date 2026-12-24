// BG3 NX2 capability probe. One launch answers the Phase 0 questions that only the console can:
// executable memory through kaiHEN, usable heap, Vulkan features, SD speed and real CPU clocks.
// Every line goes to the screen and, fsynced, to sdmc:/bg3-nx2/logs/probe.txt. A step is logged
// BEFORE it runs, because a disallowed SVC ends the process silently: the last line names it.
#include <inttypes.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <switch.h>
#include <kaihen.h>
#include <switch2/memory/heap.h>
#define VK_USE_PLATFORM_VI_NN 1
#include <vulkan/vulkan.h>

#define MB ((size_t)1 << 20)
static FILE *g_log;
static PadState g_pad;
static bool g_console; // Vulkan runs before the text console opens, so those lines go to the log only

static void out(const char *fmt, ...) {
    va_list ap;
    if (g_console) { va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); }
    if (g_log) {
        va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap); fputc('\n', g_log);
        fflush(g_log); fsync(fileno(g_log));
    }
    if (g_console) consoleUpdate(NULL);
}
static double ms(u64 t0) { return armTicksToNs(armGetSystemTick() - t0) / 1e6; }

// ---- CPU clock: a chain of dependent 1-cycle adds, so instructions / time = clock rate.
static double cpu_mhz(void) {
    double best = 0;
    for (int k = 0; k < 5; k++) {
        u64 n = 2000000, x = 0, t0 = armGetSystemTick();
        __asm__ volatile("1:\n"
            ".rept 16\n add %1, %1, #1\n .endr\n"
            "subs %0, %0, #1\n b.ne 1b\n" : "+r"(n), "+r"(x) : : "cc");
        const double mhz = (double)x / (ms(t0) * 1000.0);
        if (mhz > best) best = mhz;
    }
    return best;
}

static void info(void) {
    static const struct { const char *n; u32 id; } q[] = {
        {"total memory", InfoType_TotalMemorySize}, {"used memory", InfoType_UsedMemorySize},
        {"alias base", InfoType_AliasRegionAddress}, {"alias size", InfoType_AliasRegionSize},
        {"heap base", InfoType_HeapRegionAddress}, {"heap size", InfoType_HeapRegionSize},
        {"aslr base", InfoType_AslrRegionAddress}, {"aslr size", InfoType_AslrRegionSize},
        {"core mask", InfoType_CoreMask}, {"priority mask", InfoType_PriorityMask}};
    for (size_t i = 0; i < sizeof q / sizeof *q; i++) {
        u64 v = 0; Result rc = svcGetInfo(&v, q[i].id, CUR_PROCESS_HANDLE, 0);
        out("info: %-14s 0x%" PRIx64 " (%" PRIu64 " MB) rc 0x%x", q[i].n, v, v >> 20, rc);
    }
    out("heap: override %d, size %" PRIu64 " MB", envHasHeapOverride(),
        envHasHeapOverride() ? (u64)envGetHeapOverrideSize() >> 20 : 0);
}

// malloc alone proves nothing (probe 1 "got" 12 GB of a 9 GB process), so every page is written.
static void heap_max(void) {
    enum { MAX = 64 }; static void *p[MAX]; int n = 0;
    out("heap: %" PRIu64 " MB free by the allocator's count", (u64)heapGetFreeSize() >> 20);
    out("step: fill memory in 256 MB blocks, leaving 512 MB");
    const u64 t = armGetSystemTick();
    while (n < MAX && heapGetFreeSize() > 768 * MB && (p[n] = malloc(256 * MB))) { memset(p[n], 0xA5, 256 * MB); n++; }
    out("heap: wrote %d MB in %.0f ms, %" PRIu64 " MB still free", n * 256, ms(t), (u64)heapGetFreeSize() >> 20);
    while (n) free(p[--n]);
    out("heap: %" PRIu64 " MB free after release", (u64)heapGetFreeSize() >> 20);
}

// ---- Vulkan
static const char *const k_ext[] = { // named in the game's executable; optional ones included
    "VK_KHR_swapchain", "VK_KHR_synchronization2", "VK_KHR_timeline_semaphore", "VK_KHR_buffer_device_address",
    "VK_KHR_shader_float16_int8", "VK_KHR_image_format_list", "VK_KHR_driver_properties", "VK_EXT_descriptor_indexing",
    "VK_EXT_depth_clip_enable", "VK_EXT_subgroup_size_control", "VK_EXT_shader_demote_to_helper_invocation",
    "VK_EXT_shader_stencil_export", "VK_EXT_memory_budget", "VK_EXT_memory_priority", "VK_EXT_hdr_metadata",
    "VK_AMD_device_coherent_memory"};

static VKAPI_ATTR VkBool32 VKAPI_CALL on_vk(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT type,
                                            const VkDebugUtilsMessengerCallbackDataEXT *d, void *user) {
    (void)type; (void)user; out("driver [%x]: %s", sev, d->pMessage); return VK_FALSE;
}

static void vulkan(void) {
    u32 ni = 0; vkEnumerateInstanceExtensionProperties(NULL, &ni, NULL);
    VkExtensionProperties *ie = calloc(ni ? ni : 1, sizeof *ie); bool dbg = false;
    if (ie) { vkEnumerateInstanceExtensionProperties(NULL, &ni, ie); for (u32 i = 0; i < ni; i++) { out("instance ext: %s", ie[i].extensionName); dbg |= !strcmp(ie[i].extensionName, "VK_EXT_debug_utils"); } free(ie); }
    const char *want[3] = {"VK_KHR_surface", "VK_NN_vi_surface", "VK_EXT_debug_utils"};
    VkDebugUtilsMessengerCreateInfoEXT dci = {.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = 0x1111, .messageType = 7, .pfnUserCallback = on_vk};
    out("step: vkCreateInstance");
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
    VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
        .pNext = dbg ? &dci : NULL, .enabledExtensionCount = dbg ? 3 : 2, .ppEnabledExtensionNames = want};
    VkInstance inst; VkResult r = vkCreateInstance(&ci, NULL, &inst);
    if (r) { out("vulkan: vkCreateInstance FAILED %d", r); return; }
    VkDebugUtilsMessengerEXT msg = VK_NULL_HANDLE;
    PFN_vkCreateDebugUtilsMessengerEXT mk = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst, "vkCreateDebugUtilsMessengerEXT");
    PFN_vkDestroyDebugUtilsMessengerEXT rm = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(inst, "vkDestroyDebugUtilsMessengerEXT");
    if (dbg && mk) mk(inst, &dci, NULL, &msg);
    out("step: vkEnumeratePhysicalDevices");
    u32 n = 1; VkPhysicalDevice pd = VK_NULL_HANDLE;
    r = vkEnumeratePhysicalDevices(inst, &n, &pd);
    if ((r && r != VK_INCOMPLETE) || !n) { out("vulkan: no device (%d)", r); { if (msg && rm) rm(inst, msg, NULL); vkDestroyInstance(inst, NULL); }; return; }

    VkPhysicalDeviceSubgroupProperties sg = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 p = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &sg};
    vkGetPhysicalDeviceProperties2(pd, &p);
    out("vulkan: %s, API %u.%u.%u, driver 0x%x, subgroup size %u ops 0x%x", p.properties.deviceName,
        VK_API_VERSION_MAJOR(p.properties.apiVersion), VK_API_VERSION_MINOR(p.properties.apiVersion),
        VK_API_VERSION_PATCH(p.properties.apiVersion), p.properties.driverVersion, sg.subgroupSize, sg.supportedOperations);

    VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &f13};
    VkPhysicalDeviceFeatures2 f = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f12};
    vkGetPhysicalDeviceFeatures2(pd, &f);
#define F(s, m) out("feature: %-44s %s", #m, (s).m ? "yes" : "NO")
    F(f.features, textureCompressionBC); F(f.features, geometryShader); F(f.features, tessellationShader);
    F(f.features, sparseBinding); F(f.features, sparseResidencyImage2D); F(f.features, multiDrawIndirect);
    F(f.features, shaderInt16); F(f.features, shaderInt64); F(f.features, depthBounds); F(f.features, samplerAnisotropy);
    F(f.features, fragmentStoresAndAtomics); F(f.features, shaderStorageImageWriteWithoutFormat);
    F(f12, descriptorIndexing); F(f12, bufferDeviceAddress); F(f12, timelineSemaphore); F(f12, shaderFloat16);
    F(f12, runtimeDescriptorArray); F(f12, descriptorBindingPartiallyBound); F(f12, drawIndirectCount);
    F(f13, synchronization2); F(f13, dynamicRendering); F(f13, subgroupSizeControl); F(f13, shaderDemoteToHelperInvocation);

    n = 0; vkEnumerateDeviceExtensionProperties(pd, NULL, &n, NULL);
    VkExtensionProperties *e = calloc(n ? n : 1, sizeof *e);
    if (e) {
        vkEnumerateDeviceExtensionProperties(pd, NULL, &n, e);
        for (size_t i = 0; i < sizeof k_ext / sizeof *k_ext; i++) {
            int have = 0; for (u32 j = 0; j < n; j++) have |= !strcmp(e[j].extensionName, k_ext[i]);
            out("game ext: %-44s %s", k_ext[i], have ? "yes" : "NO");
        }
        if (g_log) { fprintf(g_log, "all %u extensions:", n); for (u32 j = 0; j < n; j++) fprintf(g_log, " %s", e[j].extensionName); fputc('\n', g_log); }
        free(e);
    }
    VkPhysicalDeviceMemoryProperties m; vkGetPhysicalDeviceMemoryProperties(pd, &m);
    for (u32 i = 0; i < m.memoryHeapCount; i++) out("vulkan heap %u: %" PRIu64 " MB flags 0x%x", i, (u64)m.memoryHeaps[i].size >> 20, m.memoryHeaps[i].flags);
    for (u32 i = 0; i < m.memoryTypeCount; i++) out("vulkan memory type %u: heap %u flags 0x%x", i, m.memoryTypes[i].heapIndex, m.memoryTypes[i].propertyFlags);
    { if (msg && rm) rm(inst, msg, NULL); vkDestroyInstance(inst, NULL); };
}

// ---- SD card: a 256 MB scratch file, written, read back and removed.
static void sd(void) {
    const char *path = "sdmc:/bg3-nx2/probe.tmp"; const size_t block = 4 * MB; const int blocks = 64;
    struct statvfs v;
    if (!statvfs("sdmc:/", &v)) out("sd: %.1f GB free of %.1f GB", (double)v.f_bavail * v.f_frsize / 1e9, (double)v.f_blocks * v.f_frsize / 1e9);
    out("step: SD write/read, 256 MB");
    u8 *b = memalign(0x1000, block); if (!b) { out("sd: no buffer"); return; }
    memset(b, 0x5A, block);
    int ok = 1; FILE *f = fopen(path, "wb"); if (!f) { out("sd: cannot create the file"); free(b); return; }
    setvbuf(f, NULL, _IONBF, 0);
    u64 t = armGetSystemTick(); for (int i = 0; i < blocks && ok; i++) ok = fwrite(b, block, 1, f) == 1;
    if (fclose(f)) ok = 0;
    out("sd: write %s, %.0f MB/s", ok ? "ok" : "FAILED", 256000.0 / ms(t));
    if (ok && (f = fopen(path, "rb"))) {
        setvbuf(f, NULL, _IONBF, 0);
        t = armGetSystemTick(); for (int i = 0; i < blocks && ok; i++) ok = fread(b, block, 1, f) == 1;
        out("sd: sequential read %s, %.0f MB/s", ok ? "ok" : "FAILED", 256000.0 / ms(t));
        t = armGetSystemTick(); u32 seed = 1; int reads = 2000;
        for (int i = 0; i < reads && ok; i++) { seed = seed * 1103515245u + 12345u; ok = !fseek(f, (long)((seed >> 8) % 4096) * 65536, SEEK_SET) && fread(b, 65536, 1, f) == 1; }
        out("sd: 2000 random 64 KB reads %s, %.2f ms each", ok ? "ok" : "FAILED", ms(t) / reads);
        fclose(f);
    }
    remove(path); free(b);
}

// ---- Executable memory
static void jit(size_t size) {
    Jit j; u64 t = armGetSystemTick();
    out("step: jitCreate %zu MB", size / MB);
    Result rc = jitCreate(&j, size); if (R_FAILED(rc)) { out("jit: jitCreate FAILED 0x%x", rc); return; }
    rc = jitTransitionToWritable(&j);
    u32 *w = jitGetRwAddr(&j); w[0] = 0x52800540; w[1] = 0xD65F03C0; // mov w0,#42; ret
    if (R_SUCCEEDED(rc)) rc = jitTransitionToExecutable(&j);
    if (R_FAILED(rc)) { out("jit: publish FAILED 0x%x", rc); jitClose(&j); return; }
    out("step: call JIT code");
    int v = ((int (*)(void))jitGetRxAddr(&j))();
    out("jit: returned %d (%s), %.1f ms in all", v, v == 42 ? "PASS" : "FAIL", ms(t));
    KaihenJitRange one = {.offset = 0, .size = 8}; w[0] = 0x52800560; // 43
    u64 t1 = armGetSystemTick(); rc = kaihenJitPublishRanges(&j, &one, 1); double us = ms(t1) * 1000;
    v = R_SUCCEEDED(rc) ? ((int (*)(void))jitGetRxAddr(&j))() : -1;
    out("jit: one small publish rc 0x%x returned %d (%s), %.0f us", rc, v, v == 43 ? "PASS" : "FAIL", us);
    rc = jitClose(&j); out("jit: close rc 0x%x", rc);
}

// Half RX code, half RW data in one mapping: the shape an AOT-translated game would have. Functions at both
// ends of the code read and write the data through ADRP, so the distance is exercised too.
static void image(size_t size) {
    const size_t code = size / 2;
    out("step: JIT image %zu MB code + %zu MB data", code / MB, code / MB);
    u8 *src = memalign(0x1000, size); if (!src) { out("image: no memory"); return; }
    memset(src, 0, size);
    const size_t at[2] = {0, code - 0x1000};
    for (int i = 0; i < 2; i++) {
        const u64 pages = (code - at[i]) >> 12; u32 *w = (u32 *)(src + at[i]);
        w[0] = 0x90000008u | (u32)((pages & 3) << 29) | (u32)(((pages >> 2) & 0x7FFFF) << 5); // adrp x8, data
        w[1] = 0xB9400100; w[2] = 0x11000400; w[3] = 0xB9000100; w[4] = 0xD65F03C0; // ldr w0,[x8]; add w0,w0,#1; str w0,[x8]; ret
    }
    *(u32 *)(src + code) = 100; armDCacheFlush(src, size);
    KaihenJitImageRange r[2] = {{.offset = 0, .size = code, .permission = Perm_Rx}, {.offset = code, .size = code, .permission = Perm_Rw}};
    u64 t = armGetSystemTick(); virtmemLock();
    u8 *dst = virtmemFindCodeMemory(size, 0x4000);
    Result rc = dst ? kaihenMapJitImage(dst, src, size, r, 2) : MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    virtmemUnlock();
    out("image: map at %p rc 0x%x, %.1f ms", dst, rc, ms(t));
    if (R_FAILED(rc)) { free(src); return; }
    armICacheInvalidate(dst, code);
    out("step: call image code");
    int a = ((int (*)(void))dst)(), b = ((int (*)(void))(dst + at[1]))();
    out("image: returned %d, %d (%s)", a, b, a == 101 && b == 102 ? "PASS" : "FAIL");
    rc = kaihenUnmapJitImage(dst, src, size); out("image: unmap rc 0x%x", rc);
    if (R_SUCCEEDED(rc)) free(src);
}

int main(void) {
    mkdir("sdmc:/bg3-nx2", 0777); mkdir("sdmc:/bg3-nx2/logs", 0777);
    g_log = fopen("sdmc:/bg3-nx2/logs/probe2.txt", "w");
    if (g_log) dup2(fileno(g_log), STDERR_FILENO); // Mesa's own messages
    out("BG3 NX2 probe 2 (%s %s)", __DATE__, __TIME__);
    out("applet type %d (0 = title takeover)", appletGetAppletType());
    vulkan(); // first, in a clean process: the screen is black until it ends
    consoleInit(NULL); g_console = true;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard); padInitializeDefault(&g_pad);
    out("Vulkan step done%s", g_log ? "" : "  NO LOG FILE");
    info(); heap_max(); sd();
    jit(1 * MB); image(1024 * MB);
    out("step: clocks. All other tests are done.");
    out("No need to wait: press + when you see this.");
    Result psm = psmInitialize(); u64 last = 0;
    while (appletMainLoop()) {
        padUpdate(&g_pad); if (padGetButtonsDown(&g_pad) & HidNpadButton_Plus) break;
        if (!last || ms(last) > 2000) {
            last = armGetSystemTick(); PsmChargerType c = 0; u32 pct = 0;
            if (R_SUCCEEDED(psm)) { psmGetChargerType(&c); psmGetBatteryChargePercentage(&pct); }
            out("clock: %s, charger %d, battery %u%%, CPU %.0f MHz", appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld", c, pct, cpu_mhz());
        }
        consoleUpdate(NULL);
    }
    if (R_SUCCEEDED(psm)) psmExit();
    out("probe done"); if (g_log) fclose(g_log);
    consoleExit(NULL); return 0;
}
