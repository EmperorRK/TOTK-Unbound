// ZGW armor patches applied to the mod's actor packs at start (rom_made.c).
//
// ZGW's Zora Royal Sash (Armor_ZoraSwimsuit_Upper and its four Great Fairy ranks, which inherit its ArmorParam and each
// bundle a copy of Armor_ZoraSwimsuit_Upper.game__component__ArmorParam.bgyml) lists only SwimSpeedUp. Adding
// ClimbWaterfall there lets it swim up waterfalls like the Zora Armor, and the inventory's multi-effect view
// (armor_effects.c, armor_data.c) picks it up from the served pack as well.
//
// zgw_armor_add_effect touches only little-endian BYML v7 and has no runtime dependencies, so tests/zgw_armor_test.c
// compiles it standalone with -DZGW_ARMOR_NO_RUNTIME.
#include "zgw_armor.h"

#include <stdlib.h>
#include <string.h>

#ifndef ZGW_ARMOR_NO_RUNTIME
#include "game_files.h"
#include "host.h"
#include "sarc.h"
#include "scenery.h"
#endif

enum {
    T_STR = 0xa0, T_BIN = 0xa1, T_BIN_PARAM = 0xa2,
    T_ARRAY = 0xc0, T_DICT = 0xc1, T_STRINGS = 0xc2,
    T_BOOL = 0xd0, T_INT = 0xd1, T_FLOAT = 0xd2, T_UINT = 0xd3, T_INT64 = 0xd4, T_UINT64 = 0xd5, T_DOUBLE = 0xd6,
    T_NULL = 0xff,
};

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd24(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static size_t align4(size_t v) { return (v + 3) & ~(size_t)3; }

static int str_cmp(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

// Entry `i` of the BYML string table at `off` (total entries in `*count` when non-NULL). NULL if malformed.
static const char *table_str(const uint8_t *p, size_t n, uint32_t off, uint32_t i, uint32_t *count) {
    if (!off || (off & 3) || off > n - 4 || p[off] != T_STRINGS) return NULL;
    uint32_t c = rd24(p + off + 1);
    if (count) *count = c;
    if (i >= c || off + 4 + (uint64_t)(i + 1) * 4 > n) return NULL;
    uint64_t at = (uint64_t)off + rd32(p + off + 4 + i * 4);
    if (at >= n || !memchr(p + at, 0, n - at)) return NULL;
    return (const char *)p + at;
}

static int find_table_index(const uint8_t *p, size_t n, uint32_t off, const char *want, uint32_t *out) {
    uint32_t count = 0;
    if (!table_str(p, n, off, 0, &count)) return 0;
    for (uint32_t i = 0; i < count; i++) {
        const char *s = table_str(p, n, off, i, NULL);
        if (s && !strcmp(s, want)) return *out = i, 1;
    }
    return 0;
}

// Finds `key` in dictionary `dict`, returning the offset of its 4-byte value slot (and its type in `*type`), or 0.
static size_t dict_slot(const uint8_t *p, size_t n, uint32_t keys, uint32_t dict, const char *key, uint8_t *type) {
    if (dict < 16 || (dict & 3) || dict > n - 4 || p[dict] != T_DICT) return 0;
    uint32_t count = rd24(p + dict + 1);
    if (dict + 4 + (uint64_t)count * 8 > n) return 0;
    for (uint32_t i = 0; i < count; i++) {
        size_t e = dict + 4 + (size_t)i * 8;
        const char *k = table_str(p, n, keys, rd24(p + e), NULL);
        if (k && !strcmp(k, key)) return *type = p[e + 3], e + 4;
    }
    return 0;
}

static int is_scalar(uint8_t t) {
    return t == T_BIN || t == T_BIN_PARAM || (t >= T_BOOL && t <= T_DOUBLE) || t == T_NULL;
}

// Renumbers every string value reachable from `at` using `map[0..old_count)` (each 4-byte-aligned node visited once).
static int renumber(uint8_t *p, size_t n, uint32_t at, const uint32_t *map, uint32_t old_count, uint8_t *seen, int depth) {
    if (depth > 32 || at < 16 || (at & 3) || at > n - 4) return 0;
    size_t bit = at >> 2;
    if (seen[bit >> 3] & (1u << (bit & 7))) return 1;
    seen[bit >> 3] |= (uint8_t)(1u << (bit & 7));
    uint8_t kind = p[at];
    uint32_t count = rd24(p + at + 1);
    if (kind == T_ARRAY) {
        size_t vals = align4(at + 4 + (size_t)count);
        if (vals + (uint64_t)count * 4 > n) return 0;
        for (uint32_t i = 0; i < count; i++) {
            uint8_t t = p[at + 4 + i];
            size_t slot = vals + (size_t)i * 4;
            uint32_t v = rd32(p + slot);
            if (t == T_STR) {
                if (v >= old_count) return 0;
                wr32(p + slot, map[v]);
            } else if (t == T_ARRAY || t == T_DICT) {
                if (!renumber(p, n, v, map, old_count, seen, depth + 1)) return 0;
            } else if (!is_scalar(t)) {
                return 0;
            }
        }
        return 1;
    }
    if (kind == T_DICT) {
        if (at + 4 + (uint64_t)count * 8 > n) return 0;
        for (uint32_t i = 0; i < count; i++) {
            size_t e = at + 4 + (size_t)i * 8;
            uint8_t t = p[e + 3];
            uint32_t v = rd32(p + e + 4);
            if (t == T_STR) {
                if (v >= old_count) return 0;
                wr32(p + e + 4, map[v]);
            } else if (t == T_ARRAY || t == T_DICT) {
                if (!renumber(p, n, v, map, old_count, seen, depth + 1)) return 0;
            } else if (!is_scalar(t)) {
                return 0;
            }
        }
        return 1;
    }
    return 0;
}

uint8_t *zgw_armor_add_effect(const uint8_t *in, size_t n, const char *effect, size_t *out_n) {
    *out_n = 0;
    if (!in || !effect || !*effect || n < 16 || in[0] != 'Y' || in[1] != 'B') return NULL;
    uint32_t keys = rd32(in + 4), strs = rd32(in + 8), root = rd32(in + 12);
    uint32_t effect_type_key = 0;
    if (!find_table_index(in, n, keys, "ArmorEffectType", &effect_type_key)) return NULL;

    uint8_t arr_type = 0;
    size_t arr_slot = dict_slot(in, n, keys, root, "ArmorEffect", &arr_type);
    if (!arr_slot || arr_type != T_ARRAY) return NULL;
    uint32_t arr_off = rd32(in + arr_slot);
    if (arr_off < 16 || (arr_off & 3) || arr_off > n - 4 || in[arr_off] != T_ARRAY) return NULL;
    uint32_t arr_count = rd24(in + arr_off + 1);
    size_t arr_vals = align4(arr_off + 4 + (size_t)arr_count);
    if (arr_count >= 0xffffff || arr_vals + (uint64_t)arr_count * 4 > n) return NULL;

    // Already present: nothing to do (keeps the patch idempotent if ZGW adds it later).
    for (uint32_t i = 0; i < arr_count; i++) {
        if (in[arr_off + 4 + i] != T_DICT) continue;
        uint8_t et = 0;
        size_t es = dict_slot(in, n, keys, rd32(in + arr_vals + (size_t)i * 4), "ArmorEffectType", &et);
        if (es && et == T_STR) {
            const char *cur = table_str(in, n, strs, rd32(in + es), NULL);
            if (cur && !strcmp(cur, effect)) return NULL;
        }
    }

    // String table: reuse if it already holds `effect`, else append a sorted one and renumber every string index.
    uint32_t old_str_count = 0, effect_str = 0;
    int have_str = find_table_index(in, n, strs, effect, &effect_str);
    if (!have_str && !table_str(in, n, strs, 0, &old_str_count)) return NULL;

    const char **all = NULL;
    uint32_t *map = NULL;
    uint8_t *seen = NULL, *out = NULL;
    uint32_t new_str_count = old_str_count + (have_str ? 0 : 1);
    size_t str_table_size = 0;
    if (!have_str) {
        if (new_str_count > 0xffffff) return NULL;
        all = malloc((size_t)new_str_count * sizeof *all);
        map = malloc((size_t)old_str_count * sizeof *map);
        seen = calloc(1, n / 32 + 1);
        if (!all || !map || !seen) goto fail;
        for (uint32_t i = 0; i < old_str_count; i++)
            if (!(all[i] = table_str(in, n, strs, i, NULL))) goto fail;
        all[old_str_count] = effect;
        qsort(all, new_str_count, sizeof *all, str_cmp);
        size_t text_bytes = 0;
        for (uint32_t i = 0; i < new_str_count; i++) text_bytes += strlen(all[i]) + 1;
        str_table_size = align4(4 + ((size_t)new_str_count + 1) * 4 + text_bytes);
        for (uint32_t i = 0; i < old_str_count; i++) {
            const char *s = table_str(in, n, strs, i, NULL);
            const char **hit = bsearch(&s, all, new_str_count, sizeof *all, str_cmp);
            if (!hit) goto fail;
            map[i] = (uint32_t)(hit - all);
        }
        const char **hit = bsearch(&effect, all, new_str_count, sizeof *all, str_cmp);
        if (!hit) goto fail;
        effect_str = (uint32_t)(hit - all);
    }

    // Layout appended after align4(n): new 1-entry dict (12 B), new ArmorEffect array, optional new string table.
    size_t base = align4(n);
    size_t dict_off = base;
    size_t new_arr_off = dict_off + 12;
    size_t new_arr_count = (size_t)arr_count + 1;
    size_t new_arr_vals = align4(4 + new_arr_count);
    size_t new_arr_size = new_arr_vals + new_arr_count * 4;
    size_t str_off = new_arr_off + new_arr_size;
    size_t total = str_off + str_table_size;
    if (total > 0xffffffffu || !(out = calloc(1, total))) goto fail;

    memcpy(out, in, n);
    if (!have_str && !renumber(out, n, root, map, old_str_count, seen, 0)) goto fail;

    // New dict: {ArmorEffectType: effect}
    uint8_t *d = out + dict_off;
    d[0] = T_DICT, d[1] = 1, d[2] = 0, d[3] = 0;
    d[4] = (uint8_t)effect_type_key, d[5] = (uint8_t)(effect_type_key >> 8), d[6] = (uint8_t)(effect_type_key >> 16);
    d[7] = T_STR;
    wr32(d + 8, effect_str);

    // New ArmorEffect array: existing entries (after any string renumbering) + the new dict.
    uint8_t *a = out + new_arr_off;
    a[0] = T_ARRAY;
    a[1] = (uint8_t)new_arr_count, a[2] = (uint8_t)(new_arr_count >> 8), a[3] = (uint8_t)(new_arr_count >> 16);
    memcpy(a + 4, out + arr_off + 4, arr_count);
    a[4 + arr_count] = T_DICT;
    memcpy(a + new_arr_vals, out + arr_vals, (size_t)arr_count * 4);
    wr32(a + new_arr_vals + (size_t)arr_count * 4, (uint32_t)dict_off);
    wr32(out + arr_slot, (uint32_t)new_arr_off);

    // New sorted string table, if we added `effect`.
    if (!have_str) {
        uint8_t *t = out + str_off;
        t[0] = T_STRINGS;
        t[1] = (uint8_t)new_str_count, t[2] = (uint8_t)(new_str_count >> 8), t[3] = (uint8_t)(new_str_count >> 16);
        uint32_t pos = 4 + (new_str_count + 1) * 4;
        for (uint32_t i = 0; i <= new_str_count; i++) {
            wr32(t + 4 + (size_t)i * 4, pos);
            if (i < new_str_count) {
                size_t len = strlen(all[i]) + 1;
                memcpy(t + pos, all[i], len);
                pos += (uint32_t)len;
            }
        }
        wr32(out + 8, (uint32_t)str_off);
    }

    free(all), free(map), free(seen);
    *out_n = total;
    return out;

fail:
    free(all), free(map), free(seen), free(out);
    return NULL;
}

#ifndef ZGW_ARMOR_NO_RUNTIME
static const char ZORA_MEMBER[] = "Component/ArmorParam/Armor_ZoraSwimsuit_Upper.game__component__ArmorParam.bgyml";

static int patch_zora_sarc(uint8_t **raw, size_t *size, void *ctx) {
    (void)ctx;
    size_t at = 0, mn = 0, bn = 0, pn = 0;
    if (!sarc_member(*raw, *size, ZORA_MEMBER, &at, &mn)) return 0;
    uint8_t *byml = zgw_armor_add_effect(*raw + at, mn, "ClimbWaterfall", &bn);
    if (!byml) return 0;
    uint8_t *pack = scenery_sarc_replace(*raw, *size, ZORA_MEMBER, byml, bn, &pn);
    free(byml);
    if (!pack) return 0;
    free(*raw);
    *raw = pack;
    *size = pn;
    return 1;
}

int zgw_zora_waterfall_pack(const void *in, size_t n, const void *zsdic, size_t zsdic_n, void **out, size_t *out_n) {
    return zs_rewrite("zgw: Zora Royal Sash climbs waterfalls", in, n, zsdic, zsdic_n, out, out_n, patch_zora_sarc, NULL);
}
#endif
