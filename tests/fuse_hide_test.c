// clang -std=gnu11 -Iruntime tests/fuse_hide_test.c -o <out> && <out>. Also run with -DVERSION_TEST=143.
#include "../runtime/fuse_hide.c"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>

#ifndef VERSION_TEST
#define VERSION_TEST 121
#endif
const int rt_game_version = VERSION_TEST;
static int enabled, shield, writes;
static Cpu cpu;

// Addresses of a player, weapon and two-part horn in a small guest address space.
#define BASE 0x7100000000ull
#define PLAYER (BASE + 0x1000)
#define SWORD (BASE + 0x3000)
#define HORN (BASE + 0x5000)
static unsigned char memory[0x8000];

static void put(uint64_t a, uint64_t value) {
    assert(a >= BASE && a - BASE <= sizeof memory - 8);
    memcpy(memory + (a - BASE), &value, 8);
}
int plat_mem_read(uint64_t a, void *out, size_t n) {
    if (a < BASE || a - BASE > sizeof memory - n) return 0;
    memcpy(out, memory + (a - BASE), n);
    return 1;
}
uint64_t frame_player_actor(void) { return PLAYER; }
uint64_t inv_doll(void) { return 0; }
int cfg_bool(const char *key) { return !strcmp(key, "TOTK_FUSE_HIDE_WEAPON") ? enabled : shield; }
const char *cfg_get(const char *key) { return NULL; }
void rt_log(const char *format, ...) {}

static void actor(uint64_t a, uint64_t link, uint32_t bits) {
    uint64_t data = a + 0x300, parts = a + 0x400, render = a + 0x700, model = a + 0x800;
    uint64_t unit = a + 0x900, vt = a + 0xb00;
    put(link + LINK_DATA, data);
    put(link + LINK_ID, 1);
    put(data + DATA_ID, 1);
    put(data + DATA_ACTOR, a);
    put(a + ACTOR_PARTS, parts);
    put(parts + PART_RENDER, render);
    put(render + 0x28, model);
    put(model + 0x20, 1);
    put(model + 0x28, model + 0x40);
    put(model + 0x40, model + 0x48);
    put(model + 0x48, unit);
    put(unit, vt);
    put(vt + 0xd8, BASE + 1);
    put(vt + 0x1c8, BASE + 2);
    put(unit + (RT_V143 ? 0x10a : 0x16a), 3);
    put(unit + (RT_V143 ? 0xe8 : 0x148), a + 0xe00);
    put(a + 0xe00, bits);
}

static uint32_t visible(uint64_t a) {
    uint32_t bits;
    assert(plat_mem_read(a + 0xe00, &bits, sizeof bits));
    return bits;
}

uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list args;
    va_start(args, n);
    uint64_t a = va_arg(args, uint64_t) - 0x900;
    unsigned i = (unsigned)va_arg(args, uint64_t);
    assert(i < 3);
    c->x[8] = 123;
    if (fn == BASE + 1) {
        va_end(args);
        assert(a == SWORD && n == 2);
        return BASE + 0x100 + 32*i;
    }
    assert(fn == BASE + 2 && n == 3);
    int show = (int)va_arg(args, uint64_t);
    va_end(args);
    assert(((visible(a) >> i) & 1) != show);
    put(a + 0xe00, visible(a) ^ (1u << i));
    writes++;
    return 0;
}

int main(void) {
    const char names[3][32] = {"Mt_Hilt", "Mt_Blade_Hide", "Mt_Blade_Hide_Seal"};
    memcpy(memory + 0x100, names, sizeof names);
    uint64_t gear = PLAYER + 0x800, piece = SWORD + 0x1000;
    put(PLAYER + ACTOR_PARTS, PLAYER + 0x400);
    put(PLAYER + 0x400 + PART_EQUIPMENT, gear);
    put(gear + COMP_OWNER, PLAYER);
    actor(SWORD, gear + EU_HELD, 1);
    put(SWORD + 0x400 + PART_PIECE, piece);
    put(piece + COMP_OWNER, SWORD);
    actor(HORN, piece + PIECE_FUSED, 5);

    enabled = 1;
    fuse_hide_step(&cpu);
    assert(visible(SWORD) == 7 && visible(HORN) == 0 && fuse_hide_held());
    assert(cpu.x[8] == 0 && writes == 4);
    fuse_hide_step(&cpu);
    assert(writes == 4);
    enabled = 0;
    fuse_hide_step(&cpu);
    assert(visible(SWORD) == 1 && visible(HORN) == 5 && !fuse_hide_held());

    // Switching away restores both actors, including a blade material already visible before the toggle.
    put(SWORD + 0xe00, 3);
    enabled = 1;
    fuse_hide_step(&cpu);
    put(gear + EU_HELD + LINK_ID, 0);
    fuse_hide_step(&cpu);
    assert(visible(SWORD) == 3 && visible(HORN) == 5 && !fuse_hide_held());

    // Removing the fuse leaves the blade visible. The old horn's address now belongs to another actor.
    put(gear + EU_HELD + LINK_ID, 1);
    fuse_hide_step(&cpu);
    put(HORN + 0x300 + DATA_ID, 2);
    fuse_hide_step(&cpu);
    assert(visible(SWORD) == 7 && visible(HORN) == 0 && !fuse_hide_held());
    // A rod keeps its gem. A shield hides the attachment but never alters the shield's own materials.
    put(HORN + 0x300 + DATA_ID, 1);
    put(SWORD + ACTOR_NAME, BASE + 0x200);
    memcpy(memory + 0x200, "Weapon_Sword_161", sizeof "Weapon_Sword_161");
    put(HORN + 0xe00, 5);
    fuse_hide_step(&cpu);
    assert(!fuse_hide_held() && visible(HORN) == 5);
    enabled = 0;
    shield = 1;
    put(SWORD + ACTOR_NAME, 0);
    put(SWORD + 0xe00, 1);
    put(gear + EU_HELD + 4*0x18 + LINK_DATA, SWORD + 0x300);
    put(gear + EU_HELD + 4*0x18 + LINK_ID, 1);
    fuse_hide_step(&cpu);
    assert(visible(SWORD) == 1 && visible(HORN) == 0);
    shield = 0;
    fuse_hide_step(&cpu);
    assert(visible(HORN) == 5 && !fuse_hide_held());
    printf("fuse hide %d passed\n", rt_game_version);
}
