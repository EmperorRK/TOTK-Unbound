// Upgrade chains from RSDB/PouchActorInfo (runtime/armor_ranks.h):
//   clang -std=gnu11 -Wall -Wextra -Iruntime tests/armor_ranks_test.c -o <out> && <out> [PouchActorInfo.byml ...]
// Opens no game and reads no game files unless given unpacked PouchActorInfo BYML paths on the command line.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/armor_ranks.h"

static int fails, checks;
static void check(int ok, const char *what) {
    checks++;
    if (!ok) fails++, printf("FAIL %s\n", what);
}

// Stub for series tie-breaking when two rank-1 tunics share one NextRankActor.
int armor_piece(const char *actor, ArmorPiece *out) {
    memset(out, 0, sizeof *out);
    if (!strcmp(actor, "Armor_116_Upper") || !strcmp(actor, "Armor_148_Upper")) {
        strcpy(out->series, "GoddessDress");
        return 1;
    }
    if (!strcmp(actor, "Armor_1150_Upper")) {
        strcpy(out->series, "NewHero");
        return 1;
    }
    return 0;
}

// Minimal little-endian BYML v7 builder for PouchActorInfo rows: [{__RowId, ArmorRank, ArmorNextRankActor?, ArmorSelfMantlePattern?}, ...].
enum { T_STR = 0xa0, T_ARRAY = 0xc0, T_DICT = 0xc1, T_STRTAB = 0xc2, T_INT = 0xd1 };
typedef struct {
    const char *id, *next, *pattern;
    int rank;
} RowSpec;

static void put_u24(uint8_t *b, size_t at, uint32_t v) {
    b[at] = (uint8_t)v, b[at + 1] = (uint8_t)(v >> 8), b[at + 2] = (uint8_t)(v >> 16);
}
static void put_u32(uint8_t *b, size_t at, uint32_t v) {
    b[at] = (uint8_t)v, b[at + 1] = (uint8_t)(v >> 8), b[at + 2] = (uint8_t)(v >> 16), b[at + 3] = (uint8_t)(v >> 24);
}
static size_t align4(size_t n) { return (n + 3) & ~(size_t)3; }

static size_t write_strtab(uint8_t *b, size_t at, const char *const *s, size_t n) {
    b[at] = T_STRTAB;
    put_u24(b, at + 1, (uint32_t)n);
    size_t pos = 4 + (n + 1) * 4;
    for (size_t i = 0; i < n; i++) {
        put_u32(b, at + 4 + i * 4, (uint32_t)pos);
        size_t len = strlen(s[i]) + 1;
        memcpy(b + at + pos, s[i], len);
        pos += len;
    }
    put_u32(b, at + 4 + n * 4, (uint32_t)pos);
    return align4(at + pos);
}

static uint32_t add_str(const char **strs, size_t *nstrs, const char *s) {
    for (size_t i = 0; i < *nstrs; i++)
        if (!strcmp(strs[i], s)) return (uint32_t)i;
    strs[*nstrs] = s;
    return (uint32_t)(*nstrs)++;
}

static size_t build_byml(uint8_t *b, const RowSpec *rows, size_t n) {
    // Keys MUST be sorted lexicographically for byml_get's binary search.
    static const char *const keys[] = {"ArmorNextRankActor", "ArmorRank", "ArmorSelfMantlePattern", "__RowId"};
    const char *strs[128];
    size_t nstrs = 0;
    uint32_t id_i[32], next_i[32], pat_i[32];
    for (size_t i = 0; i < n; i++) {
        id_i[i] = add_str(strs, &nstrs, rows[i].id);
        next_i[i] = rows[i].next ? add_str(strs, &nstrs, rows[i].next) : UINT32_MAX;
        pat_i[i] = rows[i].pattern ? add_str(strs, &nstrs, rows[i].pattern) : UINT32_MAX;
    }
    memset(b, 0, 8192);
    b[0] = 'Y', b[1] = 'B', b[2] = 7, b[3] = 0;
    size_t keys_off = 16;
    size_t strs_off = write_strtab(b, keys_off, keys, 4);
    size_t pos = write_strtab(b, strs_off, strs, nstrs);
    uint32_t dict_off[32];
    for (size_t i = 0; i < n; i++) {
        dict_off[i] = (uint32_t)pos;
        uint32_t cnt = 2 + (rows[i].next != NULL) + (rows[i].pattern != NULL);
        b[pos] = T_DICT;
        put_u24(b, pos + 1, cnt);
        pos += 4;
        if (rows[i].next) {
            put_u24(b, pos, 0), b[pos + 3] = T_STR, put_u32(b, pos + 4, next_i[i]), pos += 8;
        }
        put_u24(b, pos, 1), b[pos + 3] = T_INT, put_u32(b, pos + 4, (uint32_t)rows[i].rank), pos += 8;
        if (rows[i].pattern) {
            put_u24(b, pos, 2), b[pos + 3] = T_STR, put_u32(b, pos + 4, pat_i[i]), pos += 8;
        }
        put_u24(b, pos, 3), b[pos + 3] = T_STR, put_u32(b, pos + 4, id_i[i]), pos += 8;
    }
    size_t root = pos;
    b[pos] = T_ARRAY;
    put_u24(b, pos + 1, (uint32_t)n);
    pos += 4;
    for (size_t i = 0; i < n; i++) b[pos++] = T_DICT;
    pos = align4(pos);
    for (size_t i = 0; i < n; i++) put_u32(b, pos, dict_off[i]), pos += 4;
    put_u32(b, 4, (uint32_t)keys_off);
    put_u32(b, 8, (uint32_t)strs_off);
    put_u32(b, 12, (uint32_t)root);
    return pos;
}

static void check_real(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        check(0, path);
        return;
    }
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f);
    rewind(f);
    uint8_t *buf = malloc(n);
    size_t got = buf ? fread(buf, 1, n, f) : 0;
    fclose(f);
    ArmorRanks r = armor_ranks_read(buf, got);
    free(buf);
    check(r.count > 100, "real PouchActorInfo loads armor rows");
    const char inv_hylian[2][ARMOR_ACTOR] = {"Armor_015_Head", "Armor_001_Upper"};
    check(armor_rank_find(&r, inv_hylian, 2, "Armor_001_Head", "Armor_1152_Head") == 0, "real: base Hylian Hood matches 4-star");
    check(armor_rank_find(&r, inv_hylian, 2, "Armor_1153_Head", "Armor_002_Head") == 0, "real: lowered hood matches 4-star raised");
    check(armor_rank_find(&r, inv_hylian, 2, "Armor_015_Upper", NULL) == 1, "real: 4-star tunic matches base tunic");
    if (rank_of(&r, "Armor_ZoraSwimsuit_Head")) {
        const char inv_zgw[2][ARMOR_ACTOR] = {"Armor_ZoraSwimsuit4_Head", "Armor_11504_Lower"};
        check(armor_rank_find(&r, inv_zgw, 2, "Armor_ZoraSwimsuit_Head", NULL) == 0, "real ZGW: Zora Royal Headdress base matches 4-star");
        check(armor_rank_find(&r, inv_zgw, 2, "Armor_115_Lower", NULL) == 1, "real ZGW: Gerudo Royal Sarong base matches 4-star");
    }
    free(r.rows);
}

int main(int argc, char **argv) {
    static const RowSpec rows[] = {
        {"Armor_Zora_Head", "Work/Actor/Armor_Zora1_Head.engine__actor__ActorParam.gyml", NULL, 1},
        {"Armor_Zora1_Head", "Work/Actor/Armor_Zora2_Head.engine__actor__ActorParam.gyml", NULL, 2},
        {"Armor_Zora2_Head", NULL, NULL, 3},
        {"Armor_001_Head", "Work/Actor/Armor_002_Head.engine__actor__ActorParam.gyml", NULL, 1},
        {"Armor_002_Head", "Work/Actor/Armor_003_Head.engine__actor__ActorParam.gyml", NULL, 2},
        {"Armor_002_Head_B", "Work/Actor/Armor_003_Head.engine__actor__ActorParam.gyml", "PatternB", 2},
        {"Armor_003_Head", NULL, NULL, 3},
        {"Armor_1152_Head", "Work/Actor/Armor_1153_Head.engine__actor__ActorParam.gyml", NULL, 1},
        {"Armor_1153_Head", "Work/Actor/Armor_1154_Head.engine__actor__ActorParam.gyml", NULL, 2},
        {"Armor_1154_Head", NULL, NULL, 3},
        // Two rank-1 tunics pointing to the same rank-2 upgrade; series tie-break keeps Armor_116_Upper only.
        {"Armor_1150_Upper", "Work/Actor/Armor_148_Upper.engine__actor__ActorParam.gyml", NULL, 1},
        {"Armor_116_Upper", "Work/Actor/Armor_148_Upper.engine__actor__ActorParam.gyml", NULL, 1},
        {"Armor_148_Upper", NULL, NULL, 2},
        {"Armor_Other_Head", NULL, NULL, 1},
    };
    uint8_t buf[8192];
    size_t n = build_byml(buf, rows, sizeof rows / sizeof *rows);
    ArmorRanks r = armor_ranks_read(buf, n);
    check(r.count == (sizeof rows / sizeof *rows) - 1, "PatternB collar variant is skipped");
    check(rank_base(rank_of(&r, "Armor_Zora2_Head")) == rank_of(&r, "Armor_Zora_Head"), "chain walks back to rank 1");
    check(rank_base(rank_of(&r, "Armor_148_Upper")) == rank_of(&r, "Armor_116_Upper"), "series tie-break links matching tunic");
    check(rank_of(&r, "Armor_1150_Upper")->higher == NULL, "unrelated tunic is unlinked from shared upgrade");

    const char inv[4][ARMOR_ACTOR] = {"Armor_Zora_Head", "Armor_Zora2_Head", "Armor_1154_Head", "Armor_148_Upper"};
    check(armor_rank_find(&r, inv, 4, "Armor_Zora_Head", NULL) == 0, "exact copy wins over higher owned rank");
    check(armor_rank_find(&r, inv, 4, "Armor_Zora1_Head", NULL) == 1, "missing rank picks highest owned rank");
    check(armor_rank_find(&r, inv, 4, "Armor_001_Head", "Armor_1152_Head") == 2, "hood partner matches across upgrade ranks");
    check(armor_rank_find(&r, inv, 4, "Armor_116_Upper", NULL) == 3, "matching series tunic finds upgraded copy");
    check(armor_rank_find(&r, inv, 4, "Armor_1150_Upper", NULL) == -1, "unrelated tunic does not match other series upgrade");
    check(armor_rank_find(&r, inv, 4, "Armor_Other_Head", NULL) == -1, "unowned piece returns -1");
    check(armor_rank_find(&r, inv, 4, "", NULL) == -1, "empty actor returns -1");

    const char hood_inv[2][ARMOR_ACTOR] = {"Armor_1153_Head", "Armor_003_Head"};
    check(armor_rank_find(&r, hood_inv, 2, "Armor_002_Head", "Armor_1153_Head") == 0, "same-rank hood partner beats higher rank");

    ArmorRanks bad = armor_ranks_read(buf, 12);
    check(bad.count == 0 && bad.rows == NULL, "truncated BYML returns empty table");
    free(r.rows);

    for (int i = 1; i < argc; i++) check_real(argv[i]);
    printf("armor ranks: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
