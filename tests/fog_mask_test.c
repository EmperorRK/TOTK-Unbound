// runtime/fog_mask.c: what a Hero's Path clears on the map.
// Build and run: clang -std=gnu2x -Iruntime tests/fog_mask_test.c -o fog_mask_test && ./fog_mask_test
#include <stdio.h>
#include <stdlib.h>

#include "../runtime/fog_mask.c"

static int checks, failures;
#define CHECK(x) (checks++, (x) ? (void)0 : (void)(failures++, printf("line %d: %s\n", __LINE__, #x)))

static uint32_t word(int x, int z, int layer, int warp) {
    return (uint32_t)abs(z) << 20 | (uint32_t)(z < 0) << 19 | (uint32_t)abs(x) << 6 | (uint32_t)(x < 0) << 5 |
           (uint32_t)layer << 3 | (uint32_t)warp << 2;
}
static FogMask m;
static int at(int layer, int x, int z) { return m.seen[layer][(z + FOG_H * FOG_CELL / 2) / FOG_CELL][(x + FOG_W * FOG_CELL / 2) / FOG_CELL]; }
static void path(const uint32_t *w, uint32_t n) { fog_mask_clear(&m), fog_mask_add(&m, w, n); }

int main(void) {
    float x, z;
    int layer, warp;
    CHECK(fog_point(word(-3473, 2175, 1, 1), &x, &z, &layer, &warp) && x == -3473 && z == 2175 && layer == 1 && warp == 1);
    CHECK(fog_point(word(12, -4000, 2, 0), &x, &z, &layer, &warp) && x == 12 && z == -4000 && layer == 2 && !warp);
    CHECK(!fog_point(0, &x, &z, &layer, &warp) && !fog_point(3u << 3 | 64, &x, &z, &layer, &warp));

    path((uint32_t[]){word(1000, -2000, 1, 0)}, 1);
    CHECK(at(1, 1000, -2000) == 255 && at(1, 1090, -2000) == 255);        // all of it near the point
    CHECK(at(1, 1150, -2000) > 0 && at(1, 1150, -2000) < 255);            // the soft edge
    CHECK(!at(1, 1230, -2000) && !at(1, 1000, -1770) && !at(1, 1000, 2000) && !at(1, -1000, -2000));
    CHECK(!at(0, 1000, -2000) && !at(2, 1000, -2000));                    // each layer by itself

    const uint32_t flight[] = {word(0, 48, 0, 0), word(500, 48, 0, 0)};
    path(flight, 2);
    for (int i = 0; i <= 500; i += 20) CHECK(at(0, i, 48) == 255);         // the way between two points
    path((uint32_t[]){word(0, 48, 0, 1), word(500, 48, 0, 0)}, 2);
    CHECK(at(0, 0, 48) == 255 && at(0, 500, 48) == 255 && !at(0, 250, 48));  // a fast travel clears nothing on its way
    path((uint32_t[]){word(0, 48, 0, 0), word(900, 48, 0, 0)}, 2);
    CHECK(!at(0, 450, 48));                                                // nor does a jump
    path((uint32_t[]){word(0, 48, 0, 0), word(500, 48, 1, 0)}, 2);
    CHECK(!at(0, 250, 48) && !at(1, 250, 48));                              // nor a change of layer

    // In parts it comes out the same, and what adds nothing is no change
    static FogMask whole;
    uint32_t walk[400];
    for (int i = 0; i < 400; i++) walk[i] = word(-5990 + i * 30, 3000 - i * 15, 1, i % 97 == 0);
    path(walk, 400);
    whole = m;
    fog_mask_clear(&m);
    for (uint32_t i = 0; i < 400; i += 7) fog_mask_add(&m, walk + i, 400 - i < 7 ? 400 - i : 7);
    CHECK(!memcmp(m.seen, whole.seen, sizeof m.seen) && m.used == 400);
    uint32_t before = m.changes;
    fog_mask_add(&m, walk + 399, 1);
    CHECK(m.changes == before);
    // The edges of the world, and points past them
    path((uint32_t[]){word(5999, 4095, 1, 1), word(-6000, -4095, 1, 1), word(8191, 4095, 1, 1), word(-8191, -4095, 1, 0)}, 4);
    CHECK(at(1, 5999, 4090) == 255 && at(1, -6000, -4095) == 255);

    // The longest path the game keeps
    enum { MOST = 153600 };
    uint32_t *many = malloc(MOST * sizeof *many);
    for (int i = 0; i < MOST; i++) many[i] = word((i * 37) % 11900 - 5950, (i * 7919) % 8000 - 4000, i % 3, 0);
    path(many, MOST);
    CHECK(m.used == MOST && at(1, 0, 0) == 255);
    free(many);

    // Where the map is drawn, from tiles the game drew on 1.2.1: at rest, zoomed out to the world's edge (the picture
    // stops at x 3300 with the screen still at 3473), and gliding after a scroll that is up to 360 m ahead
    FogPlace p = {0};
    #define NEAR(a, b) (fabsf((a) - (b)) < 0.5f)
    fog_place_step(&p, -817.38f, 567.78f, 0.84f, 3473.072f, 2175.929f);
    CHECK(NEAR(p.cx, 3473.07f) && NEAR(p.cz, 2175.93f));
    fog_place_step(&p, -317.49f, 250.85f, 0.37113f, 3473.072f, 2175.929f);
    fog_place_step(&p, -240.f, 202.78f, 0.3f, 3473.072f, 2175.929f);
    CHECK(NEAR(p.cx, 3300) && NEAR(p.cz, 2175.93f));
    float tile = -240.f, want = 3420.f;
    while (tile < 101.72f) {
        tile += 9.f, want -= 40.f;
        fog_place_step(&p, tile, 202.78f, 0.3f, want, 2175.929f);
        CHECK(NEAR(p.cx, 2500.f - tile / 0.3f) && NEAR(p.cz, 2175.93f));
    }
    for (int i = 0; i < 20; i++) fog_place_step(&p, -1340.21f, -97.22f, 0.3f, 1967.362f, 2175.929f);   // another tile first
    CHECK(NEAR(p.cx, 1967.36f) && NEAR(p.cz, 2175.93f));
    FogPlace out = {0};   // opened zoomed out beside the edge
    fog_place_step(&out, -240.f, 202.78f, 0.3f, 4900.f, 2175.929f);
    CHECK(NEAR(out.cx, 3300));
    for (int i = 0; i < 20; i++) fog_place_step(&p, 159.79f, 202.78f, 0.3f, -3032.64f, 2175.929f);   // a jump, then rest
    CHECK(NEAR(p.cx, -3032.63f));
    printf("fog mask: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
