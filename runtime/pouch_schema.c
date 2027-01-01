// The weapon, bow and shield pouches' part of the save layout. A pouch is a table kept as one array a column, each with
// 2 * places values: the inventory in use first, then a second one. The place of a value is inventory * places + slot,
// so a longer pouch also moves the second inventory (runtime/pouch_save.c puts it right in a save made before).
//
// All or nothing: every length and first value is compared with the game's, and a list that differs (a mod's own longer
// pouch) is refused. Nothing here uses the rest of the runtime, so tests/pouch_schema_check.py runs it on its own.
#include "pouch_schema.h"

#include "list_grow.h"

enum { WEAPON, BOW, SHIELD };
const Pouch pouches[3] = {{0x11fbdccau, 0xd7a3f6bau, 20, 8}, {0x6270aaa3u, 0xc61785c2u, 14, 5},
                          {0x0e96c599u, 0x05271e7du, 20, 4}};
const PouchColumn pouch_columns[] = {
    {0x65efd0beu, POUCH_NAME, 0, WEAPON}, {0xdd846288u, POUCH_ENUM, 0, WEAPON}, {0xfda1d214u, POUCH_INT, 0, WEAPON},   // name, bonus, its value
    {0x8b12d062u, POUCH_INT, 0, WEAPON},  {0x12ffda6bu, POUCH_INT, 0, WEAPON},  {0xbf321621u, POUCH_INT, 0, WEAPON},   // life, extra life
    {0x80707cadu, POUCH_NAME, 0, WEAPON}, {0x6796852bu, POUCH_INT, 0, WEAPON},                                         // fused part, its life
    {0x61baf5a4u, POUCH_INT, 6, WEAPON},  {0xf69832bau, POUCH_BOOL, 6, WEAPON},
    {0x791c4a0bu, POUCH_NAME, 0, BOW},    {0xd59aeed5u, POUCH_ENUM, 0, BOW},    {0xdfd216f2u, POUCH_INT, 0, BOW},
    {0x60589200u, POUCH_INT, 0, BOW},
    {0x273190f4u, POUCH_NAME, 0, SHIELD}, {0x464b410cu, POUCH_ENUM, 0, SHIELD}, {0xa6a38304u, POUCH_INT, 0, SHIELD},
    {0xc3416d19u, POUCH_INT, 0, SHIELD},  {0x0c1dafcbu, POUCH_INT, 0, SHIELD},
    {0xc95833d9u, POUCH_NAME, 0, SHIELD}, {0x7a20968bu, POUCH_INT, 0, SHIELD},
    {0xd093f1d4u, POUCH_INT, 6, SHIELD},  {0xeb5ca594u, POUCH_BOOL, 6, SHIELD},
};
#define NCOLUMNS (sizeof pouch_columns / sizeof *pouch_columns)
const int pouch_ncolumns = NCOLUMNS;

static const struct { const char *kind; uint8_t type; } KINDS[] = {
    [POUCH_INT] = {"IntArray", LIST_INT}, [POUCH_ENUM] = {"EnumArray", 0},
    [POUCH_BOOL] = {"BoolArray", LIST_BOOL}, [POUCH_NAME] = {"String64Array", LIST_STRING}};

static uint32_t bytes(int kind, uint32_t n) { return kind == POUCH_BOOL ? LIST_BITS(n) : n * (kind == POUCH_NAME ? 64 : 4); }

static int empty(const Doc *d, uint8_t type, uint32_t x) {   // what a place without an item holds
    const char *s = type == LIST_STRING ? list_string(d, x) : NULL;
    return type == LIST_STRING ? s && !*s : x == (type == LIST_INT ? 0xffffffffu : 0);
}

// The open places a new game starts with: one number an inventory, both the same. Only the first is ours to raise, so the
// entry gets an array of its own.
static int open_more(Doc *d, size_t data, const Pouch *p) {
    size_t e = list_record(d, data, "IntArray", p->valid), v = e ? list_first(d, e, LIST_INT, 2) : 0;
    if (!v || list_rd(d, v) != (uint32_t)p->open) return list_bad(d, "a pouch starts with other open places than the game's");
    if (!list_grow(d, e, LIST_INT, 2, 2)) return 0;
    list_wr(d, d->n - 8, (uint32_t)(p->open + POUCH_PLACES - p->places));
    return 1;
}

static int expand(Doc *d) {
    size_t data, meta;
    uint32_t extra[7] = {0};
    if (!list_open(d, &data, &meta)) return 0;
    for (int i = 0; i < 3; i++) {
        size_t e = list_record(d, data, "Struct", pouches[i].content);
        if (!e) return list_bad(d, "a pouch is missing");
        if (!list_resize(d, e, (uint32_t)pouches[i].places, POUCH_PLACES)) return 0;
    }
    for (size_t i = 0; i < NCOLUMNS; i++) {
        const PouchColumn *c = &pouch_columns[i];
        uint32_t from = 2 * (uint32_t)pouches[c->pouch].places, to = 2 * POUCH_PLACES;
        uint8_t type = KINDS[c->kind].type;
        size_t e = list_record(d, data, KINDS[c->kind].kind, c->hash), file = e ? list_number(d, e, "SaveFileIndex") : 0;
        if (!file || list_rd(d, file) != c->file) return list_bad(d, "a column is missing or saved elsewhere");
        if (!type) {
            if (!list_resize(d, e, from, to)) return 0;
        } else {
            size_t v = list_first(d, e, type, from);
            for (uint32_t k = 0; v && k < from; k++)
                if (!empty(d, type, list_rd(d, v + 4 * (size_t)k))) return list_bad(d, "a column's first values are not the game's");
            if (!v || !list_grow(d, e, type, from, to)) return 0;
        }
        extra[c->file] += bytes(c->kind, to) - bytes(c->kind, from);
    }
    return list_save_larger(d, meta, 0, extra[0]) && list_save_larger(d, meta, 6, extra[6]);
}

static int expand_open(Doc *d) {
    size_t data, meta;
    if (!expand(d) || !list_open(d, &data, &meta)) return 0;
    for (int i = 0; i < 3; i++)
        if (!open_more(d, data, &pouches[i])) return 0;
    return 1;
}

int pouch_schema_expand(const uint8_t *raw, size_t n, int open, uint8_t **out, size_t *out_n, const char **why) {
    return list_expand(raw, n, NCOLUMNS * (16 + 5 * 2 * POUCH_PLACES) + 3 * 32, open ? expand_open : expand, out, out_n, why);
}
