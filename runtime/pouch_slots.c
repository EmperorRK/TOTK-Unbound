// More places for weapons, bows and shields (TOTK_POUCH_SLOTS): 100 each in place of 20, 14 and 20.
//
// The game's code takes the length of a pouch from the list that lays out the save, so a longer list (pouch_schema.c) is
// nearly all it needs. Four parts are ours:
//
// - Sorting. The game's sort copies the items to a list on the stack with 32 nodes and their order to one with 64. An item
//   without a node is left out, and the write-back then blanks every place after the ones it got: the item is gone. The set
//   `pouch_slots` (recomp/patches-v*.txt) stops after each list is set up, and the functions here give it longer memory.
//   Comparing and writing back stay the game's. The write-back's own list has 512 nodes.
// - The save. The game must read a save in the length of the list it was served (pouch_save.c says why), so the file is
//   turned over when it opens it, and back when it has written it. On the disk a save has the game's own length unless an
//   item stands in an extra place: only such a save needs this port.
// - The number of open places. The save keeps the number the game counts, with what Hestu gave; the extra ones are added
//   on the way in and taken off on the way out. With the setting off none are added, and items in extra places wait there.
// - The game data's lists of waiting writes. Loading a save empties every pouch first, which writes each value of each place in one
//   frame, and the game aborts when a list is full. The set `pouch_slots` makes three of them longer.
//
// So the longer list is served with the setting on, or when a save of the profile has the longer pouches.
#include "pouch_slots.h"

#include <stdlib.h>
#include <string.h>

#include "boot.h"
#include "cfg.h"
#include "dirtree.h"
#include "game_files.h"
#include "host.h"
#include "platform/platform.h"
#include "pouch_save.h"
#include "pouch_schema.h"

#if __has_include("patches.h")
#include "layout.h"
#include "patches.h"
#endif

static int serving, opening, refused, long_save;   // set once, before the game runs

static const int GAMES[3] = {20, 14, 20}, LONGER[3] = {POUCH_PLACES, POUCH_PLACES, POUCH_PLACES};
static const int EXTRA[3] = {POUCH_PLACES - 20, POUCH_PLACES - 14, POUCH_PLACES - 20}, NONE[3] = {0, 0, 0};

// ---- the save's files
int pouch_slots_file(const char *leaf) {
    return !strcmp(leaf, "progress.sav") ? 0 : !strcmp(leaf, "direct_file_save_related.sav") ? 6 : -1;
}

static uint8_t *copy_of(const uint8_t *in, size_t n) {
    uint8_t *p = malloc(n ? n : 1);
    if (!p) rt_fatal("pouch: out of memory for a save of %zu bytes", n);
    return memcpy(p, in, n);
}

int pouch_slots_to_game(int file, const uint8_t *in, size_t n, uint8_t **out, size_t *out_n) {
    const char *why;
    *out = NULL;
    if (!serving && !pouch_save_is(in, n, file, POUCH_PLACES)) return 0;   // the game's, or a mod's own length
    int r = pouch_save_fit(in, n, file, serving ? LONGER : GAMES, out, out_n, &why);
    if (r == POUCH_SAVE_LOSES) {
        rt_log("pouch: a save holds items past the places this start has; it is not loaded, so that none is lost");
        return -1;
    }
    if (r == POUCH_SAVE_ODD) rt_log("pouch: a save is read as it is (%s)", why);
    if (r < 0 || file || !opening) return r == POUCH_SAVE_MADE;
    if (!*out) *out = copy_of(in, n), *out_n = n;
    pouch_save_open(*out, *out_n, EXTRA, NONE, LONGER);
    return 1;
}

int pouch_slots_to_disk(int file, const uint8_t *in, size_t n, uint8_t **out, size_t *out_n) {
    const char *why;
    uint8_t *mine = NULL;
    *out = NULL;
    if (!serving) return 0;
    if (!file && opening) {
        static const int less[3] = {20 - POUCH_PLACES, 14 - POUCH_PLACES, 20 - POUCH_PLACES}, start[3] = {8, 5, 4};
        mine = copy_of(in, n);
        if (!pouch_save_open(mine, n, less, start, GAMES)) {
            free(mine);
            return 0;
        }
    }
    int r = pouch_save_fit(mine ? mine : in, n, file, GAMES, out, out_n, &why);
    if (r == POUCH_SAVE_MADE) return free(mine), 1;
    *out = mine, *out_n = n;   // an item needs its extra place: the longer save
    return mine != NULL;
}

// ---- is there a save with the longer pouches? One on the disk has an item in an extra place (pouch_slots_to_disk).
// Only its table and the lengths are read, a tenth of it: the archive of manual saves can hold hundreds.
static int is_long(const char *path) {
    enum { HEADER = 0x20 };
    int error, yes = 0;
    PlatFile *f = plat_fs_open(path, 0, &error);
    PlatFileId id;
    if (!f) return 0;
    if (plat_file_id(f, &id) && id.size >= HEADER && id.size < 1u << 28) {
        size_t n = (size_t)id.size, table = 0;
        uint8_t *b = calloc(1, n);
        if (b && plat_file_pread(f, b, HEADER, 0) == HEADER) table = pouch_save_table(b, n);
        yes = table && plat_file_pread(f, b, (uint32_t)table, 0) == (int64_t)table;
        for (int i = 0; yes && i < pouch_ncolumns; i++) {
            size_t at = pouch_columns[i].file ? 0 : pouch_save_length_at(b, n, i);
            yes = pouch_columns[i].file || (at && plat_file_pread(f, b + at, 4, at) == 4);
        }
        yes = yes && pouch_save_is(b, n, 0, POUCH_PLACES);
        free(b);
    }
    plat_file_close(f);
    return yes;
}

static int any_long(const char *folder, int depth) {
    TreeList l = {0};
    int yes = 0;
    if (plat_fs_kind(folder) != PLAT_FS_DIR || tree_list(folder, &l)) return 0;
    for (int i = 0; i < l.count && !yes; i++) {
        const TreeEntry *e = &l.entry[i];
        if (e->kind != PLAT_FS_DIR && (e->kind != PLAT_FS_FILE || strcmp(e->name, "progress.sav"))) continue;
        if (!strcmp(e->name, "work") || !strcmp(e->name, "staging") || !strcmp(e->name, "old")) continue;   // of save-tx: not the newest save
        char *path = tree_join(folder, e->name);
        yes = e->kind == PLAT_FS_FILE ? is_long(path) : depth && any_long(path, depth - 1);
        free(path);
    }
    tree_list_free(&l);
    return yes;
}

static int saves_are_long(void) {
    static const char *const places[] = {"save", "save-tx", "quicksave"};
    int yes = 0;
    for (int i = 0; i < 3 && !yes; i++) {
        char *folder = tree_join(rt_config()->profile, places[i]);
        yes = any_long(folder, 3);
        free(folder);
    }
    return yes;
}

int pouch_slots_keep_save(void) { return cfg_bool("TOTK_POUCH_SLOTS") && rt_patch_set("pouch_slots") >= 0 && !saves_are_long(); }

#ifdef RT_PATCH_PAGE

// ---- sorting
// The item list: how many, room for how many, their pointers, the first free node (each starts with a pointer to the next)
// and the nodes. The order list: its head, how many, the first free node, the nodes, room for how many.
enum { ITEMS_ROOM = 4, ITEMS_PTRS = 8, ITEMS_FREE = 0x10, ITEMS_NODES = 0x18, ITEMS_HAD = 32 };
enum { ORDER_COUNT = 0x10, ORDER_FREE = 0x18, ORDER_NODES = 0x20, ORDER_ROOM = 0x28, ORDER_NODE = 0x18 };
#define ROOM 128
#define WEAPON 0x178   // bytes an item takes
#define OTHER 0x128
_Static_assert(ROOM >= POUCH_PLACES, "every item has a node");

// One sort at a time on a thread, and it is done with both lists when it returns.
static __thread struct { _Alignas(16) uint8_t node[ROOM * WEAPON], order[ROOM * ORDER_NODE]; uint64_t item[ROOM]; } *sorting;

static uint64_t chain(uint8_t *nodes, uint32_t size) {
    uint64_t first = (uint64_t)(uintptr_t)nodes;
    for (uint32_t i = 0; i < ROOM; i++) ST64(first + (uint64_t)i * size, i + 1 < ROOM ? first + (uint64_t)(i + 1) * size : 0);
    return first;
}

static void items(uint64_t list, uint32_t size) {
    if (LD32(list) || LD32(list + ITEMS_ROOM) != ITEMS_HAD) return;   // not the list this knows: the game's stays
    if (!sorting && !(sorting = calloc(1, sizeof *sorting))) rt_fatal("pouch: out of memory for sorting");
    uint64_t first = chain(sorting->node, size);
    ST64(list + ITEMS_PTRS, (uint64_t)(uintptr_t)sorting->item);
    ST64(list + ITEMS_FREE, first);
    ST64(list + ITEMS_NODES, first);
    ST32(list + ITEMS_ROOM, ROOM);
}

static void order(uint64_t list) {
    if (LD32(list + ORDER_COUNT) || !sorting) return;
    uint64_t first = chain(sorting->order, ORDER_NODE);
    ST64(list + ORDER_FREE, first);
    ST64(list + ORDER_NODES, first);
    ST32(list + ORDER_ROOM, ROOM);
}

// Where the lists stand in the sort functions' frames
static struct { uint32_t weapon_items, weapon_order, items, order; } frame;

static void host_weapon_items(Cpu *c) { items(c->sp + frame.weapon_items, WEAPON); }
static void host_weapon_order(Cpu *c) { order(c->sp + frame.weapon_order); }
static void host_items(Cpu *c) { items(c->sp + frame.items, OTHER); }
static void host_order(Cpu *c) { order(c->sp + frame.order); }

// A name for both versions' patch pages, as the generated C calls them (recomp/patches.py @call)
#define HOSTS(X) X(670, weapon_items) X(680, weapon_order) X(690, items) X(6a0, order)
#define X(at, fn) void f_700472b##at(Cpu *c) { host_##fn(c); } void f_7003adf##at(Cpu *c) { host_##fn(c); }
HOSTS(X)
#undef X

__attribute__((constructor)) static void pouch_slots_register(void) {
    if (rt_game_version != 121 && rt_game_version != 143) return;
    int late = rt_game_version == 143;
    frame.weapon_items = late ? 0x36c8 : 0x36b8, frame.weapon_order = late ? 0x3078 : 0x3068;
    frame.items = 0x36a8, frame.order = 0x3058;
#define X(at, fn) rt_register_host(RT_PATCH_PAGE + 0x##at, late ? f_7003adf##at : f_700472b##at);
    HOSTS(X)
#undef X
}

#endif

// ---- the save layout, before the game starts
static int schema_patch(uint8_t **raw, size_t *n, void *ctx) {
    (void)ctx;
    uint8_t *grown;
    size_t grown_n;
    const char *why;
    if (!pouch_schema_expand(*raw, *n, cfg_bool("TOTK_POUCH_SLOTS"), &grown, &grown_n, &why)) {
        rt_log("pouch: cannot grow the save layout (%s)", why);
        return 0;
    }
    free(*raw);
    *raw = grown, *n = grown_n;
    return 1;
}

int pouch_slots_schema_build(const void *in, size_t n, const void *zsdic, size_t zsdic_n, void **out, size_t *out_n) {
    *out = NULL;
    if (!in) {
        if (rt_patch_set("pouch_slots") < 0) return 0;
        long_save = saves_are_long();
        return long_save || cfg_bool("TOTK_POUCH_SLOTS");
    }
    if (!rt_patch_enabled(rt_patch_set("pouch_slots"))) return 0;   // a mod patches the sort
    return zs_rewrite("pouch: save layout", in, n, zsdic, zsdic_n, out, out_n, schema_patch, NULL);
}

void pouch_slots_served(int served) {
    int set = rt_patch_set("pouch_slots"), on = cfg_bool("TOTK_POUCH_SLOTS");
    if (set < 0) return;
    if (!served) rt_patch_switch(set, 0);
    serving = served, opening = served && on, refused = on && !served;
    if (!served && long_save)
        rt_fatal("A save holds weapons, bows or shields in the extra places, and this start cannot load them: a mod changes the same "
                 "part of the game. Turn that mod off and start again. Nothing was changed.");
    if (served) rt_log("pouch: %d weapons, bows and shields fit; the extra places are %s", POUCH_PLACES, opening ? "open" : "closed");
    else if (refused) rt_log("pouch: off for this start, the pouches keep the game's places");
}

int pouch_slots_refused(void) { return refused; }
