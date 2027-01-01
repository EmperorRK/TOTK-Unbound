// Saves with the game's pouches and saves with longer ones, one from the other.
//
// A save starts with a header (magic, layout version, where the values start), then pairs of a hash and a value in
// sections by type, each opened by a pair with hash 0. bool, int, float, enum and uint stand in the pair; of any other
// type the pair holds the place of the value in the file, an array there being its length and then its values. So an
// array can be made longer or shorter by moving what follows it and correcting the places in the pairs.
//
// The game itself copies as many values as both lengths allow, without regard to the second inventory, which starts in
// the middle of every pouch array. That puts its items among the first inventory's, and drops what does not fit.
// Nothing here uses the rest of the runtime, so tests/pouch_save_check.py runs it on its own.
#include "pouch_save.h"

#include <stdlib.h>
#include <string.h>

#include "pouch_schema.h"

#define MAGIC 0x01020304u
#define HEADER 0x20
enum { SECTIONS = 33 };
#define INLINE_SECTIONS (1ull << 0 | 1ull << 2 | 1ull << 4 | 1ull << 6 | 1ull << 20)   // bool, int, float, enum, uint
static const uint8_t SECTION_OF[] = {[POUCH_INT] = 3, [POUCH_ENUM] = 7, [POUCH_BOOL] = 1, [POUCH_NAME] = 17};

typedef struct { size_t at, old, new_; int column; } Part;   // an array: its place, its bytes with the length word
#define MAX_COLUMNS 32

static uint32_t get(const uint8_t *p, size_t at) {
    uint32_t v;
    memcpy(&v, p + at, 4);
    return v;
}
static void put(uint8_t *p, size_t at, uint32_t v) { memcpy(p + at, &v, 4); }

static size_t size_of(int kind, uint32_t n) {
    return 4 + (kind == POUCH_BOOL ? (size_t)(n + 31) / 32 * 4 : (size_t)n * (kind == POUCH_NAME ? 64 : 4));
}

static size_t values_of(const uint8_t *in, size_t n) {   // where the values start, or 0
    if (n < HEADER + 8 || get(in, 0) != MAGIC) return 0;
    size_t at = get(in, 8);
    return at > HEADER && at <= n && !((at - HEADER) & 7) ? at : 0;
}

// The pair of a hash in a section; 0 when it is not there.
static size_t pair_of(const uint8_t *in, size_t values, uint32_t hash, int section) {
    int s = -1;
    for (size_t e = HEADER; e < values; e += 8) {
        uint32_t h = get(in, e);
        if (!h) s++;
        else if (h == hash) return s == section ? e : 0;
    }
    return 0;
}

// The array of a pouch column: where it is and how many places an inventory has in it; 0 when it is not there or whole.
static size_t column(const uint8_t *in, size_t n, size_t values, const PouchColumn *c, uint32_t *places) {
    size_t e = pair_of(in, values, c->hash, SECTION_OF[c->kind]), at = e ? get(in, e + 4) : 0;
    if (at < values || at > n - 4) return 0;
    uint32_t len = get(in, at);
    if (!len || len & 1 || len > 0x10000 || size_of(c->kind, len) > n - at) return 0;
    *places = len / 2;
    return at;
}

static int bit(const uint8_t *in, size_t at, uint32_t i) { return get(in, at + 4 + i / 32 * 4) >> (i & 31) & 1; }

// Does value i of a column belong to an item?
static int holds(const uint8_t *in, size_t at, int kind, uint32_t i) {
    if (kind == POUCH_BOOL) return bit(in, at, i);
    return kind == POUCH_NAME ? in[at + 4 + (size_t)i * 64] != 0 : get(in, at + 4 + (size_t)i * 4) != 0xffffffffu;
}

static int by_place(const void *a, const void *b) {
    size_t x = ((const Part *)a)->at, y = ((const Part *)b)->at;
    return x < y ? -1 : x > y;
}

int pouch_save_fit(const uint8_t *in, size_t n, int file, const int places[3], uint8_t **out, size_t *out_n, const char **why) {
    Part part[MAX_COLUMNS];
    int parts = 0, same = 1;
    size_t values = values_of(in, n), size = n;
    *out = NULL, *why = "";
    if (!values) return *why = "not a game save", POUCH_SAVE_ODD;
    for (int i = 0; i < pouch_ncolumns; i++) {
        const PouchColumn *c = &pouch_columns[i];
        if (c->file != file) continue;
        uint32_t has, to = (uint32_t)places[c->pouch];
        size_t at = column(in, n, values, c, &has);
        if (!at || parts == MAX_COLUMNS) return *why = "a pouch is not laid out as the game's", POUCH_SAVE_ODD;
        // An enum's empty value is not known here; its place is empty when the name is.
        for (uint32_t k = to; k < has && c->kind != POUCH_ENUM; k++)
            if (holds(in, at, c->kind, k) || holds(in, at, c->kind, has + k)) return POUCH_SAVE_LOSES;
        part[parts++] = (Part){at, size_of(c->kind, 2 * has), size_of(c->kind, 2 * to), i};
        size += part[parts - 1].new_ - part[parts - 1].old;
        same &= has == to;
    }
    if (same) return POUCH_SAVE_SAME;
    qsort(part, (size_t)parts, sizeof *part, by_place);
    for (int i = 1; i < parts; i++)
        if (part[i].at < part[i - 1].at + part[i - 1].old) return *why = "two pouch columns share a place", POUCH_SAVE_ODD;

    uint8_t *o = malloc(size);
    if (!o) return *why = "no memory", POUCH_SAVE_ODD;
    size_t from = 0, to = 0;
    for (int i = 0; i < parts; i++) {
        const Part *p = &part[i];
        const PouchColumn *c = &pouch_columns[p->column];
        memcpy(o + to, in + from, p->at - from);
        to += p->at - from;
        uint32_t has = get(in, p->at) / 2, want = (uint32_t)places[c->pouch], keep = has < want ? has : want;
        put(o, to, 2 * want);
        memset(o + to + 4, 0, p->new_ - 4);
        for (uint32_t k = 0; k < 2 * want; k++) {
            uint32_t slot = k % want, i_in = (k / want) * has + slot;
            if (c->kind == POUCH_BOOL) {
                if (slot < keep && bit(in, p->at, i_in)) put(o, to + 4 + k / 32 * 4, get(o, to + 4 + k / 32 * 4) | 1u << (k & 31));
            } else if (c->kind == POUCH_NAME) {
                if (slot < keep) memcpy(o + to + 4 + (size_t)k * 64, in + p->at + 4 + (size_t)i_in * 64, 64);
            } else {
                uint32_t none = c->kind == POUCH_ENUM ? 0xb6eede09u : 0xffffffffu;   // murmur3("None")
                put(o, to + 4 + (size_t)k * 4, slot < keep ? get(in, p->at + 4 + (size_t)i_in * 4) : none);
            }
        }
        from = p->at + p->old, to += p->new_;
    }
    memcpy(o + to, in + from, n - from);

    int s = -1;
    for (size_t e = HEADER; e < values; e += 8) {
        if (!get(in, e)) {
            s++;
            continue;
        }
        if (s < 0 || s >= SECTIONS) {
            free(o);
            return *why = "more types than the game has", POUCH_SAVE_ODD;
        }
        size_t at = get(in, e + 4), moved = at;
        if (INLINE_SECTIONS >> s & 1 || at < values) continue;
        for (int i = 0; i < parts && part[i].at < at; i++) moved += part[i].new_ - part[i].old;
        put(o, e + 4, (uint32_t)moved);
    }
    *out = o, *out_n = size;
    return POUCH_SAVE_MADE;
}

int pouch_save_used(const uint8_t *in, size_t n, int used[3]) {
    size_t values = values_of(in, n);
    if (!values) return 0;
    memset(used, 0, 3 * sizeof *used);
    for (int i = 0; i < pouch_ncolumns; i++) {
        const PouchColumn *c = &pouch_columns[i];
        uint32_t has;
        if (c->file || c->kind == POUCH_ENUM) continue;
        size_t at = column(in, n, values, c, &has);
        if (!at) return 0;
        for (uint32_t k = 0; k < has; k++)
            if ((holds(in, at, c->kind, k) || holds(in, at, c->kind, has + k)) && (int)k >= used[c->pouch]) used[c->pouch] = (int)k + 1;
    }
    return 1;
}

size_t pouch_save_table(const uint8_t *in, size_t n) { return values_of(in, n); }

size_t pouch_save_length_at(const uint8_t *in, size_t n, int i) {
    const PouchColumn *c = &pouch_columns[i];
    size_t values = values_of(in, n), e = values ? pair_of(in, values, c->hash, SECTION_OF[c->kind]) : 0, at = e ? get(in, e + 4) : 0;
    return at < values || at > n - 4 ? 0 : at;
}

int pouch_save_is(const uint8_t *in, size_t n, int file, int places) {
    size_t values = values_of(in, n);
    for (int i = 0; values && i < pouch_ncolumns; i++) {
        uint32_t has;
        if (pouch_columns[i].file == file && (!column(in, n, values, &pouch_columns[i], &has) || has != (uint32_t)places)) return 0;
    }
    return values != 0;
}

int pouch_save_open(uint8_t *save, size_t n, const int add[3], const int least[3], const int most[3]) {
    size_t values = values_of(save, n), at[3];
    if (!values) return 0;
    for (int i = 0; i < 3; i++) {
        size_t e = pair_of(save, values, pouches[i].valid, SECTION_OF[POUCH_INT]);
        at[i] = e ? get(save, e + 4) : 0;
        if (at[i] < values || at[i] > n - 12 || get(save, at[i]) != 2) return 0;
    }
    for (int i = 0; i < 3; i++) {
        int v = (int)get(save, at[i] + 4) + add[i];
        put(save, at[i] + 4, (uint32_t)(v < least[i] ? least[i] : v > most[i] ? most[i] : v));
    }
    return 1;
}
