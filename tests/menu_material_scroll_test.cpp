// Materials grid navigation with the same nanosecond clock as the renderer.
#include "ui/material_scroll.h"
#include <cassert>

int main() {
    MaterialScroll scroll;
    constexpr uint64_t ms = 1000000;
    assert(scroll.step(0, 1, 3, 80, 8) == 11);
    assert(scroll.step(79 * ms, 1, 11, 80, 8) == 11);
    assert(scroll.step(80 * ms, 1, 11, 80, 8) == 19);
    assert(scroll.step(85 * ms, -1, 19, 80, 8) == 11);   // reverse without waiting
    assert(scroll.step(90 * ms, 0, 11, 80, 8) == 11);
    assert(scroll.step(95 * ms, -1, 11, 80, 8) == 3);    // a new tilt after release
    assert(scroll.step(500 * ms, 0, 3, 80, 8) == 3);
    assert(scroll.step(600 * ms, 1, 3, 80, 8) == 11);
    assert(scroll.step(990 * ms, 1, 11, 80, 8) == 19);  // no backlog after a stall

    // Neither end wraps. In a short last row, land on the last available item.
    for (int n = 1; n <= 255; ++n) {
        for (int i = 0; i < n; ++i) {
            const int down = MaterialScroll{}.step(0, 1, i, n, 8);
            const int up = MaterialScroll{}.step(0, -1, i, n, 8);
            assert(down == (i / 8 == (n - 1) / 8 ? i : std::min(i + 8, n - 1)));
            assert(up == (i < 8 ? i : i - 8));
        }
    }
    assert(scroll.step(1000 * ms, 1, 0, 0, 8) == 0);
}
