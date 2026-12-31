// Canonical icon aliases as declared by the game's served ActorInfo table.
// The lookup never changes a pouch item's identity, name, or metadata.
#pragma once
#include "gamefile.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char id[64], name[64]; } PouchIconAlias;
typedef struct { PouchIconAlias *items; size_t n; } PouchIconAliases;

static inline int pouch_icon_safe_stem(const char *s) {
    return s && *s && strlen(s) < sizeof(((PouchIconAlias *)0)->id) &&
           !strchr(s, '/') && !strchr(s, '\\') && strcmp(s, ".") && strcmp(s, "..");
}

static inline int pouch_icon_alias_compare(const void *a, const void *b) {
    return strcmp(((const PouchIconAlias *)a)->id, ((const PouchIconAlias *)b)->id);
}

static inline int pouch_icon_alias_build(PouchIconAliases *out, const uint8_t *file, size_t n) {
    Byml b;
    if (!out || !file || !byml_open(&b, file, n) || b.p[b.root] != BY_ARRAY) return 0;
    PouchIconAliases v = {0};
    size_t cap = 0;
    uint8_t type;
    uint32_t row;
    uint32_t count = byml_u24(&b, b.p + b.root + 1);
    for (uint32_t i = 0; i < count; i++) {
        if (!byml_at(&b, b.root, i, &type, &row)) { free(v.items); return 0; }
        if (type != BY_DICT) continue;
        const char *id = byml_str(&b, row, "__RowId"), *name = byml_str(&b, row, "ActorName");
        if (!pouch_icon_safe_stem(id) || !pouch_icon_safe_stem(name) || !strcmp(id, name)) continue;
        if (v.n == cap) {
            cap = cap ? cap * 2 : 128;
            PouchIconAlias *grow = (PouchIconAlias *)realloc(v.items, cap * sizeof *grow);
            if (!grow) { free(v.items); return 0; }
            v.items = grow;
        }
        strcpy(v.items[v.n].id, id);
        strcpy(v.items[v.n].name, name);
        v.n++;
    }
    if (v.n) qsort(v.items, v.n, sizeof *v.items, pouch_icon_alias_compare);
    *out = v;
    return 1;
}

static inline const char *pouch_icon_alias_of(const PouchIconAliases *v, const char *id) {
    // Sorted independently of whether a mod kept ActorInfo in stock order.
    if (!v || !v->items || !v->n || !pouch_icon_safe_stem(id)) return NULL;
    size_t lo = 0, hi = v->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (strcmp(v->items[mid].id, id) < 0) lo = mid + 1;
        else hi = mid;
    }
    if (lo == v->n || strcmp(v->items[lo].id, id)) return NULL;
    const char *name = v->items[lo].name;
    // A malformed merged table with contradictory duplicates is not a valid alias.
    for (size_t i = lo + 1; i < v->n && !strcmp(v->items[i].id, id); i++)
        if (strcmp(v->items[i].name, name)) return NULL;
    return name;
}
