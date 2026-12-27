#include "../runtime/src/visible.c"
#include <assert.h>
int main(void) {
    // Before: 1 seen, 2 and 3 not, 4 twice, seen once. Now the camera has moved by 5: 1 not seen, 2 still not, 3 seen again, the second 4 not,
    // 5 is new, one can't be told, and 6 walks by itself.
    Drawn before[] = {{4, 5, 0, {1}}, {3, 40, 0, {2}}, {1, 100, 9, {3}}, {4, 5, 2, {4}}, {2, 3000, 0, {5}}, {6, 11, 0, {6}}};
    const Drawn now[] = {{1, 100, 0, {-2}}, {2, 3000, 0, {0}}, {3, 40, 7, {-3}}, {4, 5, 0, {-1}}, {5, 60, 0, {0}}, {0, 8, 1, {0}}, {6, 11, 0, {1.5f}}};
    Visible v = {0};
    bg3_visible_compare(&v, before, 6, now, 7);
    assert(v.moved[0] == -5 && v.moved[1] == 0);
    assert(v.draws == 7 && v.triangles == 3224 && v.unseen == 5 && v.unseen_triangles == 3176);
    assert(v.known == 4 && v.known_triangles == 3145 && v.left_out == 3000 && v.back == 1 && v.back_triangles == 40);
    const float place[3] = {0};
    assert(!bg3_visible_on() && bg3_visible_begin(NULL, 10, 1, place) == -1); // without a device nothing is counted
    bg3_visible_end(NULL, -1), bg3_visible_frame();
    puts("visible: ok");
}
