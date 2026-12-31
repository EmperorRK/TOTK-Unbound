// The Dream Home's part of the save layout. The game reads the names, types, sizes and first values of everything it
// saves from GameData/GameDataList.Product.<n>.byml, and the house code (main+0x159ece0 of 1.2.1) refuses a room table
// of another length than its own. So the larger Dream Home (runtime/dream_home.c) grows these entries of the served
// list at start: seven columns of the room table, two of the connection table, the list of rooms seen, the transient
// limit the shop's event checks, and the save's total size.
//
// BYML shares equal nodes, so an entry's array of first values may serve others too: the grown arrays are added at the
// end of the file and only the entries' own references move. Every length and value is compared with the game's first;
// a list that differs there (a mod's own larger house) is refused whole. Nothing here uses the rest of the runtime, so
// tests/house_schema_check.py runs it on its own.
#include "house_schema.h"

#include "list_grow.h"

// Hashes of the entries, as the list names them
#define ROOM_TABLE 0xae42add5u
#define LINK_TABLE 0xa102b1e7u
#define HOUSE_STRUCT 0x21095911u      // holds both tables and the rest of the house
#define LINK_A 0xb14bbc7du            // the two rooms of a connection
#define LINK_B 0x1490c82du
#define SEEN 0x8c826fcfu              // rooms seen: one bool each, true at first
#define OUTPUT_LIMIT 0xc0bbb7b2u      // MyHomeBuilder_OutputHouseNumCheck: not saved, the limit the shop checks
#define NOT_SAVED 0xffffffffu

static const struct { const char *kind; uint32_t hash; uint8_t type; int factor; uint32_t first; } COLUMNS[] = {
    {"BoolArray", 0x6920f183u, LIST_BOOL, 1, 0},   {"IntArray", 0xdef0c1e8u, LIST_INT, 1, 0},
    {"EnumArray", 0x03d73841u, 0, 1, 0},        {"Vector3Array", 0x4c0f73c3u, LIST_DICT, 1, 0},
    {"Vector3Array", 0xb2c356c9u, LIST_DICT, 1, 0}, {"Vector3Array", 0x6ff2a262u, LIST_DICT, 1, 0},
    {"Vector3Array", 0xd246120au, LIST_DICT, 1, 0},
#define ROOM_COLUMNS 7
    {"IntArray", LINK_A, LIST_INT, 3, 0xffffffffu}, {"IntArray", LINK_B, LIST_INT, 3, 0xffffffffu},
#define TABLE_COLUMNS 9
    {"BoolArray", SEEN, LIST_BOOL, 1, 1},
};
#define NCOLUMNS (sizeof COLUMNS / sizeof *COLUMNS)

// What a save grows by: four vectors, an integer and an enum a room, the two rooms of three connections a room, and two
// sets of bits kept in 32-bit words.
#define EXTRA_BYTES ((HOUSE_ROOMS - HOUSE_BASE) * (4 * 12 + 4 + 4 + 3 * 8) + 2 * (LIST_BITS(HOUSE_ROOMS) - LIST_BITS(HOUSE_BASE)))

static int zero_vector(const Doc *d, size_t at) {
    static const char *const axes[] = {"x", "y", "z"};
    for (int i = 0; i < 3; i++) {
        size_t a = list_typed(d, at, axes[i], LIST_FLOAT);
        if (!a || list_rd(d, a)) return 0;
    }
    return list_count(d, at, LIST_DICT) == 3;
}

static int grow(Doc *d, size_t entry, uint8_t type, int factor, uint32_t first) {
    size_t v = list_first(d, entry, type, (uint32_t)(HOUSE_BASE * factor));
    if (!v) return 0;
    for (int i = 0; i < HOUSE_BASE * factor; i++) {
        uint32_t x = list_rd(d, v + 4 * (size_t)i);
        if (type == LIST_DICT ? !zero_vector(d, x) : x != first) return list_bad(d, "a column's first values are not the game's");
    }
    return list_grow(d, entry, type, (uint32_t)(HOUSE_BASE * factor), (uint32_t)(HOUSE_ROOMS * factor));
}

static int expand(Doc *d) {
    size_t data, meta;
    if (!list_open(d, &data, &meta)) return 0;

    uint32_t hashes[NCOLUMNS];
    for (size_t i = 0; i < NCOLUMNS; i++) hashes[i] = COLUMNS[i].hash;
    static const uint32_t parts[] = {ROOM_TABLE, LINK_TABLE, SEEN};
    size_t house = list_record(d, data, "Struct", HOUSE_STRUCT), rooms = list_record(d, data, "Struct", ROOM_TABLE),
           links = list_record(d, data, "Struct", LINK_TABLE);
    if (!house || !rooms || !links) return list_bad(d, "no house tables");
    if (!list_members(d, house, parts, 3, 0) || !list_members(d, rooms, hashes, ROOM_COLUMNS, 1) ||
        !list_members(d, links, hashes + ROOM_COLUMNS, TABLE_COLUMNS - ROOM_COLUMNS, 1) || !list_resize(d, rooms, HOUSE_BASE, HOUSE_ROOMS) ||
        !list_resize(d, links, 3 * HOUSE_BASE, HOUSE_LINKS)) return 0;
    for (size_t i = 0; i < NCOLUMNS; i++) {
        size_t e = list_record(d, data, COLUMNS[i].kind, COLUMNS[i].hash), file = e ? list_number(d, e, "SaveFileIndex") : 0;
        if (!file || list_rd(d, file)) return list_bad(d, "a column is missing or saved elsewhere");
        if (!(COLUMNS[i].type ? grow(d, e, COLUMNS[i].type, COLUMNS[i].factor, COLUMNS[i].first) : list_resize(d, e, HOUSE_BASE, HOUSE_ROOMS))) return 0;
    }

    size_t limit = list_record(d, data, "Int", OUTPUT_LIMIT), first = limit ? list_number(d, limit, "DefaultValue") : 0,
           file = limit ? list_number(d, limit, "SaveFileIndex") : 0;
    if (!first || list_rd(d, first) != HOUSE_BASE || !file || list_rd(d, file) != NOT_SAVED)
        return list_bad(d, "the shop's limit is not the game's");
    list_wr(d, first, HOUSE_ROOMS);

    return list_save_larger(d, meta, 0, EXTRA_BYTES);
}

int house_schema_expand(const uint8_t *raw, size_t n, uint8_t **out, size_t *out_n, const char **why) {
    return list_expand(raw, n, 4 * NCOLUMNS + 5 * (NCOLUMNS + 2 * 2) * (HOUSE_ROOMS + 4), expand, out, out_n, why);
}
