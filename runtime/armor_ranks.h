// Upgrade links from RSDB/PouchActorInfo. A shared card can name any rank. The inventory
// stores only the rank the player owns, and unrelated pieces can have the same display name.
#pragma once
#include <stdlib.h>
#include <string.h>

#include "armor_sets.h"
#include "gamefile.h"

typedef struct ArmorRank {
    char actor[ARMOR_ACTOR];
    uint32_t row, rank;
    struct ArmorRank *lower, *higher;
} ArmorRank;
typedef struct { ArmorRank *rows; size_t count; } ArmorRanks;

static int rank_order(const void *a, const void *b) {
    return strcmp(a, b);   // actor is the first field
}

static ArmorRank *rank_of(const ArmorRanks *r, const char *actor) {
    return r->count && actor && *actor ? bsearch(actor, r->rows, r->count, sizeof *r->rows, rank_order) : NULL;
}

static void rank_link(ArmorRank *from, ArmorRank *to) {
    if (!to || to->rank != from->rank + 1) return;
    if (to->lower) {
        // Two different tunics point at the same upgrade. Only the one in its series belongs to it.
        ArmorPiece old, next, candidate;
        if (!armor_piece(to->actor, &next) || !armor_piece(from->actor, &candidate) ||
            strcmp(next.series, candidate.series) || !armor_piece(to->lower->actor, &old) || !strcmp(old.series, next.series)) return;
        to->lower->higher = NULL;
    }
    from->higher = to;
    to->lower = from;
}

static ArmorRanks armor_ranks_read(const uint8_t *file, size_t n) {
    ArmorRanks r = {0};
    Byml b;
    if (!file || !byml_open(&b, file, n) || file[b.root] != BY_ARRAY) return r;
    uint32_t count = byml_u24(&b, file + b.root + 1);
    if (count > (n - b.root - 4) / 5 || !(r.rows = calloc(count, sizeof *r.rows))) return r;
    uint32_t at, rank;
    uint8_t t;
    for (uint32_t i = 0; byml_at(&b, b.root, i, &t, &at); i++) {
        if (t != BY_DICT || !byml_get(&b, at, "ArmorRank", &t, &rank) || (t != BY_INT && t != BY_UINT) || !rank || rank > 5) continue;
        const char *id = byml_str(&b, at, "__RowId"), *pattern = byml_str(&b, at, "ArmorSelfMantlePattern");
        // The game swaps in a separate collar model. It has the same next rank as the inventory piece.
        if (!id || !*id || strlen(id) >= ARMOR_ACTOR || (pattern && !strcmp(pattern, "PatternB"))) continue;
        ArmorRank *a = &r.rows[r.count++];
        strcpy(a->actor, id);
        a->row = at;
        a->rank = rank;
    }
    qsort(r.rows, r.count, sizeof *r.rows, rank_order);
    for (size_t i = 0; i < r.count; i++) {
        ArmorRank *a = &r.rows[i];
        const char *path = byml_str(&b, a->row, "ArmorNextRankActor");
        const char *slash = path ? strrchr(path, '/') : NULL;
        const char *dot = slash ? strchr(slash, '.') : NULL;
        if (!dot || dot - slash - 1 >= ARMOR_ACTOR) continue;
        char id[ARMOR_ACTOR] = {0};
        memcpy(id, slash + 1, (size_t)(dot - slash - 1));
        rank_link(a, rank_of(&r, id));
    }
    return r;
}

static const ArmorRank *rank_base(const ArmorRank *a) {
    while (a && a->lower) a = a->lower;
    return a;
}

// Prefer the exact copy, then the same rank with the hood turned, then the most upgraded owned rank.
static int armor_rank_find(const ArmorRanks *r, const char list[][ARMOR_ACTOR], int count, const char *actor, const char *partner) {
    if (!*actor) return -1;
    int hood = -1;
    for (int i = 0; i < count; i++) {
        if (!strcmp(list[i], actor)) return i;
        if (partner && hood < 0 && !strcmp(list[i], partner)) hood = i;
    }
    if (hood >= 0) return hood;
    const ArmorRank *a = rank_base(rank_of(r, actor)), *b = rank_base(rank_of(r, partner));
    int best = -1;
    for (; a || b; a = a ? a->higher : NULL, b = b ? b->higher : NULL) {
        for (int i = 0; i < count; i++)
            if ((a && !strcmp(list[i], a->actor)) || (b && !strcmp(list[i], b->actor))) {
                best = i;
                break;
            }
    }
    return best;
}
