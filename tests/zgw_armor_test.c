// Standalone unit test for runtime/zgw_armor.c (zgw_armor_add_effect): adding an ArmorEffect entry to a little-endian
// BYML v7 ArmorParam, renumbering strings across dicts and arrays, reusing an existing string table entry, idempotency,
// and rejecting malformed tables. With <in.bgyml> [out.bgyml] on the command line, patches a real ArmorParam file too.
#define ZGW_ARMOR_NO_RUNTIME
#include "zgw_armor.c"
#include "gamefile.h"

#include <stdio.h>

static int failures;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static size_t put_u32(uint8_t *b, size_t at, uint32_t v) {
    memcpy(b + at, &v, 4);
    return at + 4;
}

static size_t put_str_table(uint8_t *b, size_t at, const char *const *s, size_t count) {
    b[at] = T_STRINGS;
    b[at + 1] = (uint8_t)count;
    b[at + 2] = (uint8_t)(count >> 8);
    b[at + 3] = (uint8_t)(count >> 16);
    uint32_t pos = (uint32_t)(4 + (count + 1) * 4);
    for (size_t i = 0; i <= count; i++) {
        put_u32(b, at + 4 + i * 4, pos);
        if (i < count) {
            size_t len = strlen(s[i]) + 1;
            memcpy(b + at + pos, s[i], len);
            pos += (uint32_t)len;
        }
    }
    return align4(at + pos);
}

static size_t make_sample(uint8_t *b) {
    static const char *const keys[] = {"$parent", "ArmorEffect", "ArmorEffectType", "BaseDefense", "HideMaterialGroupNameList", "SeriesName"};
    static const char *const strs[] = {"Default", "G_Hat", "SwimSpeedUp", "ZoraSwimsuit"};
    memset(b, 0, 1024);
    b[0] = 'Y', b[1] = 'B', b[2] = 7, b[3] = 0;
    size_t keys_off = 16;
    size_t strs_off = put_str_table(b, keys_off, keys, 6);
    size_t pos = put_str_table(b, strs_off, strs, 4);

    // Effect entry dict: {ArmorEffectType: "SwimSpeedUp" (2)}
    size_t fx0 = pos;
    b[pos] = T_DICT, b[pos + 1] = 1;
    b[pos + 4] = 2, b[pos + 7] = T_STR;
    put_u32(b, pos + 8, 2);
    pos += 12;

    // ArmorEffect array: [fx0]
    size_t fx_arr = pos;
    b[pos] = T_ARRAY, b[pos + 1] = 1, b[pos + 4] = T_DICT;
    put_u32(b, pos + 8, (uint32_t)fx0);
    pos += 12;

    // HideMaterialGroupNameList array: ["G_Hat" (1)]
    size_t hide_arr = pos;
    b[pos] = T_ARRAY, b[pos + 1] = 1, b[pos + 4] = T_STR;
    put_u32(b, pos + 8, 1);
    pos += 12;

    // Root dict (5 entries, sorted by key index: 0, 1, 3, 4, 5)
    size_t root = pos;
    b[pos] = T_DICT, b[pos + 1] = 5;
    pos += 4;
    const struct { uint8_t key, type; uint32_t val; } entries[] = {
        {0, T_STR, 0},                     // $parent: Default
        {1, T_ARRAY, (uint32_t)fx_arr},    // ArmorEffect
        {3, T_INT, 3},                     // BaseDefense: 3
        {4, T_ARRAY, (uint32_t)hide_arr},  // HideMaterialGroupNameList
        {5, T_STR, 3},                     // SeriesName: ZoraSwimsuit
    };
    for (size_t i = 0; i < 5; i++) {
        b[pos] = entries[i].key, b[pos + 3] = entries[i].type;
        put_u32(b, pos + 4, entries[i].val);
        pos += 8;
    }

    put_u32(b, 4, (uint32_t)keys_off);
    put_u32(b, 8, (uint32_t)strs_off);
    put_u32(b, 12, (uint32_t)root);
    return pos;
}

static void check_effects(const uint8_t *buf, size_t n, const char *const *want, uint32_t want_n, const char *label) {
    Byml b;
    uint8_t t = 0;
    uint32_t list = 0, item = 0;
    check(byml_open(&b, buf, n), label);
    check(byml_get(&b, b.root, "ArmorEffect", &t, &list) && t == BY_ARRAY, label);
    check(byml_u24(&b, buf + list + 1) == want_n, label);
    for (uint32_t i = 0; i < want_n; i++) {
        check(byml_at(&b, list, i, &t, &item) && t == BY_DICT, label);
        const char *got = byml_str(&b, item, "ArmorEffectType");
        check(got && !strcmp(got, want[i]), label);
    }
}

static void test_synthetic(void) {
    uint8_t sample[1024];
    size_t sn = make_sample(sample), out_n = 0;

    // 1. Add ClimbWaterfall (sorts before "Default", shifting every existing string index by +1).
    uint8_t *patched = zgw_armor_add_effect(sample, sn, "ClimbWaterfall", &out_n);
    check(patched && out_n > sn, "adds ClimbWaterfall to synthetic ArmorParam");
    if (patched) {
        Byml b;
        uint8_t t = 0;
        uint32_t v = 0, list = 0;
        check(byml_open(&b, patched, out_n), "patched BYML opens");
        const char *parent = byml_str(&b, b.root, "$parent");
        const char *series = byml_str(&b, b.root, "SeriesName");
        check(parent && !strcmp(parent, "Default"), "$parent renumbered cleanly");
        check(series && !strcmp(series, "ZoraSwimsuit"), "SeriesName renumbered cleanly");
        check(byml_get(&b, b.root, "BaseDefense", &t, &v) && t == BY_INT && v == 3, "BaseDefense preserved");
        check(byml_get(&b, b.root, "HideMaterialGroupNameList", &t, &list) && t == BY_ARRAY, "HideMaterialGroupNameList kept");
        check(byml_at(&b, list, 0, &t, &v) && t == BY_STR && !strcmp(byml_table(&b, b.strings, v), "G_Hat"),
              "array string element renumbered cleanly");
        const char *want[] = {"SwimSpeedUp", "ClimbWaterfall"};
        check_effects(patched, out_n, want, 2, "ArmorEffect has SwimSpeedUp and ClimbWaterfall");

        // String table stays strictly sorted with valid sentinel end offset.
        uint32_t sc = 0;
        check(table_str(patched, out_n, b.strings, 0, &sc) != NULL && sc == 5, "new string table has 5 strings");
        for (uint32_t i = 1; i < sc; i++) {
            const char *a = table_str(patched, out_n, b.strings, i - 1, NULL);
            const char *c = table_str(patched, out_n, b.strings, i, NULL);
            check(a && c && strcmp(a, c) < 0, "new string table is sorted");
        }
        uint32_t sentinel = rd32(patched + b.strings + 4 + (size_t)sc * 4);
        check((size_t)b.strings + sentinel <= out_n && patched[b.strings + sentinel - 1] == 0, "string table sentinel valid");

        // 2. Idempotency: adding ClimbWaterfall again is a no-op.
        size_t again_n = 0;
        uint8_t *again = zgw_armor_add_effect(patched, out_n, "ClimbWaterfall", &again_n);
        check(!again && again_n == 0, "second add is a no-op");
        free(again);
    }

    // 3. Existing effect in sample is a no-op.
    size_t dup_n = 0;
    check(!zgw_armor_add_effect(sample, sn, "SwimSpeedUp", &dup_n), "existing SwimSpeedUp is a no-op");

    // 4. Adding a string that is already in the string table reuses the string table without moving header +8.
    size_t reuse_n = 0;
    uint8_t *reused = zgw_armor_add_effect(sample, sn, "Default", &reuse_n);
    check(reused && rd32(reused + 8) == rd32(sample + 8), "reuses existing string table when string is present");
    if (reused) {
        const char *want[] = {"SwimSpeedUp", "Default"};
        check_effects(reused, reuse_n, want, 2, "reused-string add works");
    }
    free(reused);
    free(patched);

    // 5. Malformed inputs rejected cleanly.
    size_t bad_n = 0;
    check(!zgw_armor_add_effect(NULL, 0, "ClimbWaterfall", &bad_n), "rejects NULL");
    check(!zgw_armor_add_effect(sample, 10, "ClimbWaterfall", &bad_n), "rejects truncated header");
    sample[0] = 'B', sample[1] = 'Y';
    check(!zgw_armor_add_effect(sample, sn, "ClimbWaterfall", &bad_n), "rejects big-endian BYML");
}

static void test_file(const char *in_path, const char *out_path) {
    FILE *f = fopen(in_path, "rb");
    check(f != NULL, "open input bgyml");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = sz > 0 ? malloc((size_t)sz) : NULL;
    check(buf && fread(buf, 1, (size_t)sz, f) == (size_t)sz, "read input bgyml");
    fclose(f);
    if (!buf) return;
    size_t out_n = 0;
    uint8_t *out = zgw_armor_add_effect(buf, (size_t)sz, "ClimbWaterfall", &out_n);
    check(out != NULL, "patch real bgyml");
    if (out) {
        const char *want[] = {"SwimSpeedUp", "ClimbWaterfall"};
        check_effects(out, out_n, want, 2, "real bgyml has SwimSpeedUp + ClimbWaterfall");
        size_t again_n = 0;
        check(!zgw_armor_add_effect(out, out_n, "ClimbWaterfall", &again_n), "real bgyml idempotent");
        if (out_path) {
            FILE *w = fopen(out_path, "wb");
            check(w && fwrite(out, 1, out_n, w) == out_n, "write patched bgyml");
            if (w) fclose(w);
        }
    }
    free(out);
    free(buf);
}

int main(int argc, char **argv) {
    test_synthetic();
    if (argc > 1) test_file(argv[1], argc > 2 ? argv[2] : NULL);
    if (failures) return 1;
    printf("zgw_armor: ok\n");
    return 0;
}
