// More dropped items (TOTK_MORE_DROPPED_ITEMS, patch set dropped_items): how many loose items may lie on the ground.
//
// The scene component LimiterActorCountMgr keeps 12 groups of actors, each with a limit, and its update takes the oldest
// of a group away while there are more. Four groups are loose items: the materials Link let go of, his weapons, bows and
// shields, the loot of whatever dies or breaks, and the weapons enemies let go of.
//
// What keeps the limits low is what items share with enemies, and when either runs out the game reloads the scene with an
// emergency Blood Moon: 384 places for objects that can be sensed (the game gives up from 364 in use), and the heap each
// actor's own memory comes from, in one piece. An enemy takes about 3 MiB, an item about 0.1. So the limits follow both:
//   room                                              up to 63 (31 for enemies' weapons)
//   from GROW places, or no free piece of GROW_MIB    no group grows: for a new item the oldest one goes
//   from FULL places, or no free piece of FULL_MIB    the game's own limits, 21, 21, 20 and 15
// The game's stored limits stay as they are. A mod that stores a higher one keeps at least that.
#include <stdint.h>

#include "host.h"

#if __has_include("patches.h")
#include "layout.h"
#include "patches.h"
#endif

#ifdef RT_PATCH_PAGE

enum { GROW = 300, FULL = 330, GROW_MIB = 16, FULL_MIB = 12 };
enum { GROUPS = 0x18, GROUP_SIZE = 0x78 };                                   // in the component
enum { COUNT = 0x18, NEW_COUNT = 0x60, LIMIT = 0x68, CHANGED = 0x6c };       // in a group; the new ones join at the next update
enum { FIRST = 1, LAST = 4 };
static const uint32_t g_most[LAST + 1] = {0, 63, 63, 63, 31};
static uint32_t g_limit[LAST + 1];   // what holds in this update. The game's lock on the component guards it

static uint32_t places_used(void) {
    uint64_t at = LD64(MOD_MAIN_BASE + (RT_V143 ? 0x395dbd0 : 0x462e120)), pool = at ? LD64(at) : 0;
    return pool ? LD32(pool + 0x3c) : FULL;
}

// The largest free piece of ActorInstanceHeap, in MiB; 0 when there is no heap to read. The allocator is of the kind
// heap_meter.c describes, with its records inside the heap: magic +0, size in units +4. The first piece of the highest
// class that has any is the largest to within 1/32. This takes no lock, so a list that changes meanwhile gives the last answer.
static uint32_t memory_free(void) {
    static uint32_t last;
    uint64_t actors = LD64(MOD_MAIN_BASE + (RT_V143 ? 0x395e008 : 0x4722920));
    if (RT_V143 && actors) actors = LD64(actors);
    uint64_t heap = actors ? LD64(actors + 0x30) : 0, allocator = heap ? LD64(heap + 0xb0) : 0;
    if (!allocator) return 0;
    uint32_t rows = LD32(allocator + 0x40), row = rows ? 31 - (uint32_t)__builtin_clz(rows) : 0;
    uint32_t classes = LD32(allocator + 0x44 + 4 * row);
    if (!rows || !classes) return last;
    uint64_t piece = LD64(allocator + (RT_V143 ? 0xc0 : 0xb0) + 256 * row + 8 * (31 - (uint32_t)__builtin_clz(classes)));
    if (!piece || LD32(piece) != 0xd15ab1ed) return last;
    return last = (uint32_t)(((uint64_t)LD32(piece + 4) * (RT_V143 ? 8 : 4)) >> 20);
}

// At the start of the update, with the lock held; x20 is the component. The game looks at the limits only after an actor
// came or went, so a group that is over a limit that fell is marked as changed.
static void host_update(Cpu *c) {
    uint32_t used = places_used(), room = memory_free();
    static int state = -1;
    int now = used >= FULL || room < FULL_MIB ? 2 : used >= GROW || room < GROW_MIB ? 1 : 0;
    for (int i = FIRST; i <= LAST; i++) {
        uint64_t group = c->x[20] + GROUPS + (uint64_t)i * GROUP_SIZE;
        uint32_t items = LD32(group + COUNT) + LD32(group + NEW_COUNT), game = LD32(group + LIMIT), limit = game;
        if (now == 0) limit = g_most[i];
        else if (now == 1) limit = items < g_limit[i] ? items : g_limit[i];
        g_limit[i] = limit > game ? limit : game;
        if (items > g_limit[i]) ST8(group + CHANGED, LD8(group + CHANGED) | 1);
    }
    static int logged;
    if (now != state && logged < 40)
        logged++, rt_log("loose items: %u of 384 places in use, largest free actor memory %u MiB, limits %u %u %u %u", used, room,
                         g_limit[1], g_limit[2], g_limit[3], g_limit[4]);
    state = now;
}

static uint64_t limit_of(uint32_t group, uint64_t game) { return group >= FIRST && group <= LAST ? g_limit[group] : game; }

// Before the update compares a group's count with its limit: the limit's register gets ours
static void host_limit(Cpu *c) {
    if (RT_V143) c->x[8] = limit_of((uint32_t)c->x[28], c->x[8]);
    else c->x[9] = limit_of((uint32_t)c->x[23], c->x[9]);
}
static void host_limit_again(Cpu *c) { c->x[9] = limit_of(LD32(c->x[24] - LIMIT), c->x[9]); }   // 1.4.3: x24 points at the game's limit

#define HOSTS(X) X(300, host_update) X(310, host_limit) X(320, host_limit_again)
#define X(at, fn) void f_700472b##at(Cpu *c) { fn(c); } void f_7003adf##at(Cpu *c) { fn(c); }
HOSTS(X)
#undef X
__attribute__((constructor)) static void loot_limit_register(void) {
#define X(at, fn) rt_register_host(RT_PATCH_PAGE + 0x##at, RT_V143 ? f_7003adf##at : f_700472b##at);
    HOSTS(X)
#undef X
}

#endif
