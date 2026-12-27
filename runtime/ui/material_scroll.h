// Fast scrolling stops at the ends of the grid. A deliberate directional press can still wrap around.
#pragma once
#include <algorithm>
#include <stdint.h>

struct MaterialScroll {
    int held = 0;
    uint64_t next = 0;

    int step(uint64_t now, int dir, int at, int count, int columns) {
        if (!dir || !count) {
            held = 0;
            return at;
        }
        if (dir == held && now < next) return at;
        held = dir;
        next = now + 80000000ull;
        const int row = at / columns + dir;
        if (row < 0 || row > (count - 1) / columns) return at;
        return std::min(at + dir * columns, count - 1);
    }
};
