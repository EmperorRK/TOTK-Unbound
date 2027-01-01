// Growing entries of the game's save layout (list_grow.h). BYML shares equal nodes, so an entry's array of first values
// may serve others too: a grown array is added at the end of the file and only the entry's own reference moves.
#include "list_grow.h"

#include <stdlib.h>
#include <string.h>

uint32_t list_rd(const Doc *d, size_t at) {
    uint32_t v;
    memcpy(&v, d->p + at, 4);
    return d->big ? __builtin_bswap32(v) : v;
}
void list_wr(Doc *d, size_t at, uint32_t v) {
    if (d->big) v = __builtin_bswap32(v);
    memcpy(d->p + at, &v, 4);
}
int list_bad(Doc *d, const char *why) {
    if (!d->why) d->why = why;
    return 0;
}

// The number of children of the node of this type at `at`, or -1. Its first word holds the type in the first byte and
// the count in the other three, in the document's byte order.
int64_t list_count(const Doc *d, size_t at, uint8_t type) {
    if (at < 16 || at > d->source - 4 || (at & 3) || d->p[at] != type) return -1;
    const uint8_t *b = d->p + at + 1;
    return d->big ? (int64_t)(b[0] << 16 | b[1] << 8 | b[2]) : (int64_t)(b[2] << 16 | b[1] << 8 | b[0]);
}

// String i of a table of strings, or NULL.
static const char *string_of(const Doc *d, uint32_t table, uint32_t i) {
    int64_t n = list_count(d, table, LIST_STRINGS);
    if (n < 0 || i >= n || table + 4 + 4 * ((uint64_t)i + 1) > d->source) return NULL;
    uint64_t at = (uint64_t)table + list_rd(d, table + 4 + 4 * (size_t)i);
    return at < d->source && memchr(d->p + at, 0, d->source - at) ? (const char *)d->p + at : NULL;
}

// Where the value of a dictionary's key lies (its type in *type), or 0.
static size_t field(const Doc *d, size_t dict, const char *key, uint8_t *type) {
    int64_t n = list_count(d, dict, LIST_DICT);
    if (n < 0 || dict + 4 + 8 * (uint64_t)n > d->source) return 0;
    for (int64_t i = 0; i < n; i++) {
        size_t e = dict + 4 + 8 * (size_t)i;
        const uint8_t *b = d->p + e;
        const char *k = string_of(d, d->keys, d->big ? (uint32_t)(b[0] << 16 | b[1] << 8 | b[2]) : (uint32_t)(b[2] << 16 | b[1] << 8 | b[0]));
        if (k && !strcmp(k, key)) {
            *type = b[3];
            return e + 4;
        }
    }
    return 0;
}

size_t list_typed(const Doc *d, size_t dict, const char *key, uint8_t type) {
    uint8_t t = 0;
    size_t at = field(d, dict, key, &t);
    return at && t == type ? at : 0;
}
size_t list_number(const Doc *d, size_t dict, const char *key) {
    uint8_t t = 0;
    size_t at = field(d, dict, key, &t);
    return at && (t == LIST_INT || t == LIST_UINT) ? at : 0;
}

// The first value of the array at `at` and its length; every child must be of `type` (0: LIST_INT or LIST_UINT).
size_t list_array(const Doc *d, size_t at, uint8_t type, uint32_t *len) {
    int64_t n = list_count(d, at, LIST_ARRAY);
    if (n < 0) return 0;
    size_t values = at + 4 + (((size_t)n + 3) & ~(size_t)3);
    if (values + 4 * (uint64_t)n > d->source) return 0;
    for (int64_t i = 0; i < n; i++) {
        uint8_t t = d->p[at + 4 + (size_t)i];
        if (type ? t != type : t != LIST_INT && t != LIST_UINT) return 0;
    }
    *len = (uint32_t)n;
    return values;
}

// The one entry of a kind with this hash, or 0: none, or two.
size_t list_record(const Doc *d, size_t data, const char *kind, uint32_t hash) {
    uint32_t n;
    size_t list = list_typed(d, data, kind, LIST_ARRAY), found = 0, v = list ? list_array(d, list_rd(d, list), LIST_DICT, &n) : 0;
    if (!v) return 0;
    for (uint32_t i = 0; i < n; i++) {
        size_t e = list_rd(d, v + 4 * (size_t)i), h = list_number(d, e, "Hash");
        if (!h || list_rd(d, h) != hash) continue;
        if (found) return 0;
        found = e;
    }
    return found;
}

// The struct's members are exactly these hashes (exact) or include them.
int list_members(Doc *d, size_t entry, const uint32_t *want, int nwant, int exact) {
    uint32_t n;
    size_t list = list_typed(d, entry, "DefaultValue", LIST_ARRAY), v = list ? list_array(d, list_rd(d, list), LIST_DICT, &n) : 0;
    if (!v || (exact && n != (uint32_t)nwant)) return list_bad(d, "a table's columns are not the game's");
    for (int k = 0; k < nwant; k++) {
        int hit = 0;
        for (uint32_t i = 0; i < n; i++) {
            size_t m = list_number(d, list_rd(d, v + 4 * (size_t)i), "Value");
            hit |= m && list_rd(d, m) == want[k];
        }
        if (!hit) return list_bad(d, "a table's columns are not the game's");
    }
    return 1;
}

const char *list_string(const Doc *d, uint32_t i) { return string_of(d, list_rd(d, 8), i); }

int list_resize(Doc *d, size_t entry, uint32_t from, uint32_t to) {
    size_t s = list_number(d, entry, "Size");
    if (!s || list_rd(d, s) != from) return list_bad(d, "a table's length is not the game's");
    list_wr(d, s, to);
    return 1;
}

size_t list_first(Doc *d, size_t entry, uint8_t type, uint32_t from) {
    uint32_t n;
    size_t ref = list_typed(d, entry, "DefaultValue", LIST_ARRAY), v = ref ? list_array(d, list_rd(d, ref), type, &n) : 0;
    if (v && n == from) return v;
    list_bad(d, "a column's length is not the game's");
    return 0;
}

int list_grow(Doc *d, size_t entry, uint8_t type, uint32_t from, uint32_t to) {
    size_t v = list_first(d, entry, type, from), ref = list_typed(d, entry, "DefaultValue", LIST_ARRAY);
    if (!v) return 0;
    size_t at = (d->n + 3) & ~(size_t)3, values = at + 4 + ((to + 3) & ~3u);
    if (values + 4 * (size_t)to > d->cap) return list_bad(d, "no room");
    memset(d->p + d->n, 0, values - d->n);
    uint8_t *h = d->p + at;
    h[0] = LIST_ARRAY;
    for (int i = 0; i < 3; i++) h[1 + i] = (uint8_t)(to >> 8 * (d->big ? 2 - i : i));
    memset(h + 4, type, to);
    uint32_t fill = list_rd(d, v);
    for (uint32_t i = 0; i < to; i++) list_wr(d, values + 4 * (size_t)i, i < from ? list_rd(d, v + 4 * (size_t)i) : fill);
    list_wr(d, ref, (uint32_t)at);
    d->n = values + 4 * (size_t)to;
    return 1;
}

int list_open(Doc *d, size_t *data, size_t *meta) {
    if (d->n < 16) return list_bad(d, "too short");
    d->big = d->p[0] == 'B' && d->p[1] == 'Y';
    if (!d->big && (d->p[0] != 'Y' || d->p[1] != 'B')) return list_bad(d, "no BYML");
    if (d->p[d->big ? 3 : 2] != 7 || d->p[d->big ? 2 : 3]) return list_bad(d, "not BYML 7");
    d->keys = list_rd(d, 4);
    size_t root = list_rd(d, 12);
    *data = list_typed(d, root, "Data", LIST_DICT), *meta = list_typed(d, root, "MetaData", LIST_DICT);
    if (!*data || !*meta) return list_bad(d, "no Data or MetaData");
    *data = list_rd(d, *data), *meta = list_rd(d, *meta);
    return 1;
}

int list_save_larger(Doc *d, size_t meta, uint32_t file, uint32_t bytes) {
    uint32_t n = 0;
    size_t total = list_number(d, meta, "AllDataSaveSize"), sizes = list_typed(d, meta, "SaveDataSize", LIST_ARRAY),
           slot = sizes ? list_array(d, list_rd(d, sizes), 0, &n) : 0;
    if (!total || !slot || file >= n) return list_bad(d, "no save sizes");
    list_wr(d, total, list_rd(d, total) + bytes);
    list_wr(d, slot + 4 * (size_t)file, list_rd(d, slot + 4 * (size_t)file) + bytes);
    return 1;
}

int list_expand(const uint8_t *raw, size_t n, size_t room, int (*change)(Doc *), uint8_t **out, size_t *out_n, const char **why) {
    Doc d = {.n = n, .source = n, .cap = n + room};
    *out = NULL;
    d.p = malloc(d.cap);
    int ok = 0;
    if (d.p) {
        memcpy(d.p, raw, n);
        ok = change(&d);
    }
    *why = ok ? "" : d.why ? d.why : "no memory";
    if (!ok) {
        free(d.p);
        return 0;
    }
    *out = d.p;
    *out_n = d.n;
    return 1;
}
