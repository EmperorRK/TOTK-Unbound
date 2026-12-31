// The Purah Pad's world map while it is open (map_view.c), for what we draw over or under it.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int floor_map;   // 1: a shrine's or temple's floor map is shown instead of the world
    int layer;       // 0 sky, 1 surface, 2 Depths
    float zoom;
    float cx, cy;    // the world point in the middle: x and the negated z
} MapView;

uint64_t map_view_screen(void);                    // the open map screen, 0 when the full map is closed (input thread)
int map_view_read(uint64_t screen, MapView *out);  // any thread; 0 when it is gone or holds no sensible view

#ifdef __cplusplus
}
#endif
