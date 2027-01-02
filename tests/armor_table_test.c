// Which table a piece of armor is read from (runtime/armor_table.h):
//   python tests/files_test.py --cc <clang> armor_table
// or, for unpacked actor packs of your own game files, <exe> <actor> <pack> [<actor> <pack> ...], which prints the table's
// series and defense. The packs of the test itself are made here.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "armor_table.h"

static int fails;
static void check(int ok, const char *what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    fails += !ok;
}

static void w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void w32(uint8_t *p, uint32_t v) { w16(p, v & 0xffff), w16(p + 2, v >> 16); }

// A table of one text, at p; its length with the padding.
static size_t text_table(uint8_t *p, const char *text) {
    size_t len = strlen(text) + 1;
    p[0] = BY_TABLE, p[1] = 1;
    w32(p + 4, 12), w32(p + 8, (uint32_t)(12 + len));
    memcpy(p + 12, text, len);
    return (12 + len + 3) & ~(size_t)3;
}

// {key: text}, or {Components: {key: text}} when inside is set: one BYML file, its size.
static size_t byml(uint8_t *p, const char *key, const char *text, int inside) {
    size_t at = 16;
    memcpy(p, "YB\7\0", 4);
    w32(p + 4, (uint32_t)at);
    if (inside) {   // two keys
        size_t a = sizeof "Components", b = strlen(key) + 1;
        p[at] = BY_TABLE, p[at + 1] = 2;
        w32(p + at + 4, 16), w32(p + at + 8, (uint32_t)(16 + a)), w32(p + at + 12, (uint32_t)(16 + a + b));
        memcpy(p + at + 16, "Components", a), memcpy(p + at + 16 + a, key, b);
        at += (16 + a + b + 3) & ~(size_t)3;
    } else
        at += text_table(p + at, key);
    w32(p + 8, (uint32_t)at);
    at += text_table(p + at, text);
    w32(p + 12, (uint32_t)at);
    if (inside) {
        p[at] = BY_DICT, p[at + 1] = 1, p[at + 7] = BY_DICT;
        w32(p + at + 8, (uint32_t)(at + 12));
        at += 12;
    }
    p[at] = BY_DICT, p[at + 1] = 1, p[at + 4] = (uint8_t)inside, p[at + 7] = BY_STR;
    return at + 12;
}

typedef struct { const char *name, *key, *text; int inside; } File;

// A pack of these files; its size.
static size_t pack(uint8_t *p, const File *f, unsigned count) {
    size_t names = 0x20 + count * 16 + 8, at = names;
    memset(p, 0, 8192);
    memcpy(p, "SARC", 4), w16(p + 4, 0x14), w16(p + 6, 0xfeff);
    memcpy(p + 0x14, "SFAT", 4), w16(p + 0x18, 12), w16(p + 0x1a, count);
    memcpy(p + names - 8, "SFNT", 4), w16(p + names - 4, 8);
    for (unsigned i = 0; i < count; i++) {
        w32(p + 0x20 + i * 16 + 4, 0x01000000u | (uint32_t)((at - names) / 4));
        strcpy((char *)p + at, f[i].name);
        at = (at + strlen(f[i].name) + 4) & ~(size_t)3;
    }
    const size_t data = at = (at + 15) & ~(size_t)15;
    w32(p + 12, (uint32_t)data);
    for (unsigned i = 0; i < count; i++) {
        w32(p + 0x20 + i * 16 + 8, (uint32_t)(at - data));
        at += byml(p + at, f[i].key, f[i].text, f[i].inside);
        w32(p + 0x20 + i * 16 + 12, (uint32_t)(at - data));
        at = (at + 3) & ~(size_t)3;
    }
    w32(p + 8, (uint32_t)at);
    return at;
}

// The SeriesName of the table the actor's pack gives, "" when it gives none.
static const char *series(const File *f, unsigned count, const char *actor) {
    static uint8_t p[8192];
    Byml b;
    const size_t n = pack(p, f, count);
    const char *s = armor_table(p, n, actor, &b) ? byml_str(&b, b.root, "SeriesName") : NULL;
    return s ? s : "";
}

// The SeriesName at the end of the actor's $parent chain, "" when the chain ends without one.
static const char *series_of_parents(const File *f, unsigned count, const char *actor) {
    static uint8_t p[8192];
    Byml b;
    const size_t n = pack(p, f, count);
    for (int more = armor_table(p, n, actor, &b); more; more = armor_table_parent(p, n, &b)) {
        const char *s = byml_str(&b, b.root, "SeriesName");
        if (s) return s;
    }
    return "";
}

#define PARAM(name) "Component/ArmorParam/" name ".game__component__ArmorParam.bgyml"
#define ACTOR(name) "Actor/" name ".engine__actor__ActorParam.bgyml"

static int real(const char *actor, const char *path) {
    static uint8_t p[8 << 20];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(p, 1, sizeof p, f) : 0;
    if (f) fclose(f);
    Byml b;
    uint8_t t;
    uint32_t v = 0;
    if (!armor_table(p, n, actor, &b)) return printf("%s: no table\n", actor), 1;
    const char *s = byml_str(&b, b.root, "SeriesName");
    printf("%s: series %s, defense %d\n", actor, s ? s : "-", byml_get(&b, b.root, "BaseDefense", &t, &v) ? (int)v : -1);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        int bad = 0;
        for (int i = 1; i + 1 < argc; i += 2) bad |= real(argv[i], argv[i + 1]);
        return bad;
    }
    const File other[] = {{ACTOR("Armor_1_Upper"), "ArmorRef", "?" PARAM("Armor_2_Upper"), 1}, {PARAM("Armor_2_Upper"), "SeriesName", "Two", 0}};
    check(!strcmp(series(other, 2, "Armor_1_Upper"), "Two"), "a piece that uses another's table");
    const File both[] = {other[0], {PARAM("Armor_1_Upper"), "SeriesName", "One", 0}, other[1]};
    check(!strcmp(series(both, 3, "Armor_1_Upper"), "Two"), "the table it names goes before one of its own name");
    const File own[] = {{ACTOR("Armor_1_Upper"), "ArmorRef", "?" PARAM("Armor_1_Upper"), 1}, both[1]};
    check(!strcmp(series(own, 2, "Armor_1_Upper"), "One"), "a piece with a table of its own name");
    check(!strcmp(series(&both[1], 1, "Armor_1_Upper"), "One"), "no ActorParam in the pack: the table of its own name");
    const File less[] = {{ACTOR("Armor_1_Upper"), "ModelInfoRef", "?Component/ModelInfo/Armor_9.bgyml", 1}, both[1]};
    check(!strcmp(series(less, 2, "Armor_1_Upper"), "One"), "an ActorParam that names no table: the one of its own name");
    check(!strcmp(series(both, 2, "Armor_1_Upper"), "One"), "the table it names is missing: the one of its own name");
    check(!series(other, 1, "Armor_1_Upper")[0], "no table at all");

    // An upgraded piece: only its own pack is at hand, as for the Flamebreaker armor with two stars.
#define PARENT(name) "Work/Component/ArmorParam/" name ".game__component__ArmorParam.gyml"
    const File stars[] = {{PARAM("Armor_4_Upper"), "$parent", PARENT("Armor_3_Upper"), 0},
                          {PARAM("Armor_3_Upper"), "$parent", PARENT("Armor_2_Upper"), 0}, other[1]};
    check(!strcmp(series_of_parents(stars, 3, "Armor_4_Upper"), "Two"), "an upgraded piece finds its series through its parents, in its own pack");
    check(!series_of_parents(stars, 2, "Armor_4_Upper")[0], "a parent the pack lacks ends the chain");

    char name[ARMOR_ACTOR] = "as before";
    check(armor_path_name("Work/Component/ArmorParam/Armor_3_Head.game__component__ArmorParam.gyml", name) && !strcmp(name, "Armor_3_Head"),
          "the name in a path");
    char longer[ARMOR_ACTOR + 16] = "a/";
    memset(longer + 2, 'x', ARMOR_ACTOR), strcpy(longer + 2 + ARMOR_ACTOR, ".b");
    check(!armor_path_name(NULL, name) && !armor_path_name("Armor_4", name) && !armor_path_name("a/Armor_4", name) && !armor_path_name("a/.b", name) &&
          !armor_path_name(longer, name) && !strcmp(name, "Armor_3_Head"), "paths without a name, or with one too long, change nothing");
    printf("%d failed\n", fails);
    return fails != 0;
}
