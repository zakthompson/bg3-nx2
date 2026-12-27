// What the pass that draws depth only can leave out: only what the next pass drew by itself in the frame before, with the same holes.
#include "../runtime/src/depth_pass.c"
#include <assert.h>

int main(void) {
    // Handles are used again, for something else
    for (uint64_t i = 1; i <= 9000; i++) bg3_depth_pipeline(i << 6, 1 + (int)(i % 5));
    unsigned right = 0;
    for (uint64_t i = 1; i <= 9000; i++) right += bg3_depth_kind(i << 6) == 1 + (int)(i % 5);
    assert(right == 9000 && bg3_depth_kind(9001u << 6) == DEPTH_NONE && bg3_depth_kind(0) == DEPTH_NONE);
    bg3_depth_pipeline(64, DEPTH_HOLES);
    assert(bg3_depth_kind(64) == DEPTH_HOLES);
    bg3_depth_pipeline(64, DEPTH_NONE);
    assert(bg3_depth_kind(64) == DEPTH_NONE);

    enum { A = 0x1000, B = 0x2000, C = 0x3000, D = 0x4000, E = 0x5000 };
    for (int frame = 0; frame < 5; frame++) {
        const int known = frame > 0;
        for (int late = 0; late < 2; late++) { // the threads of the two passes come in any order
            assert(bg3_depth_draw(A, DEPTH_SOLID, 10) == known && !bg3_depth_draw(A, DEPTH_HOLES, 10)); // its holes would be filled
            assert(bg3_depth_draw(B, DEPTH_SOLID, 10) == known && bg3_depth_draw(B, DEPTH_HOLES, 10) == known);
            assert(!bg3_depth_draw(C, DEPTH_SOLID, 10) && !bg3_depth_draw(D, DEPTH_SOLID, 10)); // needs the depth; does so in one of two places
            assert(!bg3_depth_draw(E, DEPTH_SOLID, 10) && !bg3_depth_draw(0, DEPTH_SOLID, 10)); // isn't in the picture; isn't known
            if (late) break;
            bg3_depth_draw(A, PICTURE_SOLID, 10), bg3_depth_draw(B, PICTURE_HOLES, 10), bg3_depth_draw(C, PICTURE_EQUAL, 10);
            bg3_depth_draw(D, PICTURE_SOLID, 10), bg3_depth_draw(D, PICTURE_EQUAL, 10), bg3_depth_draw(0, PICTURE_SOLID, 10);
        }
        bg3_depth_frame();
    }
    // Out of the picture for a frame: not known any more
    bg3_depth_frame();
    assert(!bg3_depth_draw(A, DEPTH_SOLID, 10));
    // A full table only means that less is left out
    for (uint64_t i = 1; i < 100000; i++) bg3_depth_draw(i << 12, PICTURE_SOLID, 1);
    puts("ok");
}
