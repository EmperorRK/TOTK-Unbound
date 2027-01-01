// The rules of More dropped items (runtime/loot_limit.c) against a made-up component and pool:
//   clang -std=gnu11 -Iruntime tests/loot_limit_test.c -o <out> && <out>      opens no game and reads no game files
#include <stdio.h>
#include <string.h>
#define RT_PATCH_PAGE 0
static unsigned char main_image[0x4800000];
#include "host.h"
static int version_played;   // a constant in the game
#define rt_game_version version_played
#undef MOD_MAIN_BASE
#define MOD_MAIN_BASE ((uint64_t)(uintptr_t)main_image)
#include "../runtime/loot_limit.c"

void rt_log(const char *f, ...) { (void)f; }
void rt_register_host(uint64_t at, void (*fn)(Cpu *)) { (void)at, (void)fn; }

static int fails;
#define CHECK(ok) ((ok) ? (void)0 : (void)(fails++, printf("FAIL on %d, line %d: %s\n", rt_game_version, __LINE__, #ok)))

static _Alignas(8) uint8_t component[0x600], pool[0x40];
static uint64_t pool_at, manager[8], heap[24], allocator[0x400], manager_at;
static _Alignas(8) uint32_t piece[2];
static void memory(uint32_t mib) {   // the largest piece is in row 20, class 7; a smaller row and class are filled too
    uint32_t *bits = (uint32_t *)(void *)((uint8_t *)allocator + 0x40);
    bits[0] = 1u << 20 | 1u << 3, bits[1 + 20] = 1u << 7 | 1, bits[1 + 3] = 1u << 30;
    allocator[(RT_V143 ? 0xc0 : 0xb0) / 8 + 20 * 32 + 7] = (uint64_t)(uintptr_t)piece;
    piece[0] = 0xd15ab1ed, piece[1] = (mib << 20) / (RT_V143 ? 8 : 4);
}
static Cpu cpu;
static uint32_t *field(int group, int at) { return (uint32_t *)(void *)(component + GROUPS + group * GROUP_SIZE + at); }
static int changed(int group) { return component[GROUPS + group * GROUP_SIZE + CHANGED] & 1; }

// One update as the game does it: the new ones join, a changed group gives up its oldest. What the game compares with is asked as the patches do.
static uint32_t update(int group, uint32_t more, uint32_t used) {
    *(uint32_t *)(void *)(pool + 0x3c) = used;
    *field(group, NEW_COUNT) = more;
    if (more) component[GROUPS + group * GROUP_SIZE + CHANGED] |= 1;
    cpu.x[20] = (uint64_t)(uintptr_t)component;
    host_update(&cpu);
    uint32_t *count = field(group, COUNT), limit, again;
    *count += more, *field(group, NEW_COUNT) = 0;
    cpu.x[RT_V143 ? 28 : 23] = (uint64_t)group;
    cpu.x[RT_V143 ? 8 : 9] = *field(group, LIMIT);
    host_limit(&cpu);
    limit = (uint32_t)cpu.x[RT_V143 ? 8 : 9];
    cpu.x[9] = *field(group, LIMIT), cpu.x[24] = (uint64_t)(uintptr_t)field(group, LIMIT);
    if (RT_V143) host_limit_again(&cpu);
    else host_limit(&cpu);
    again = (uint32_t)cpu.x[9];
    CHECK(limit == again);
    if (changed(group) && *count > limit) *count = limit;
    component[GROUPS + group * GROUP_SIZE + CHANGED] &= 0xfe;
    return *count;
}

static void rules(int version) {
    static const uint32_t game[12] = {10, 21, 21, 20, 15, 1, 15, 5, 10, 10, 70, 15};
    rt_game_version = version;
    memset(component, 0, sizeof component);
    pool_at = (uint64_t)(uintptr_t)pool;
    *(uint64_t *)(void *)(main_image + (RT_V143 ? 0x395dbd0 : 0x462e120)) = (uint64_t)(uintptr_t)&pool_at;
    manager[6] = (uint64_t)(uintptr_t)heap, heap[22] = (uint64_t)(uintptr_t)allocator, manager_at = (uint64_t)(uintptr_t)manager;
    uint64_t *actors = (uint64_t *)(void *)(main_image + (RT_V143 ? 0x395e008 : 0x4722920));
    *actors = (uint64_t)(uintptr_t)(RT_V143 ? &manager_at : manager);
    memory(100);
    for (int i = 0; i < 12; i++) *field(i, LIMIT) = game[i], *field(i, 0) = (uint32_t)i;
    for (int i = 0; i < 12; i++) {
        uint32_t most = i == 4 ? 31 : i >= 1 && i <= 3 ? 63 : game[i], base = game[i];
        CHECK(update(i, 200, 299) == most);              // room: the raised limit, and the game's for the other groups
        CHECK(update(i, 1, 299) == most);
        if (most == base) continue;
        *field(i, COUNT) = 25;
        CHECK(update(i, 0, 300) == 25);                  // filling up: nothing goes, nothing grows
        CHECK(update(i, 3, 329) == 25);
        *field(i, COUNT) = 23;                           // two picked up
        CHECK(update(i, 0, 310) == 23);
        CHECK(update(i, 2, 310) == (base > 23 ? base : 23));
        CHECK(update(i, 0, 330) == base);                // full: down to the game's limit though no item came or went
        CHECK(update(i, 9, 310) == base);                // and no growth on the way back
        CHECK(update(i, 9, 299) == base + 9);
        *field(i, COUNT) = 25, memory(16);               // the same by the memory that is left, with places to spare
        CHECK(update(i, 9, 100) == (most < 34 ? most : 34));
        memory(15);
        CHECK(update(i, 0, 100) == (most < 34 ? most : 34));
        CHECK(update(i, 5, 100) == (most < 34 ? most : 34));
        memory(12);
        CHECK(update(i, 5, 100) == (most < 34 ? most : 34));
        memory(11);
        CHECK(update(i, 0, 100) == base);
        memory(100);
        CHECK(update(i, 0, 310) == base);                // either one is enough
        memory(11), piece[0] = 0;                        // the piece was just taken: the last answer holds
        CHECK(update(i, 9, 100) == base + 9);
        memory(100);
        *field(i, COUNT) = 2;
        CHECK(update(i, 1, 310) == 3);                   // below the game's limit it always grows
        CHECK(update(i, 40, 310) == base);
        *field(i, LIMIT) = 100;                          // a mod that stores more keeps it
        CHECK(update(i, 90, 200) == 100 && update(i, 20, 383) == 100);
        *field(i, LIMIT) = base, *field(i, COUNT) = 0;
    }
    CHECK(update(3, 200, 0) == 63);
    heap[22] = 0;                                        // no memory to read: the game's limits
    CHECK(update(3, 200, 0) == 20);
    heap[22] = (uint64_t)(uintptr_t)allocator;
    pool_at = 0;                                         // no pool to read: the game's limits
    CHECK(update(3, 200, 0) == 20);
}

int main(void) {
    rules(121), rules(143);
    printf("loot limits: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
