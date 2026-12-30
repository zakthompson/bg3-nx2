#pragma once
// Which things the pass that draws depth only can leave out; see depth_pass.c.
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "alpha_cut.h"
#include "vk_index.h"
enum { DEPTH_NONE, DEPTH_SOLID, DEPTH_CUT, DEPTH_HOLES,   // of the pass that draws depth only: no holes; the cut-out around the character, if it is on; others
       PICTURE_EQUAL, PICTURE_EITHER, PICTURE_WRITES,     // of the pass after it: needs the depth to be there; can be switched to writing it; always writes it
       DEPTH_ALPHA = 8, PICTURE_CUTS = DEPTH_ALPHA + ALPHA_LIMITS, DEPTH_KINDS = 12 }; // plants: cut out by the alpha of a texture, + the limit's number; its pipeline can be switched, and has twins that cut too
enum { DEPTH_BINDINGS = 8, DEPTH_INSTANCES = 64 };
typedef struct { // of a command buffer
    struct { uint64_t set; uint32_t offset[DEPTH_BINDINGS], offsets; } bound[2]; // the view's constants and the material's
    float line[3][3], width[2]; // around which something is cut out: from the first point to the two others, counted from the camera
    uint32_t about;             // of the pipeline
    const VkPipeline *twins;    // if it has some: one for each limit
    uint8_t lines;              // whether these are known: 0: to be read, 1: yes, 2: no
    uint8_t both, own;          // this is one of the two passes; its depth state now: 1: writes, 0: only compares, 2: not set
} DepthState;
void bg3_depth_shader(uint64_t module, const uint32_t *words, uint32_t n); // every fragment shader
uint32_t bg3_depth_shader_about(uint64_t module);                          // DEPTH_SOLID, DEPTH_HOLES, or DEPTH_CUT or DEPTH_ALPHA + n and where its switch is
void bg3_depth_pipeline(uint64_t pipeline, uint32_t about);                // every graphics pipeline; 0: not one of these
uint32_t bg3_depth_about(uint64_t pipeline);
void bg3_depth_write_image(uint64_t set, uint32_t binding, uint64_t view);
uint64_t bg3_depth_texture(const DepthState *d, uint32_t about); // of a draw of plants, now: the one with the alpha; 0: not known
int bg3_depth_plants(void); // whether plants are drawn once
void bg3_depth_new_set(uint64_t set);
void bg3_depth_write_set(uint64_t set, uint32_t binding, uint32_t element, VkDescriptorType type, uint64_t buffer, uint64_t at);
void bg3_depth_bind(DepthState *d, uint32_t first, uint32_t n, const VkDescriptorSet *sets, uint32_t offsets_n, const uint32_t *offsets);
int bg3_depth_kind(const DepthState *d, uint32_t about); // of a draw, now: DEPTH_CUT only if its switch is on
// Whether something could be cut out of these n instances of a model, now or in the next frames.
int bg3_depth_near(DepthState *d, const ModelBox *box, const Placement *at, uint32_t n);
const ModelBox *bg3_depth_box(uint64_t model, const IndexState *s, uint32_t first, uint32_t count, int32_t vertex); // NULL: not known yet
// Every draw of the two passes. model: 0 if it isn't known. In the first pass: whether to leave it out; in the second: whether it has to write its depth, 2 and more:
// with the pipeline's twin for the limit n - 2.
int bg3_depth_draw(uint64_t model, int kind, uint64_t texture, uint32_t triangles, int off);
void bg3_depth_frame(void);
