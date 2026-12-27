#include "../runtime/src/visible.c"
#include <assert.h>
#include <stdio.h>
int main(void) {
    Visible v = {0};
    bg3_visible_add(&v, 100, 5), bg3_visible_add(&v, 3000, 0), bg3_visible_add(&v, 7, 1);
    assert(v.draws == 3 && v.unseen == 1 && v.triangles == 3107 && v.unseen_triangles == 3000);
    assert(bg3_visible_begin(NULL, 10) == -1); // without a device nothing is counted
    bg3_visible_end(NULL, -1), bg3_visible_frame();
    puts("visible: ok");
}
