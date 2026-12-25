// On the console, a thread in vkWaitForFences collects finished submissions, the oldest first, until its own is among them. It
// never lets another thread have a turn in between, though that one may only need a single place for its submission (seen in
// the driver's code: nvkmd_nvgpu_native_owner_drive_point). So when a loading thread waited for a small upload, the thread that
// draws stood still until the graphics chip had nothing left to do. Asking for a fence's state collects only what is done and
// waits for nothing, so waiting is done here, by asking again and again.
#include "vk_wait.h"
#include "../../platform/os/os.h"

VkResult bg3_vk_wait(PFN_vkGetFenceStatus status, VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t timeout) {
    const uint64_t t0 = os_monotonic_ns(), end = timeout > UINT64_MAX - t0 ? UINT64_MAX : t0 + timeout;
    for (uint32_t done = 0;;) { // with `all`: how many of the first ones are done; they stay so
        for (uint32_t i = done; i < n; i++) {
            const VkResult r = status(d, f[i]);
            if (r < 0) return r;
            if (r == VK_SUCCESS && !all) return r;
            if (r == VK_SUCCESS && i == done) done++;
            else if (all) break;
        }
        if (all && done == n) return VK_SUCCESS;
        const uint64_t now = os_monotonic_ns();
        if (now >= end) return VK_TIMEOUT;
        const uint64_t pause = now - t0 < 1000000 ? 100000 : 400000;
        os_sleep_ns(end - now < pause ? end - now : pause);
    }
}
