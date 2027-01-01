// The game's saved values for the achievements (achievements.h), read only, on 1.2.1 and 1.4.3.
//
// The tables of the GameData manager are explained in game_flags.c, which serves 1.4.3 and also writes. Here only four kinds
// are needed and the manager is found through the game's pointer to it on either version (the same as map_chests.c).
#include "achievements.h"

#include <string.h>

#include "host.h"
#include "layout.h"
#include "platform/platform.h"

enum { TABLES = 8, TABLE_STEP = 0x60, MOST = 200000, KINDS = 4 };
static const struct { char type; uint8_t table, bytes, live; uint16_t entry; } kKinds[KINDS] = {
    {'B', 0, 1, 22, 24}, {'I', 2, 4, 28, 40}, {'F', 4, 4, 28, 40}, {'E', 6, 4, 28, 56},
};

// Only the achievements' thread comes here.
static struct { uint64_t manager; struct { uint64_t entries, map; uint32_t count, slots; } table[KINDS]; } G;

static bool peek(uint64_t at, void *out, size_t n) { return at && plat_mem_read(at, out, n); }

// The entries keep a vtable in front, so the second one proves the size of the first.
static bool read_table(int k) {
    struct { uint64_t vtable; uint32_t count, pad; uint64_t entries, map; uint32_t pad2, slots; } head;
    uint64_t first = 0, second = 1;
    if (!peek(G.manager + TABLES + (uint64_t)TABLE_STEP * kKinds[k].table, &head, sizeof head)) return false;
    if (head.count < 2 || head.count > MOST || head.slots < head.count || head.slots > 4 * MOST || !head.map) return false;
    if (!peek(head.entries, &first, 8) || !peek(head.entries + kKinds[k].entry, &second, 8) || first != second) return false;
    G.table[k].entries = head.entries, G.table[k].map = head.map, G.table[k].count = head.count, G.table[k].slots = head.slots;
    return true;
}

bool ach_live_ready(void) {
    const uint64_t at = rt_game_version == 121 ? 0x462E3D8 : rt_game_version == 143 ? 0x395DFF0 : 0;
    uint64_t slot = 0, manager = 0;
    if (!at || !peek(MOD_MAIN_BASE + at, &slot, 8) || !peek(slot, &manager, 8) || !manager) return false;
    if (manager == G.manager) return true;
    static bool told;
    G.manager = manager;
    for (int k = 0; k < KINDS; k++)
        if (!read_table(k)) {
            if (!told) told = true, rt_log("achievements: the game's saved values are not laid out as expected (%c)", kKinds[k].type);
            G.manager = 0;
            return false;
        }
    rt_log("achievements: reading %u flags of the game", G.table[0].count);
    return true;
}

bool ach_live_read(char type, uint32_t hash, uint32_t *bits) {
    int k = 0;
    while (k < KINDS && kKinds[k].type != type) k++;
    if (k == KINDS || !G.table[k].slots) return false;
    uint32_t pair[8][2], slot = hash % G.table[k].slots;
    for (uint32_t seen = 0; seen < G.table[k].slots;) {   // pairs (hash, entry), from the hash's place on up to a hole
        const uint32_t to_end = G.table[k].slots - slot, n = to_end < 8 ? to_end : 8;
        if (!peek(G.table[k].map + 8ull * slot, pair, 8ull * n)) return false;
        for (uint32_t i = 0; i < n; i++) {
            if (!pair[i][0] && !pair[i][1]) return false;
            if (pair[i][0] != hash) continue;
            *bits = 0;
            return pair[i][1] < G.table[k].count &&
                   peek(G.table[k].entries + (uint64_t)kKinds[k].entry * pair[i][1] + kKinds[k].live, bits, kKinds[k].bytes);
        }
        seen += n, slot = (slot + n) % G.table[k].slots;
    }
    return false;
}
