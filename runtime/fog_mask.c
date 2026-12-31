// The visited part of each map layer, drawn from the Hero's Path (fog_mask.h).
//
// Every point clears a circle: all of it within CLEAR metres, fading out to nothing at EDGE. The game takes a point about
// every 6 seconds, up to some 200 m apart in the air, so the way between two points is cleared as well, in steps of STEP.
// A long path holds many points close together (153,600 at most): only the first one in each texel draws its circle,
// which bounds the work by the ground covered instead of the hours played.
#include "fog_mask.h"

#include <math.h>
#include <string.h>

#define CLEAR 110.f
#define EDGE 190.f
#define STEP 48.f
#define JUMP 600.f   // farther apart than this, Link did not travel the ground between (a load, a respawn)

int fog_point(uint32_t word, float *x, float *z, int *layer, int *warp) {
    int l = (int)(word >> 3 & 3);
    if (!word || l >= FOG_LAYERS) return 0;
    float ax = (float)(word >> 6 & 0x1fff), az = (float)(word >> 20);
    *x = word >> 5 & 1 ? -ax : ax;
    *z = word >> 19 & 1 ? -az : az;
    *layer = l;
    *warp = (int)(word >> 2 & 1);
    return 1;
}

void fog_mask_clear(FogMask *m) {
    uint32_t changes = m->changes;
    memset(m, 0, sizeof *m);
    m->changes = changes + 1;
}

static void circle(FogMask *m, float x, float z, int layer) {
    // the texel that holds the point, and the point in texels
    float u = x / FOG_CELL + FOG_W / 2.f, v = z / FOG_CELL + FOG_H / 2.f;
    int cx = (int)floorf(u), cy = (int)floorf(v), reach = (int)(EDGE / FOG_CELL) + 1;
    if (cx < 0 || cy < 0 || cx >= FOG_W || cy >= FOG_H || m->stamped[layer][cy][cx]) return;
    m->stamped[layer][cy][cx] = 1;
    for (int row = cy - reach < 0 ? 0 : cy - reach; row <= cy + reach && row < FOG_H; row++)
        for (int col = cx - reach < 0 ? 0 : cx - reach; col <= cx + reach && col < FOG_W; col++) {
            float d = FOG_CELL * hypotf((float)col + 0.5f - u, (float)row + 0.5f - v);
            float s = d <= CLEAR ? 1.f : d >= EDGE ? 0.f : (EDGE - d) / (EDGE - CLEAR);
            uint8_t value = (uint8_t)(255.f * s * s * (3.f - 2.f * s) + 0.5f);
            if (value > m->seen[layer][row][col]) m->seen[layer][row][col] = value;
        }
    m->changes++;
}

void fog_mask_add(FogMask *m, const uint32_t *words, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        float x, z;
        int layer, warp;
        if (!fog_point(words[i], &x, &z, &layer, &warp)) continue;
        if (m->have_last && layer == m->last_layer) {
            float dx = x - m->last_x, dz = z - m->last_z, far = hypotf(dx, dz);
            if (far < JUMP)
                for (float at = STEP; at < far; at += STEP) circle(m, m->last_x + dx * at / far, m->last_z + dz * at / far, layer);
        }
        circle(m, x, z, layer);
        m->have_last = !warp, m->last_x = x, m->last_z = z, m->last_layer = layer;
    }
    m->used += n;
}

enum { GRID = 500, SETTLED = 8 };   // metres; pictures

static float nearest(float rest, float to) { return rest + GRID * roundf((to - rest) / GRID); }

static float follow(FogPlace *p, int axis, float rest, float was, float want) {
    float settled = nearest(rest, want);
    int stands = want == p->want[axis] && fabsf(settled - want) < 1.f;
    p->still[axis] = stands ? p->still[axis] + 1 : 0;
    p->want[axis] = want;
    // a jump too long to follow ends here, once the picture has come to rest where the screen wants it
    return p->still[axis] >= SETTLED ? settled : nearest(rest, was);
}

void fog_place_step(FogPlace *p, float tx, float ty, float scale, float want_x, float want_z) {
    if (!p->have) {
        // how far from the world's edge the picture stops: 810 layout units sideways (1.2.1), taken as 400 up and down
        float mx = fmaxf(6000.f - 810.f / scale, 0.f), mz = fmaxf(5000.f - 400.f / scale, 0.f);
        *p = (FogPlace){.have = 1, .cx = fminf(fmaxf(want_x, -mx), mx), .cz = fminf(fmaxf(want_z, -mz), mz),
                        .want = {want_x, want_z}};
    }
    p->cx = follow(p, 0, -tx / scale, p->cx, want_x);
    p->cz = follow(p, 1, ty / scale, p->cz, want_z);
}
