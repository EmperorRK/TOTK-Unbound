// Exercise the recorder's position samples without loading a game.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bench_scene.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

int main(void) {
    WorldState plaza = {.ok = 1, .player = {-254, 124, -102}};
    BenchScene scene = {0};
    CHECK(!bench_scene_label(&scene, 0));
    CHECK(!strcmp(bench_scene_label(&scene, 1), "Other scene"));
    bench_scene_sample(&scene, &plaza);
    CHECK(!bench_scene_label(&scene, 0));
    bench_scene_sample(&scene, &plaza);
    CHECK(!strcmp(bench_scene_label(&scene, 0), "Lookout Landing"));
    CHECK(!strcmp(bench_scene_label(&scene, 1), "Other scene"));

    WorldState unknown[] = {{0}, {.ok = 1}, {.ok = 1, .player = {NAN, 124, -102}},
                            {.ok = 1, .player = {-254, INFINITY, -102}}, plaza, plaza};
    unknown[4].covered = 1;
    unknown[5].paused = 1;
    for (unsigned i = 0; i < sizeof unknown / sizeof *unknown; ++i) {
        BenchScene partial = scene;
        bench_scene_sample(&partial, &unknown[i]);
        CHECK(!bench_scene_label(&partial, 0));
    }

    WorldState other[] = {
        {.ok = 1, .player = {-254, 113, -98}},  // shelter
        {.ok = 1, .player = {-254, 140, -102}},
        {.ok = 1, .player = {-249, 124, -52}},  // stable
        {.ok = 1, .player = {-299, 124, -143}}, // tower
        {.ok = 1, .player = {-206, 125, -77}},  // shop
        {.ok = 1, .player = {-254, 124, -102}, .cave = 1},
    };
    for (unsigned i = 0; i < sizeof other / sizeof *other; ++i) {
        BenchScene outside = {0};
        bench_scene_sample(&outside, &other[i]);
        bench_scene_sample(&outside, &other[i]);
        CHECK(!strcmp(bench_scene_label(&outside, 0), "Other scene"));
    }
    WorldState moved = plaza;
    moved.player[0] += 5;
    bench_scene_sample(&scene, &moved);
    bench_scene_sample(&scene, &plaza);
    CHECK(!strcmp(bench_scene_label(&scene, 0), "Other scene"));
    puts("bench scene: ok");
    return 0;
}
