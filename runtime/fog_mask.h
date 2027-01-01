// Where the player has been, as a picture of each map layer (fog_mask.c): the fog of war on the Purah Pad's map
// (map_fog.c) shades what this leaves at 0. It is made from the points of the Hero's Path alone, with no game around it,
// so tests/fog_mask_test.c can run it.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// One texel is 16 m. The world's map is 12,000 x 10,000 m around its middle; a texel's row grows with z, southwards.
enum { FOG_LAYERS = 3, FOG_CELL = 16, FOG_W = 750, FOG_H = 625 };

typedef struct {
    uint8_t seen[FOG_LAYERS][FOG_H][FOG_W];      // 0 never near, 255 been there
    uint8_t stamped[FOG_LAYERS][FOG_H][FOG_W];   // 1: a circle was already drawn around this texel
    uint32_t used;                               // points taken in so far
    uint32_t changes;                            // grows with every change of seen
    int have_last;
    float last_x, last_z;
    int last_layer;
} FogMask;

// A point of the Hero's Path as the game packs it: bits 31-20 |z|, 19 z < 0, 18-6 |x|, 5 x < 0, 4-3 the layer (0 sky,
// 1 surface, 2 Depths), 2 the last point before a fast travel, 1 a death; whole metres. 0 when the word holds none.
int fog_point(uint32_t word, float *x, float *z, int *layer, int *warp);

void fog_mask_clear(FogMask *m);
// Takes in n more points, oldest first, and clears the ground between two that follow each other without a fast travel.
void fog_mask_add(FogMask *m, const uint32_t *words, uint32_t n);

// Where the map is drawn. The map screen's own fields run ahead of the picture: it glides after them, and stops at the
// world's edge while they go on. The tiles say it exactly, but for whole steps of their 500 m grid, so the place is
// followed from one picture to the next.
typedef struct {
    int have;
    float cx, cz;           // the world point in the picture's middle
    float want[2];          // the screen's fields at the last picture, and for how many pictures they have
    int still[2];           // stood still on what the tiles say
} FogPlace;
// One picture: tx, ty the middle of any tile in layout units from the picture's middle, +y up; scale layout units per
// metre; want_x, want_z the screen's fields.
void fog_place_step(FogPlace *p, float tx, float ty, float scale, float want_x, float want_z);

#ifdef __cplusplus
}
#endif
