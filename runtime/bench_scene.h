// The recorder samples the same locked snapshot as the weather effects. Only the scene label leaves the game.
#pragma once
#include <math.h>
#include "world_state.h"

typedef struct {
    unsigned samples;
    int missing, other;
    float start[3];
} BenchScene;

static inline void bench_scene_sample(BenchScene *scene, const WorldState *world) {
    float x = world->player[0], y = world->player[1], z = world->player[2];
    if (!world->ok || world->covered || world->paused || !isfinite(x) || !isfinite(y) || !isfinite(z) ||
        (x == 0 && y == 0 && z == 0)) {
        scene->missing = 1;
        return;
    }
    // A small circle around the plaza above the shelter. The height band excludes the shelter and rooftops.
    // Stay within two metres of the starting point so a walk across the plaza does not qualify.
    float dx = x + 254, dz = z + 102;
    if (world->cave > 0.1f || y < 120 || y > 128 || dx * dx + dz * dz > 16 * 16)
        scene->other = 1;
    if (!scene->samples) {
        scene->start[0] = x;
        scene->start[1] = y;
        scene->start[2] = z;
    }
    dx = x - scene->start[0];
    float dy = y - scene->start[1];
    dz = z - scene->start[2];
    if (dx * dx + dy * dy + dz * dz > 4) scene->other = 1;
    scene->samples++;
}

static inline const char *bench_scene_label(const BenchScene *scene, int flight) {
    if (flight || scene->other) return "Other scene";
    if (scene->missing || scene->samples < 2) return 0;
    return "Lookout Landing";
}
