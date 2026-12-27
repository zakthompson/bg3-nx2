#pragma once
#include <vulkan/vulkan.h>
// BG3_VISIBLE_LOG=1: how many of the things in the G-buffer pass leave no pixel in the picture; see visible.c
int bg3_visible_wanted(void);
void bg3_visible_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev);
int bg3_visible_on(void); // this frame is counted
int bg3_visible_begin(VkCommandBuffer cb, uint64_t triangles, uint64_t which, const float *place); // before a draw; -1: this one isn't counted
void bg3_visible_end(VkCommandBuffer cb, int query);
void bg3_visible_frame(void); // once per frame
typedef struct { uint64_t which, triangles, pixels; float place[3]; } Drawn; // which: 0 if it can't be told
typedef struct {
    uint32_t draws, unseen, known, back; // known: also in the frame before; back: not seen there, but seen now
    uint64_t triangles, unseen_triangles, known_triangles, back_triangles, left_out; // left_out: seen in neither, so it could have been left out
    float moved[3]; // by which what stands still has moved in the game's numbers: they count from the camera
} Visible;
void bg3_visible_compare(Visible *v, Drawn *before, uint32_t n, const Drawn *now, uint32_t m); // sorts `before`
