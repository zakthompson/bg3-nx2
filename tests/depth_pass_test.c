// Which draws of the pass that draws depth only can be left out: the shaders that only cut something out around the character, the value
// that switches this, and what the two passes did with a model in the frame before.
#include "../runtime/src/depth_pass.c"
#include <assert.h>

static float g_material[64]; // the constants of the materials, as one buffer
const uint8_t *bg3_vk_index_bytes(uint64_t buffer, uint64_t *size) { *size = sizeof g_material; return buffer == 0xb0 ? (const uint8_t *)g_material : NULL; }
// float x = 1; if (material.second == 1) x = where; if (x - 0.5 < 0) discard;   material: set 1, binding 1, second at 12
static const uint32_t CUT[] = {
    0x7230203, 0x10600, 0x70000, 0x1e, 0x0, 0x20011, 0x1, 0x3000e, 0x0, 0x1, 0x6000f, 0x4, 0x1, 0x6e69616d,
    0x0, 0x2, 0x30010, 0x1, 0x7, 0x40047, 0x2, 0x1e, 0x0, 0x40047, 0x3, 0x22, 0x1, 0x40047,
    0x3, 0x21, 0x1, 0x30047, 0x4, 0x2, 0x50048, 0x4, 0x0, 0x23, 0x0, 0x50048, 0x4, 0x1,
    0x23, 0xc, 0x20013, 0x5, 0x30021, 0x6, 0x5, 0x30016, 0x7, 0x20, 0x20014, 0x8, 0x40015, 0x9,
    0x20, 0x1, 0x4002b, 0x9, 0xa, 0x1, 0x4002b, 0x7, 0xb, 0x3f800000, 0x4002b, 0x7, 0xc, 0x3f000000,
    0x4002b, 0x7, 0xd, 0x0, 0x4001e, 0x4, 0x7, 0x7, 0x40020, 0xe, 0x2, 0x4, 0x40020, 0xf,
    0x2, 0x7, 0x40020, 0x10, 0x1, 0x7, 0x4003b, 0xe, 0x3, 0x2, 0x4003b, 0x10, 0x2, 0x1,
    0x50036, 0x5, 0x1, 0x0, 0x6, 0x200f8, 0x11, 0x50041, 0xf, 0x12, 0x3, 0xa, 0x4003d, 0x7,
    0x13, 0x12, 0x500b4, 0x8, 0x14, 0x13, 0xb, 0x300f7, 0x15, 0x0, 0x400fa, 0x14, 0x16, 0x17,
    0x200f8, 0x16, 0x4003d, 0x7, 0x18, 0x2, 0x200f9, 0x15, 0x200f8, 0x17, 0x200f9, 0x15, 0x200f8, 0x15,
    0x700f5, 0x7, 0x19, 0x18, 0x16, 0xb, 0x17, 0x50083, 0x7, 0x1a, 0x19, 0xc, 0x500b8, 0x8,
    0x1b, 0x1a, 0xd, 0x300f7, 0x1c, 0x0, 0x400fa, 0x1b, 0x1d, 0x1c, 0x200f8, 0x1d, 0x100fc, 0x200f8,
    0x1c, 0x100fd, 0x10038,
};

int main(void) {
    enum { N = sizeof CUT / 4 };
    uint32_t other[N];
    bg3_depth_shader(0x10, CUT, N);
    const uint32_t about = bg3_depth_shader_about(0x10);
    assert(about == (DEPTH_CUT | 1 << 8 | 12 << 16));
    memcpy(other, CUT, sizeof CUT), other[145] = 0xd; // x = 0 otherwise: always holes
    bg3_depth_shader(0x20, other, N);
    assert(bg3_depth_shader_about(0x20) == DEPTH_HOLES);
    memcpy(other, CUT, sizeof CUT), other[127] = 0x17, other[135] = 0x16, other[144] = 0x17, other[146] = 0x16; // cuts if it is not 1
    bg3_depth_shader(0x30, other, N);
    assert(bg3_depth_shader_about(0x30) == DEPTH_HOLES);
    bg3_depth_shader(0x10, other, N); // the handle is used again
    assert(bg3_depth_shader_about(0x10) == DEPTH_HOLES && bg3_depth_shader_about(0x99) == DEPTH_HOLES);
    for (uint32_t n = 6; n < N; n++) bg3_depth_shader(0x40, CUT, n), assert(bg3_depth_shader_about(0x40) != DEPTH_CUT); // cut short: no reads beyond it

    // The value of the draw: with the place that comes when the set is bound, counted among those of the set's bindings that have one
    bg3_depth_new_set(0x500);
    DepthState d = {0};
    const VkDescriptorSet set = (VkDescriptorSet)(uintptr_t)0x500;
    const uint32_t offsets[3] = {64, 128, 0};
    assert(bg3_depth_kind(&d, about) == DEPTH_HOLES);
    bg3_depth_write_set(0x500, 0, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 0xa0, 0);
    bg3_depth_write_set(0x500, 1, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 0xb0, 0);
    bg3_depth_bind(&d, 1, 1, &set, 2, offsets);
    assert(bg3_depth_kind(&d, about) == DEPTH_SOLID);
    g_material[(128 + 12) / 4] = 1;
    assert(bg3_depth_kind(&d, about) == DEPTH_CUT && bg3_depth_kind(&d, DEPTH_HOLES) == DEPTH_HOLES && bg3_depth_kind(&d, PICTURE_EITHER) == PICTURE_EITHER);
    g_material[(128 + 12) / 4] = 0.5f;
    assert(bg3_depth_kind(&d, about) == DEPTH_HOLES);
    g_material[(128 + 12) / 4] = 0;
    bg3_depth_bind(&d, 0, 1, &set, 0, offsets);
    assert(bg3_depth_kind(&d, about) == DEPTH_SOLID); // set 1 stays
    bg3_depth_bind(&d, 1, 1, &set, 1, offsets);
    assert(bg3_depth_kind(&d, about) == DEPTH_HOLES); // not as many places as expected
    bg3_depth_bind(&d, 1, 1, &set, 2, (uint32_t[]){0, sizeof g_material - 12});
    assert(bg3_depth_kind(&d, about) == DEPTH_HOLES); // outside of the buffer
    bg3_depth_bind(&d, 1, 1, &set, 2, offsets);
    bg3_depth_new_set(0x500);
    assert(bg3_depth_kind(&d, about) == DEPTH_HOLES);

    // Handles are used again, for something else
    for (uint64_t i = 1; i <= 9000; i++) bg3_depth_pipeline(i << 6, 1 + (uint32_t)(i % 5));
    unsigned right = 0;
    for (uint64_t i = 1; i <= 9000; i++) right += bg3_depth_about(i << 6) == 1 + (uint32_t)(i % 5);
    assert(right == 9000 && !bg3_depth_about(9001u << 6) && !bg3_depth_about(0));
    bg3_depth_pipeline(64, 0);
    assert(!bg3_depth_about(64));

    enum { A = 0x1000, B = 0x2000, C = 0x3000, D = 0x4000, E = 0x5000, F = 0x6000 };
    for (int frame = 0; frame < 5; frame++) {
        const int from = frame > 0;
        // The threads of the two passes come in any order
        for (int pass = 0; pass < 2; pass++) {
            if (pass == frame % 2) {
                assert(bg3_depth_draw(A, DEPTH_SOLID, 10, 0) == from && !bg3_depth_draw(B, DEPTH_SOLID, 10, 0));
                assert(!bg3_depth_draw(C, DEPTH_HOLES, 10, 0) && !bg3_depth_draw(D, DEPTH_CUT, 10, 0));
                assert(!bg3_depth_draw(E, DEPTH_SOLID, 10, 0) && !bg3_depth_draw(E, DEPTH_CUT, 10, 0)); // one of two is cut
                assert(!bg3_depth_draw(F, DEPTH_SOLID, 10, 0) && !bg3_depth_draw(0, DEPTH_SOLID, 10, 0)); // isn't in the picture; isn't known
            } else {
                assert(bg3_depth_draw(A, PICTURE_EITHER, 10, 0) == from && !bg3_depth_draw(B, PICTURE_EQUAL, 10, 0) && !bg3_depth_draw(C, PICTURE_EITHER, 10, 0));
                assert(!bg3_depth_draw(D, PICTURE_EITHER, 10, 0) && !bg3_depth_draw(E, PICTURE_EITHER, 10, 0) && !bg3_depth_draw(0, PICTURE_EITHER, 10, 0));
            }
        }
        bg3_depth_frame();
    }
    // The cut-out begins: drawn at once, and from the next frame on the picture keeps to it
    assert(!bg3_depth_draw(A, DEPTH_CUT, 10, 0) && bg3_depth_draw(A, PICTURE_EITHER, 10, 0));
    bg3_depth_frame();
    assert(!bg3_depth_draw(A, DEPTH_CUT, 10, 0) && !bg3_depth_draw(A, PICTURE_EITHER, 10, 0));
    bg3_depth_frame();
    // Out of the picture for a frame: not known any more
    bg3_depth_draw(A, DEPTH_SOLID, 10, 0), bg3_depth_draw(A, PICTURE_EITHER, 10, 0);
    bg3_depth_frame(), bg3_depth_frame();
    assert(!bg3_depth_draw(A, DEPTH_SOLID, 10, 0));
    // A full table only means that less is left out, and old ones make room
    for (uint64_t i = 1; i < 100000; i++) bg3_depth_draw(i << 12, DEPTH_SOLID, 1, 0);
    for (int i = 0; i < 700; i++) bg3_depth_frame();
    for (int i = 0; i < 2; i++) assert(bg3_depth_draw(0x777000000, DEPTH_SOLID, 10, 0) == i && bg3_depth_draw(0x777000000, PICTURE_EITHER, 10, 0) == i), bg3_depth_frame();
    puts("ok");
}
